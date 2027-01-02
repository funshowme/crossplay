cmake_minimum_required(VERSION 3.20)
project(crossplay VERSION 0.2.0 LANGUAGES C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

if(MSVC)
    add_compile_options(/W4 /utf-8)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()
if(MINGW)
    # The programs start with wmain, which receives arguments in every language.
    set(unicode_main -municode)
endif()

# Everything except main.c is a library, so that the tests can use it too.
add_library(crossplay_core STATIC
    # Helpers
    src/buffer.c src/text.c src/json.c src/lang.c
    # The AIs
    src/ai.c src/ai_claude.c src/ai_codex.c src/ai_agy.c src/ai_opencode.c src/acp.c src/turn.c
    # The chat room
    src/team.c src/chat.c src/prompt.c src/room.c src/watch.c src/home.c src/lineup.c
    # The terminal
    src/terminal.c src/keys.c src/editor.c src/screen.c src/draw.c src/view.c
    # What is in the window
    src/side.c src/talk.c src/menu.c src/start.c src/form.c src/allow.c src/setup.c src/tui.c)
target_include_directories(crossplay_core PUBLIC src)
target_compile_definitions(crossplay_core PUBLIC CROSSPLAY_VERSION="${PROJECT_VERSION}")
if(WIN32)
    target_sources(crossplay_core PRIVATE
        src/files_windows.c src/process_windows.c src/terminal_windows.c)
    target_compile_definitions(crossplay_core PUBLIC _WIN32_WINNT=0x0601)
else()
    target_sources(crossplay_core PRIVATE
        src/files_posix.c src/process_posix.c src/terminal_posix.c)
    target_compile_definitions(crossplay_core PUBLIC _XOPEN_SOURCE=700)
    if(APPLE)
        target_compile_definitions(crossplay_core PUBLIC _DARWIN_C_SOURCE)
    endif()
endif()

add_executable(crossplay src/main.c)
target_link_libraries(crossplay PRIVATE crossplay_core ${unicode_main})
install(TARGETS crossplay RUNTIME DESTINATION bin)

include(CTest)
if(BUILD_TESTING)
    set(work "${CMAKE_CURRENT_BINARY_DIR}/test-files")
    add_test(NAME clean COMMAND "${CMAKE_COMMAND}" -E rm -rf "${work}")
    add_test(NAME create COMMAND "${CMAKE_COMMAND}" -E make_directory "${work}")
    set_tests_properties(clean PROPERTIES FIXTURES_SETUP empty)
    set_tests_properties(create PROPERTIES FIXTURES_REQUIRED empty FIXTURES_SETUP files)

    foreach(name text keys terminal screen draw start form allow files watch lang team lineup ai acp
            paths gaps tui_gaps process turn room tui)
        add_executable(test_${name} tests/test_${name}.c)
        target_link_libraries(test_${name} PRIVATE crossplay_core)
    endforeach()
    # These look at what a terminal would show.
    foreach(name terminal screen draw start form allow gaps tui_gaps tui)
        target_sources(test_${name} PRIVATE tests/fake_terminal.c)
    endforeach()
    # These look for programs in a folder of their own.
    foreach(name start lineup form gaps tui_gaps room tui)
        target_sources(test_${name} PRIVATE tests/fake_path.c)
    endforeach()
    add_executable(mock_ai tests/mock_ai.c)
    target_link_libraries(mock_ai PRIVATE crossplay_core ${unicode_main})
    target_link_libraries(test_process PRIVATE ${unicode_main})

    add_test(NAME text COMMAND test_text)
    add_test(NAME keys COMMAND test_keys)
    add_test(NAME terminal COMMAND test_terminal)
    add_test(NAME screen COMMAND test_screen)
    add_test(NAME draw COMMAND test_draw)
    add_test(NAME start COMMAND test_start "$<TARGET_FILE:mock_ai>" "${work}/start")
    add_test(NAME form COMMAND test_form "$<TARGET_FILE:mock_ai>" "${work}/form")
    add_test(NAME allow COMMAND test_allow)
    add_test(NAME files COMMAND test_files "${work}/files")
    add_test(NAME watch COMMAND test_watch "${work}/watch")
    add_test(NAME lang COMMAND test_lang)
    add_test(NAME team COMMAND test_team)
    add_test(NAME lineup COMMAND test_lineup "$<TARGET_FILE:mock_ai>" "${work}/lineup")
    add_test(NAME ai COMMAND test_ai "${CMAKE_CURRENT_SOURCE_DIR}/tests/events")
    add_test(NAME acp COMMAND test_acp "${work}/acp")
    add_test(NAME paths COMMAND test_paths)
    add_test(NAME gaps COMMAND test_gaps "${work}/gaps")
    add_test(NAME tui_gaps COMMAND test_tui_gaps "$<TARGET_FILE:mock_ai>" "${work}/tui_gaps")
    add_test(NAME process COMMAND test_process "$<TARGET_FILE:test_process>" "${work}/process")
    add_test(NAME turn COMMAND test_turn "$<TARGET_FILE:mock_ai>" "${work}/turn")
    add_test(NAME room COMMAND test_room "$<TARGET_FILE:mock_ai>" "${work}/room")
    add_test(NAME tui COMMAND test_tui "$<TARGET_FILE:mock_ai>" "${work}/tui")
    set_tests_properties(files watch start lineup form acp gaps tui_gaps process turn room tui
        PROPERTIES FIXTURES_REQUIRED files TIMEOUT 60)
    set_tests_properties(terminal PROPERTIES TIMEOUT 60)
    # This one starts the whole program, which would use the language of the computer.
    set_tests_properties(tui tui_gaps PROPERTIES ENVIRONMENT "CROSSPLAY_LANG=zh")

    add_test(NAME readme COMMAND "${CMAKE_COMMAND}" "-DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/readme.cmake")

    set(cases usage language talk untrusted exit_codes check home)
    if(NOT WIN32)
        list(APPEND cases interrupt)
    endif()
    foreach(case IN LISTS cases)
        add_test(NAME cli_${case} COMMAND "${CMAKE_COMMAND}"
            "-DCROSSPLAY=$<TARGET_FILE:crossplay>" "-DMOCK=$<TARGET_FILE:mock_ai>" "-DCASE=${case}"
            "-DVERSION=${PROJECT_VERSION}" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli.cmake")
        set_tests_properties(cli_${case} PROPERTIES TIMEOUT 60)
    endforeach()
endif()
