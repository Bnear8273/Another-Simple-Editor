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
set_encodings("utf-8")

add_rules("mode.debug", "mode.release")
add_cxflags(is_mode("debug") and "/MTd" or "/MT", {tools = "cl"})

-- On Windows wxWidgets is a regular installation pointed to by --wx_sdk or the
-- WXWIN environment variable, and Oniguruma is built from vendor/oniguruma.
-- Elsewhere both are located through wx-config and pkg-config.
option("wx_sdk")
    set_showmenu(true)
    set_description("wxWidgets root directory (defaults to the WXWIN environment variable)")
option_end()

-- TextMate grammars link the system Oniguruma.
if is_plat("windows") then
    target("onig")
        set_kind("static")
        -- Same source list as vendor/oniguruma/CMakeLists.txt. The remaining
        -- data tables are included by these files and cannot be compiled alone.
        add_files(
            "vendor/oniguruma/src/regerror.c", "vendor/oniguruma/src/regparse.c",
            "vendor/oniguruma/src/regext.c", "vendor/oniguruma/src/regcomp.c",
            "vendor/oniguruma/src/regexec.c", "vendor/oniguruma/src/reggnu.c",
            "vendor/oniguruma/src/regenc.c", "vendor/oniguruma/src/regsyntax.c",
            "vendor/oniguruma/src/regtrav.c", "vendor/oniguruma/src/regversion.c",
            "vendor/oniguruma/src/st.c", "vendor/oniguruma/src/onig_init.c",
            "vendor/oniguruma/src/unicode.c", "vendor/oniguruma/src/ascii.c",
            "vendor/oniguruma/src/utf8.c", "vendor/oniguruma/src/utf16_be.c",
            "vendor/oniguruma/src/utf16_le.c", "vendor/oniguruma/src/utf32_be.c",
            "vendor/oniguruma/src/utf32_le.c", "vendor/oniguruma/src/euc_jp.c",
            "vendor/oniguruma/src/sjis.c", "vendor/oniguruma/src/iso8859_1.c",
            "vendor/oniguruma/src/iso8859_2.c", "vendor/oniguruma/src/iso8859_3.c",
            "vendor/oniguruma/src/iso8859_4.c", "vendor/oniguruma/src/iso8859_5.c",
            "vendor/oniguruma/src/iso8859_6.c", "vendor/oniguruma/src/iso8859_7.c",
            "vendor/oniguruma/src/iso8859_8.c", "vendor/oniguruma/src/iso8859_9.c",
            "vendor/oniguruma/src/iso8859_10.c", "vendor/oniguruma/src/iso8859_11.c",
            "vendor/oniguruma/src/iso8859_13.c", "vendor/oniguruma/src/iso8859_14.c",
            "vendor/oniguruma/src/iso8859_15.c", "vendor/oniguruma/src/iso8859_16.c",
            "vendor/oniguruma/src/euc_tw.c", "vendor/oniguruma/src/euc_kr.c",
            "vendor/oniguruma/src/big5.c", "vendor/oniguruma/src/gb18030.c",
            "vendor/oniguruma/src/koi8_r.c", "vendor/oniguruma/src/cp1251.c",
            "vendor/oniguruma/src/euc_jp_prop.c", "vendor/oniguruma/src/sjis_prop.c",
            "vendor/oniguruma/src/unicode_unfold_key.c",
            "vendor/oniguruma/src/unicode_fold1_key.c",
            "vendor/oniguruma/src/unicode_fold2_key.c",
            "vendor/oniguruma/src/unicode_fold3_key.c",
            "vendor/oniguruma/src/regposix.c", "vendor/oniguruma/src/regposerr.c")
        add_includedirs("vendor/oniguruma/src", {public = true})
        add_defines("ONIG_STATIC", {public = true})
        add_defines("HAVE_CONFIG_H", "USE_POSIX_API", "USE_BINARY_COMPATIBLE_POSIX_API")
        on_load(function (target)
            -- Oniguruma ships a ready-made Windows configuration header.
            local dir = path.join(os.projectdir(), "build", "oniguruma")
            os.mkdir(dir)
            local header = path.join(dir, "config.h")
            if not os.isfile(header) then
                os.cp(path.join(os.projectdir(), "vendor/oniguruma/src/config.h.win64"), header)
            end
            target:add("includedirs", dir, {public = true})
        end)
        on_install(function (target)
            -- Internal static library; only the editor binary is installed.
        end)
end

target("textmate")
    set_kind("static")
    add_files("vendor/textmate/src/*.cpp")
    remove_files("vendor/textmate/src/c_api.cpp",
                 "vendor/textmate/src/session.cpp",
                 "vendor/textmate/src/syntax_highlighter.cpp")
    add_includedirs("vendor/textmate/src", {public = true})
    add_includedirs("vendor/rapidjson/include", {public = true})
    if is_plat("windows") then
        add_deps("onig")
    end
    on_load(function (target)
        if is_plat("windows") then
            return
        end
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
        if is_plat("windows") then
            -- A static wxWidgets build: point at it with --wx_sdk or WXWIN.
            local root = get_config("wx_sdk") or os.getenv("WXWIN")
            if not root then
                raise("wxWidgets not found: pass --wx_sdk=<dir> or set the WXWIN environment variable")
            end
            local msvc = (get_config("toolchain") or "msvc") == "msvc"
            local libdir = msvc and "lib/vc_x64_lib" or "lib/gcc_lib"
            if not os.isdir(path.join(root, libdir)) then
                libdir = msvc and "lib/gcc_lib" or "lib/vc_x64_lib"
            end
            target:add("includedirs", path.join(root, "include"), {public = true})
            target:add("includedirs", path.join(root, libdir, "mswu"), {public = true})
            target:add("defines", "__WXMSW__", "_UNICODE", "UNICODE", "wxUSE_GUI=1", {public = true})
            target:add("linkdirs", path.join(root, libdir), {public = true})
            -- Take the release number from the installed libraries so that both
            -- the 3.2 and 3.3 layouts work; 3.3 also needs Lexilla, WebP and
            -- LunaSVG.
            local version = "32"
            for _, file in ipairs(os.files(path.join(root, libdir, "*wxmsw*u_core.*"))) do
                local found = path.filename(file):match("wxmsw(%d+)u_core")
                if found then
                    version = found
                end
            end
            local msw = "wxmsw" .. version .. "u"
            -- Order matters for a static wxWidgets: dependants before their deps.
            local function has_lib(name)
                return #os.files(path.join(root, libdir, "*" .. name .. ".*")) > 0
            end
            local links = {msw .. "_stc", "wxscintilla"}
            if has_lib("wxlexilla") then
                table.insert(links, "wxlexilla")
            end
            table.insert(links, msw .. "_core")
            table.insert(links, "wxbase" .. version .. "u")
            if has_lib("wxwebp") then
                table.insert(links, "wxwebp")
            end
            for _, name in ipairs({"wxpng", "wxjpeg", "wxtiff", "wxzlib", "wxregexu", "wxexpat"}) do
                table.insert(links, name)
            end
            if has_lib("wxlunasvg") then
                table.insert(links, "wxlunasvg")
            end
            target:add("links", links, {public = true})
            target:add("syslinks", "ole32", "oleaut32", "uuid", "gdi32", "comdlg32", "shell32",
                       "advapi32", "user32", "kernel32", "winspool", "comctl32", "ws2_32",
                       "wininet", "oleacc", "uxtheme", "gdiplus", "msimg32", "winmm",
                       "shlwapi", "version", "rpcrt4", "imm32", {public = true})
            return
        end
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
    if is_plat("windows") then
        add_files("assets/app.rc")
        -- Keep the MinGW runtime inside the executable, so it starts without
        -- libstdc++-6.dll and friends next to it.
        add_ldflags("-static", "-mwindows", {tools = {"gcc", "gxx"}, force = true})
        add_ldflags("/SUBSYSTEM:WINDOWS", {tools = "link", force = true})
    end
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
