-- Another Simple Editor
--
-- Build with xmake:
--   xmake f -y            configure (add -m debug for a debug build)
--   xmake                 build the editor
--   xmake run another-simple-editor
--   xmake check           build and run the test suite
--
-- wxWidgets and its flags come from the system wx-config, Oniguruma from
-- pkg-config. Detection runs in target callbacks, where xmake exposes the
-- full script API.

set_project("another-simple-editor")
set_version("0.1.0")
set_languages("c11", "c++17")

add_rules("mode.debug", "mode.release")

-- TextMate grammars link the system Oniguruma.
target("textmate")
    set_kind("static")
    add_files("vendor/textmate/src/*.cpp")
    remove_files("vendor/textmate/src/c_api.cpp",
                 "vendor/textmate/src/session.cpp",
                 "vendor/textmate/src/syntax_highlighter.cpp")
    add_includedirs("vendor/textmate/src", {public = true})
    add_includedirs("vendor/rapidjson/include", {public = true})
    on_load(function (target)
        import("lib.detect.find_program")
        local pkg = find_program("pkg-config")
        if not pkg then
            raise("pkg-config is required to locate Oniguruma")
        end
        if os.execv(pkg, {"--exists", "oniguruma"}, {try = true}) ~= 0 then
            raise("Oniguruma development files not found (pkg-config oniguruma)")
        end
        local function flags(flag)
            local list = {}
            for item in os.iorunv(pkg, {flag, "oniguruma"}):gmatch("%S+") do
                table.insert(list, item)
            end
            return list
        end
        target:add("cxflags", flags("--cflags"), {public = true})
        target:add("ldflags", flags("--libs"), {public = true})
    end)
    on_install(function (target)
        -- Internal static library; only the editor binary is installed.
    end)

-- GTK font rendering and its GUI tests: flags come from pkg-config on Linux.
target("gtk-flags")
    set_kind("static")
    set_default(false)
    on_load(function (target)
        import("lib.detect.find_program")
        local pkg = find_program("pkg-config")
        if not pkg then
            return
        end
        local packages = {"fontconfig", "gtk+-3.0", "pangocairo", "pangoft2"}
        local exists = {"--exists"}
        table.join2(exists, packages)
        if os.execv(pkg, exists, {try = true}) ~= 0 then
            return
        end
        local function flags(flag)
            local args = {flag}
            table.join2(args, packages)
            local list = {}
            for item in os.iorunv(pkg, args):gmatch("%S+") do
                table.insert(list, item)
            end
            return list
        end
        target:add("cxflags", flags("--cflags"), {public = true})
        target:add("ldflags", flags("--libs"), {public = true})
    end)
    on_install(function (target)
        -- Internal flag carrier; nothing to install.
    end)

target("editor-core")
    set_kind("static")
    add_files("src/*.cpp")
    remove_files("src/main.cpp")
    add_deps("textmate", "gtk-flags")
    add_includedirs("vendor/rapidjson/include", {public = true})
    if is_plat("linux") then
        add_syslinks("pthread")
    end
    on_load(function (target)
        import("lib.detect.find_program")
        local wx = find_program("wx-config")
        if not wx then
            raise("wxWidgets not found: install wxWidgets 3.2+ with the STC component")
        end
        local function flags(argv)
            local list = {}
            for item in os.iorunv(wx, argv):gmatch("%S+") do
                table.insert(list, item)
            end
            return list
        end
        target:add("cxflags", flags({"--cxxflags"}), {public = true})
        target:add("ldflags", flags({"--libs", "core,base,stc"}), {public = true})
    end)
    on_install(function (target)
        -- Internal static library; only the editor binary is installed.
    end)

target("another-simple-editor")
    set_kind("binary")
    add_files("src/main.cpp")
    add_deps("editor-core", "gtk-flags")
    after_build(function (target)
        local projectdir = os.projectdir()
        local targetdir = target:targetdir()
        -- Runtime assets live next to the executable.
        os.cp(path.join(projectdir, "assets"), path.join(targetdir, "assets"))
        -- Compile catalogs with msgfmt, or with the bundled Python fallback
        -- where the gettext tools are not available.
        local probe = path.join(targetdir, ".msgfmt-probe")
        local program, prefix
        if os.execv("msgfmt", {"--version"},
                    {try = true, stdout = probe, stderr = probe}) == 0 then
            program = "msgfmt"
            prefix = {}
        elseif os.execv("python3", {"--version"},
                        {try = true, stdout = probe, stderr = probe}) == 0 then
            program = "python3"
            prefix = {path.join(projectdir, "tools", "po_to_mo.py")}
        end
        os.tryrm(probe)
        if program then
            for _, catalog in ipairs(os.files(path.join(projectdir, "locale", "*.po"))) do
                local language = path.basename(catalog)
                local directory = path.join(targetdir, "locale", language, "LC_MESSAGES")
                os.mkdir(directory)
                local output = path.join(directory, "another-simple-editor.mo")
                os.tryrm(output)
                local argv = table.join(prefix, {"--check", "-o", output, catalog})
                os.execv(program, argv)
            end
        end
    end)
    on_install(function (target)
        local projectdir = os.projectdir()
        local prefix = target:installdir()
        local function install_file(source, destination)
            os.mkdir(path.directory(destination))
            os.cp(source, destination)
        end
        install_file(target:targetfile(), path.join(prefix, "bin", "another-simple-editor"))
        os.cp(path.join(projectdir, "assets"),
              path.join(prefix, "share", "another-simple-editor", "assets"))
        local licenses = path.join(prefix, "share", "doc", "another-simple-editor", "licenses")
        install_file(path.join(projectdir, "vendor/textmate/LICENSE"), path.join(licenses, "textmate"))
        install_file(path.join(projectdir, "vendor/oniguruma/COPYING"), path.join(licenses, "oniguruma"))
        install_file(path.join(projectdir, "vendor/rapidjson/LICENSE"), path.join(licenses, "rapidjson"))
        local locale = path.join(target:targetdir(), "locale")
        if os.isdir(locale) then
            os.cp(locale, path.join(prefix, "share", "locale"))
        end
    end)

-- Tests are not built by a plain `xmake`; use `xmake check`.
target("rust-highlighting-test")
    set_kind("binary")
    set_default(false)
    add_files("tests/rust_highlighting_test.cpp")
    add_deps("textmate")

target("snippet-test")
    set_kind("binary")
    set_default(false)
    add_files("tests/snippet_test.cpp", "src/snippet.cpp")

target("completion-filter-test")
    set_kind("binary")
    set_default(false)
    add_files("tests/completion_filter_test.cpp")
    add_deps("editor-core")

target("build-config-test")
    set_kind("binary")
    set_default(false)
    add_files("tests/build_config_test.cpp")
    add_deps("editor-core")

target("build-artifacts-test")
    set_kind("binary")
    set_default(false)
    add_files("tests/build_artifacts_test.cpp")
    add_deps("editor-core")

target("lsp-session-test")
    set_kind("binary")
    set_default(false)
    add_files("tests/lsp_session_test.cpp")
    add_deps("editor-core")
    if is_plat("linux") then
        add_syslinks("pthread")
    end

if is_host("linux") then
    target("pixel-font-rendering-test")
        set_kind("binary")
        set_default(false)
        add_files("tests/pixel_font_rendering_test.cpp")
        add_deps("editor-core", "gtk-flags")

    target("editor-build-run-test")
        set_kind("binary")
        set_default(false)
        add_files("tests/editor_build_run_test.cpp")
        add_deps("editor-core", "gtk-flags")

    target("editor-completion-test")
        set_kind("binary")
        set_default(false)
        add_files("tests/editor_completion_test.cpp")
        add_deps("editor-core", "gtk-flags")
end

task("check")
    set_menu {
        usage = "xmake check",
        description = "Build all test targets and run the test suite"
    }
    on_run(function ()
        local projectdir = os.projectdir()
        local code = os.execv(os.programfile(), {"build", "-a"}, {curdir = projectdir, try = true})
        if code ~= 0 then
            raise("failed to build the test targets")
        end

        import("core.project.project")
        import("core.project.config")
        config.load()
        local function binary(name)
            local target = project.target(name)
            if not target then
                return path.join(projectdir, "build", name)
            end
            return path.absolute(target:targetfile(), projectdir)
        end

        -- Deterministic clangd fixture for the context completion tests.
        local fixture = path.join(projectdir, "build", "test-fixtures")
        os.tryrm(fixture)
        os.mkdir(fixture)
        local clangd = path.join(fixture, "clangd")
        os.cp(path.join(projectdir, "tests", "context_completion_server.py"), clangd)
        os.execv("chmod", {"0755", clangd}, {try = true})

        local fixture_path = fixture .. path.envsep() .. (os.getenv("PATH") or "")
        local gui = {GDK_BACKEND = "x11"}
        local completion_env = function (extra)
            local envs = {PATH = fixture_path, GDK_BACKEND = "x11"}
            for name, value in pairs(extra or {}) do
                envs[name] = value
            end
            return envs
        end

        local tests = {
            {name = "rust-highlighting", file = binary("rust-highlighting-test"),
             args = {path.join(projectdir, "assets/grammars/rust.tmLanguage.json")}},
            {name = "snippet", file = binary("snippet-test")},
            {name = "completion-filter", file = binary("completion-filter-test")},
            {name = "build-config", file = binary("build-config-test")},
            {name = "build-artifacts", file = binary("build-artifacts-test")},
            {name = "lsp-session", file = binary("lsp-session-test"),
             args = {"python3", path.join(projectdir, "tests/lsp_completion_server.py")}, timeout = 30000},
        }

        if os.host() == "linux" then
            table.join2(tests, {
                {name = "pixel-font-rendering", file = binary("pixel-font-rendering-test"), envs = gui},
                {name = "editor-build-run", file = binary("editor-build-run-test"), envs = gui, timeout = 20000},
                {name = "editor-completion", file = binary("editor-completion-test"), envs = gui, timeout = 25000},
                {name = "editor-completion-wayland-position", file = binary("editor-completion-test"),
                 args = {"wayland-position"}, timeout = 25000},
                {name = "editor-completion-rapid-selection", file = binary("editor-completion-test"),
                 args = {"rapid-selection"}, envs = gui, timeout = 25000},
                {name = "editor-completion-member", file = binary("editor-completion-test"),
                 args = {"member-completion"}, envs = gui, timeout = 25000},
                {name = "editor-completion-standard-library", file = binary("editor-completion-test"),
                 args = {"standard-library"}, envs = gui, timeout = 25000},
                {name = "editor-completion-header", file = binary("editor-completion-test"),
                 args = {"header-completion"}, envs = gui, timeout = 25000},
                {name = "editor-completion-header-rapid", file = binary("editor-completion-test"),
                 args = {"header-rapid"}, envs = gui, timeout = 25000},
                {name = "editor-completion-real-printf", file = binary("editor-completion-test"),
                 args = {"real-printf-parameters"}, envs = gui, timeout = 25000},
                {name = "editor-completion-printf-no-extra", file = binary("editor-completion-test"),
                 args = {"real-printf-no-extra"}, envs = gui, timeout = 25000},
                {name = "editor-completion-token-context", file = binary("editor-completion-test"),
                 args = {"token-context"}, envs = completion_env(), timeout = 25000},
                {name = "editor-completion-ranking", file = binary("editor-completion-test"),
                 args = {"ranking"}, envs = completion_env({ASE_TEST_RANKING = "1"}), timeout = 25000},
                {name = "editor-completion-ranking-manual", file = binary("editor-completion-test"),
                 args = {"ranking-manual"}, envs = completion_env({ASE_TEST_RANKING = "1"}), timeout = 25000},
                {name = "editor-completion-variadic-parameters", file = binary("editor-completion-test"),
                 args = {"variadic-parameters"}, envs = completion_env({ASE_TEST_VARIADIC = "1"}), timeout = 25000},
                {name = "editor-completion-incomplete", file = binary("editor-completion-test"),
                 args = {"default"}, envs = completion_env({ASE_TEST_INCOMPLETE = "1"}), timeout = 25000},
            })
        end

        local passed, skipped, failed = 0, 0, 0
        for _, test in ipairs(tests) do
            if not os.isfile(test.file) then
                print("[FAIL] %s: missing binary %s", test.name, test.file)
                failed = failed + 1
            else
                local opt = {try = true, curdir = projectdir}
                if test.envs then opt.envs = test.envs end
                if test.timeout then opt.timeout = test.timeout end
                local result = os.execv(test.file, test.args or {}, opt)
                if result == 0 then
                    print("[PASS] %s", test.name)
                    passed = passed + 1
                elseif result == 77 then
                    print("[SKIP] %s", test.name)
                    skipped = skipped + 1
                else
                    print("[FAIL] %s (exit code %s)", test.name, tostring(result))
                    failed = failed + 1
                end
            end
        end

        os.tryrm(fixture)
        print("%d passed, %d skipped, %d failed", passed, skipped, failed)
        if failed > 0 then
            raise("%d test(s) failed", failed)
        end
    end)
