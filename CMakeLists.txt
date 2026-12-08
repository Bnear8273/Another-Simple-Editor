cmake_minimum_required(VERSION 3.16)
project(AnotherSimpleEditor LANGUAGES C CXX)

include(GNUInstallDirs)
include(CTest)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(BUILD_SHARED_LIBS OFF)
set(BUILD_TEST OFF)
set(INSTALL_DOCUMENTATION OFF)
# Oniguruma declares these as options after setting an older policy version.
# Keep the values above when configuring a fresh build directory.
set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
add_subdirectory(vendor/oniguruma EXCLUDE_FROM_ALL)
set_property(GLOBAL PROPERTY JOB_POOLS textmate_compile=2)
file(GLOB TEXTMATE_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/vendor/textmate/src/*.cpp")
list(FILTER TEXTMATE_SOURCES EXCLUDE REGEX "/(c_api|session|syntax_highlighter)\\.cpp$")
add_library(textmate STATIC ${TEXTMATE_SOURCES})
set_property(TARGET textmate PROPERTY JOB_POOL_COMPILE textmate_compile)
target_include_directories(textmate PUBLIC vendor/textmate/src PRIVATE vendor/rapidjson/include)
target_link_libraries(textmate PUBLIC onig)

find_package(Threads REQUIRED)
find_package(wxWidgets REQUIRED COMPONENTS core base stc)
include(${wxWidgets_USE_FILE})

set(EDITOR_SOURCES
    src/editor_frame.cpp
    src/editor_build_settings.cpp
    src/build_config.cpp
    src/build_run.cpp
    src/build_artifacts.cpp
    src/child_process.cpp
    src/completion_manager.cpp
    src/snippet.cpp
    src/completion_filter.cpp
    src/completion_popup.cpp
    src/lsp_framing.cpp
    src/lsp_protocol.cpp
    src/lsp_transport.cpp
    src/lsp_session.cpp
    src/editor_behavior.cpp
    src/editor_file.cpp
    src/editor_find.cpp
    src/editor_settings.cpp
    src/editor_theme.cpp
    src/textmate_highlighter.cpp)
add_executable(another-simple-editor src/main.cpp ${EDITOR_SOURCES})
target_include_directories(another-simple-editor PRIVATE vendor/rapidjson/include)
target_link_libraries(another-simple-editor PRIVATE ${wxWidgets_LIBRARIES} textmate Threads::Threads)
file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/assets" DESTINATION "${CMAKE_CURRENT_BINARY_DIR}")
install(DIRECTORY assets DESTINATION "${CMAKE_INSTALL_DATADIR}/another-simple-editor")
install(FILES vendor/textmate/LICENSE vendor/oniguruma/COPYING vendor/rapidjson/LICENSE
        DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/another-simple-editor/licenses")

if(UNIX AND NOT APPLE AND "${wxWidgets_DEFINITIONS}" MATCHES "__WXGTK__")
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(GTK_FONT_RENDERING REQUIRED IMPORTED_TARGET
                      fontconfig gtk+-3.0 pangocairo pangoft2>=1.48)
    target_link_libraries(another-simple-editor PRIVATE PkgConfig::GTK_FONT_RENDERING)
    if(BUILD_TESTING)
        add_executable(pixel-font-rendering-test tests/pixel_font_rendering_test.cpp)
        target_link_libraries(pixel-font-rendering-test PRIVATE ${wxWidgets_LIBRARIES} PkgConfig::GTK_FONT_RENDERING)
        add_test(NAME pixel-font-rendering COMMAND pixel-font-rendering-test)
        set_tests_properties(pixel-font-rendering PROPERTIES SKIP_RETURN_CODE 77)
    endif()
endif()

# Translation catalogs are optional at build time. The application falls back
# to its source strings when no catalog exists for the active system locale.
find_program(MSGFMT_EXECUTABLE msgfmt)
if(NOT MSGFMT_EXECUTABLE)
    # Fall back to the bundled compiler so catalogs are still built where the
    # gettext tools are not installed (for example on Windows).
    find_package(Python3 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        set(MSGFMT_EXECUTABLE "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/po_to_mo.py")
    endif()
endif()
if(MSGFMT_EXECUTABLE)
    file(GLOB TRANSLATION_FILES CONFIGURE_DEPENDS
         "${CMAKE_CURRENT_SOURCE_DIR}/locale/*.po")
    set(COMPILED_TRANSLATIONS)
    foreach(translation IN LISTS TRANSLATION_FILES)
        get_filename_component(language ${translation} NAME_WE)
        set(catalog_dir "${CMAKE_CURRENT_BINARY_DIR}/locale/${language}/LC_MESSAGES")
        set(catalog "${catalog_dir}/another-simple-editor.mo")
        add_custom_command(
            OUTPUT "${catalog}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${catalog_dir}"
            COMMAND ${MSGFMT_EXECUTABLE} --check -o "${catalog}" "${translation}"
            DEPENDS "${translation}"
            VERBATIM)
        list(APPEND COMPILED_TRANSLATIONS "${catalog}")
        install(FILES "${catalog}"
                DESTINATION "${CMAKE_INSTALL_DATADIR}/locale/${language}/LC_MESSAGES")
    endforeach()
    if(COMPILED_TRANSLATIONS)
        add_custom_target(another-simple-editor-translations ALL DEPENDS ${COMPILED_TRANSLATIONS})
    endif()
else()
    message(STATUS "msgfmt not found; building without translation catalogs")
endif()

install(TARGETS another-simple-editor RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

if(BUILD_TESTING)
    add_executable(rust-highlighting-test tests/rust_highlighting_test.cpp)
    target_link_libraries(rust-highlighting-test PRIVATE textmate)
    add_test(NAME rust-highlighting COMMAND rust-highlighting-test
             "${CMAKE_CURRENT_SOURCE_DIR}/assets/grammars/rust.tmLanguage.json")
    add_executable(snippet-test tests/snippet_test.cpp src/snippet.cpp)
    add_test(NAME snippet COMMAND snippet-test)
    add_executable(completion-filter-test tests/completion_filter_test.cpp src/completion_filter.cpp src/lsp_protocol.cpp)
    target_include_directories(completion-filter-test PRIVATE vendor/rapidjson/include)
    target_link_libraries(completion-filter-test PRIVATE ${wxWidgets_LIBRARIES})
    add_test(NAME completion-filter COMMAND completion-filter-test)
    add_executable(build-config-test tests/build_config_test.cpp src/build_config.cpp)
    target_link_libraries(build-config-test PRIVATE ${wxWidgets_LIBRARIES})
    add_test(NAME build-config COMMAND build-config-test)
    add_executable(build-artifacts-test tests/build_artifacts_test.cpp src/build_artifacts.cpp)
    target_link_libraries(build-artifacts-test PRIVATE ${wxWidgets_LIBRARIES})
    add_test(NAME build-artifacts COMMAND build-artifacts-test)
    find_package(Python3 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_executable(lsp-session-test tests/lsp_session_test.cpp
            src/lsp_session.cpp src/lsp_transport.cpp src/lsp_protocol.cpp src/lsp_framing.cpp)
        target_include_directories(lsp-session-test PRIVATE vendor/rapidjson/include)
        target_link_libraries(lsp-session-test PRIVATE ${wxWidgets_LIBRARIES} Threads::Threads)
        add_test(NAME lsp-session COMMAND lsp-session-test
            "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/lsp_completion_server.py")
        set_tests_properties(lsp-session PROPERTIES TIMEOUT 30)
    endif()
endif()

# Exercise real editor input and completion on a display (for example Xvfb).
if(BUILD_TESTING AND TARGET PkgConfig::GTK_FONT_RENDERING)
    add_executable(editor-build-run-test tests/editor_build_run_test.cpp ${EDITOR_SOURCES})
    target_include_directories(editor-build-run-test PRIVATE vendor/rapidjson/include)
    target_link_libraries(editor-build-run-test PRIVATE ${wxWidgets_LIBRARIES} textmate Threads::Threads PkgConfig::GTK_FONT_RENDERING)
    add_test(NAME editor-build-run COMMAND editor-build-run-test)
    set_tests_properties(editor-build-run PROPERTIES TIMEOUT 20 ENVIRONMENT "GDK_BACKEND=x11")
    add_executable(editor-completion-test tests/editor_completion_test.cpp ${EDITOR_SOURCES})
    target_include_directories(editor-completion-test PRIVATE vendor/rapidjson/include)
    target_link_libraries(editor-completion-test PRIVATE ${wxWidgets_LIBRARIES} textmate Threads::Threads PkgConfig::GTK_FONT_RENDERING)
    add_test(NAME editor-completion COMMAND editor-completion-test)
    add_test(NAME editor-completion-wayland-position COMMAND editor-completion-test wayland-position)
    add_test(NAME editor-completion-rapid-selection COMMAND editor-completion-test rapid-selection)
    add_test(NAME editor-completion-member COMMAND editor-completion-test member-completion)
    add_test(NAME editor-completion-standard-library COMMAND editor-completion-test standard-library)
    add_test(NAME editor-completion-header COMMAND editor-completion-test header-completion)
    add_test(NAME editor-completion-header-rapid COMMAND editor-completion-test header-rapid)
    add_test(NAME editor-completion-real-printf COMMAND editor-completion-test real-printf-parameters)
    add_test(NAME editor-completion-printf-no-extra COMMAND editor-completion-test real-printf-no-extra)
    if(Python3_Interpreter_FOUND)
        add_test(NAME editor-completion-token-context COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/run_context_completion_test.py" $<TARGET_FILE:editor-completion-test>)
        add_test(NAME editor-completion-ranking COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/run_context_completion_test.py" $<TARGET_FILE:editor-completion-test> ranking)
        add_test(NAME editor-completion-ranking-manual COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/run_context_completion_test.py" $<TARGET_FILE:editor-completion-test> ranking-manual)
        add_test(NAME editor-completion-variadic-parameters COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/run_context_completion_test.py" $<TARGET_FILE:editor-completion-test> variadic-parameters)
        add_test(NAME editor-completion-incomplete COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/run_context_completion_test.py" $<TARGET_FILE:editor-completion-test> incomplete)
        set_tests_properties(editor-completion-token-context editor-completion-incomplete editor-completion-ranking editor-completion-ranking-manual editor-completion-variadic-parameters PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 25 ENVIRONMENT "GDK_BACKEND=x11")
    endif()
    set_tests_properties(editor-completion editor-completion-rapid-selection editor-completion-member editor-completion-standard-library editor-completion-header editor-completion-header-rapid editor-completion-real-printf editor-completion-printf-no-extra PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 25 ENVIRONMENT "GDK_BACKEND=x11")
    # This one intentionally runs on the active backend: it only has meaning on Wayland.
    set_tests_properties(editor-completion-wayland-position PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 25)
endif()
