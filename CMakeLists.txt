cmake_minimum_required(VERSION 3.21)
project(CanDesk VERSION 0.11.1 LANGUAGES CXX)
# The numeric CMake version remains package-compatible; the product and CLI
# explicitly identify prerelease builds.
set(CANDESK_PRODUCT_VERSION "${PROJECT_VERSION}-preview")
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

find_package(Qt6 6.4 REQUIRED COMPONENTS Core Widgets)
if(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 8)
    find_package(Qt6 6.4 REQUIRED COMPONENTS Network)
endif()
find_package(Threads REQUIRED)
# Seed new cache entries from pre-rename builds without overriding an explicit CanDesk option.
foreach(_opt IN ITEMS ENABLE_SERIALPORT ENABLE_ZLG_RX ZLG_SDK_ROOT BUILD_STRESS_TEST)
    if(DEFINED RADARDESK_${_opt} AND NOT DEFINED CANDESK_${_opt})
        if(_opt STREQUAL "ZLG_SDK_ROOT")
            set(CANDESK_${_opt} "${RADARDESK_${_opt}}" CACHE PATH "ZLG SDK root")
        else()
            set(CANDESK_${_opt} "${RADARDESK_${_opt}}" CACHE BOOL "Migrated from RadarDesk")
        endif()
    endif()
endforeach()
option(CANDESK_ENABLE_SERIALPORT "Build optional explicit RX/TX Qt SerialPort adapter" ON)
if(CANDESK_ENABLE_SERIALPORT)
    find_package(Qt6 QUIET COMPONENTS SerialPort)
endif()

if(MSVC)
    add_compile_options(/utf-8 /W4)
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

add_library(radardesk_core STATIC core/engine.cpp core/engine.h core/asc_import.cpp core/asc_import.h core/tx_draft_exchange.cpp core/tx_draft_exchange.h dbc/dbc.cpp dbc/dbc.h
            core/fault_trigger.cpp core/fault_trigger.h core/session_catalog.cpp core/session_catalog.h core/demo_story.cpp core/demo_story.h core/workspace_registry.cpp core/workspace_registry.h)
target_include_directories(radardesk_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(radardesk_core PUBLIC Qt6::Core Threads::Threads)
if(NOT WIN32)
    find_package(Iconv REQUIRED)
    target_link_libraries(radardesk_core PRIVATE Iconv::Iconv)
endif()
add_library(radardesk_ui STATIC assets/brand.qrc ui/trace_terminal.cpp ui/trace_terminal.h ui/tx_panel.cpp ui/tx_panel.h ui/can_tx_inspector_state.h
            ui/signal_scope.cpp ui/signal_scope.h ui/dbc_browser.cpp ui/dbc_browser.h
            ui/replay_transport_strip.cpp ui/replay_transport_strip.h
            ui/workspace_chrome.cpp ui/workspace_chrome.h
            ui/session_manager.cpp ui/session_manager.h ui/fault_trigger_panel.cpp ui/fault_trigger_panel.h
            ui/channel_stats.cpp ui/channel_stats.h ui/theme.cpp ui/theme.h ui/demo_story_panel.cpp ui/demo_story_panel.h ui/device_workspace_widgets.cpp ui/device_workspace_widgets.h ui/free_workspace_canvas.cpp ui/free_workspace_canvas.h ui/workspace_desktop_strip.cpp ui/workspace_desktop_strip.h
            ui/terminal_highlight.cpp ui/terminal_highlight.h ui/terminal_highlight_dialog.cpp ui/terminal_highlight_dialog.h
            ui/terminal_highlight_delegate.cpp ui/terminal_highlight_delegate.h
            ui/compact_dock_title.cpp ui/compact_dock_title.h)
target_link_libraries(radardesk_ui PUBLIC radardesk_core Qt6::Widgets)

# Win64 uses the reviewed 200U subset. No configure-time download, import library,
# hardware open, or change to the separate listen-only/active-bench consent gates.
set(_rd_zlg_default OFF)
if(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 8 AND
   (CMAKE_GENERATOR_PLATFORM MATCHES "^[xX]64$" OR
    (NOT CMAKE_GENERATOR_PLATFORM AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64|X86_64)$")))
    set(_rd_zlg_default ON)
endif()
option(CANDESK_ENABLE_ZLG_RX "Compile verified official ZLG Win64 adapter (default listen-only)" ${_rd_zlg_default})
set(CANDESK_ZLG_SDK_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/zlg/200u-x64" CACHE PATH
    "Pinned bundled SDK subset, or the exact same official extracted zlgcan_x64 directory")
add_library(radardesk_can_rx STATIC drivers/can_rx_backend.h drivers/zlg_adapter.cpp
    drivers/zlg_rx_policy.cpp drivers/zlg_rx_policy.h
    drivers/can_rx_controller.cpp drivers/can_rx_controller.h
    drivers/can_device_panel.cpp drivers/can_device_panel.h)
target_link_libraries(radardesk_can_rx PUBLIC radardesk_ui Qt6::Widgets)
if(CANDESK_ENABLE_ZLG_RX)
    if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
        message(FATAL_ERROR "ZLG adapter requires a Windows x64 Qt build; Linux and x86 use explicit unavailable backend.")
    endif()
    if(NOT CANDESK_ZLG_SDK_ROOT)
        message(FATAL_ERROR "Set CANDESK_ZLG_SDK_ROOT to the official extracted zlgcan_x64 directory.")
    endif()
    # Manifest lives in project source, never in an untrusted SDK override. Only exact
    # vendor files in the list are verified and only runtime entries are deployed.
    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/Zlg200uBundle.cmake")
    foreach(_entry IN LISTS RD_ZLG_HEADERS RD_ZLG_RUNTIME)
        string(REPLACE "|" ";" _parts "${_entry}")
        list(GET _parts 0 _file)
        list(GET _parts 1 _expected)
        if(NOT EXISTS "${CANDESK_ZLG_SDK_ROOT}/${_file}" OR IS_SYMLINK "${CANDESK_ZLG_SDK_ROOT}/${_file}")
            message(FATAL_ERROR "Missing or linked pinned SDK file: ${_file}")
        endif()
        file(SHA256 "${CANDESK_ZLG_SDK_ROOT}/${_file}" _actual)
        if(NOT _actual STREQUAL _expected)
            message(FATAL_ERROR "Official 200U SDK hash mismatch: ${_file}; do not substitute an unreviewed ABI.")
        endif()
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CANDESK_ZLG_SDK_ROOT}/${_file}")
    endforeach()
    target_sources(radardesk_can_rx PRIVATE drivers/zlg_win.cpp)
    target_include_directories(radardesk_can_rx PRIVATE "${CANDESK_ZLG_SDK_ROOT}")
    target_compile_definitions(radardesk_can_rx PRIVATE RADARDESK_HAVE_ZLG_RX=1 WIN32 NOMINMAX WIN32_LEAN_AND_MEAN)
    message(STATUS "CanDesk: ZLG Win64 official SDK header fingerprints verified (default listen-only) (physical hardware not certified)")
else()
    message(STATUS "CanDesk: ZLG SDK adapter disabled; real CAN connection unavailable (file-only probe remains available)")
endif()

add_executable(CanDesk WIN32 app/main.cpp app/mainwindow.cpp app/workbench.cpp app/storyworkflow.cpp app/device_workspace.cpp app/workspace_regression.cpp app/workspace_regression.h app/free_workspace_regression.cpp app/free_workspace_regression.h app/workspace_ui_audit.cpp app/workspace_ui_audit.h app/terminal_highlight_regression.cpp app/terminal_highlight_regression.h app/compact_workspace_regression.cpp app/compact_workspace_regression.h app/tx_inspector_regression.cpp app/tx_inspector_regression.h ui/elided_label.h app/mainwindow.h)
target_sources(CanDesk PRIVATE app/dbc_provenance_regression.cpp app/dbc_provenance_regression.h
                               app/replay_source_audit.cpp app/replay_transport_regression.cpp app/replay_transport_regression.h)
target_sources(CanDesk PRIVATE app/terminal_density_audit.cpp app/terminal_density_audit.h app/terminal_view_test_helpers.h)
target_sources(CanDesk PRIVATE app/data_first_workspace_regression.cpp app/data_first_workspace_regression.h)
target_sources(CanDesk PRIVATE app/session_result_regression.cpp app/session_result_regression.h
                                app/bookmark_window_regression.cpp app/bookmark_window_regression.h
                                app/workspace_navigation_audit.cpp app/workspace_navigation_audit.h)
target_sources(CanDesk PRIVATE app/workspace_font_audit.cpp app/workspace_font_audit.h app/font_render_probe.h)
target_sources(CanDesk PRIVATE app/fault_window_async_audit.cpp app/fault_window_async_audit.h)
target_sources(CanDesk PRIVATE app/archive_find_audit.cpp app/archive_find_audit.h)
target_sources(CanDesk PRIVATE app/replay_csv_audit.cpp app/replay_csv_audit.h
                                app/recovery_transaction_audit.cpp app/recovery_transaction_audit.h
                                app/cross_format_audit.cpp app/cross_format_audit.h)
target_sources(CanDesk PRIVATE app/project_dbc_recovery_audit.cpp app/project_dbc_recovery_audit.h app/dbc_channel_ui_audit.cpp)
target_sources(CanDesk PRIVATE app/bookmark_source_review.cpp app/bookmark_identity_audit.cpp app/bookmark_identity_audit.h)
target_sources(CanDesk PRIVATE app/tx_draft_exchange_audit.cpp app/tx_draft_exchange_audit.h)
target_sources(CanDesk PRIVATE app/endpoint_navigation.h app/endpoint_navigation_audit.cpp app/endpoint_navigation_audit.h)
target_sources(CanDesk PRIVATE app/asc_import_audit.cpp app/asc_import_audit.h app/replay_provenance_ui_audit.cpp app/replay_provenance_ui_audit.h app/replay_health_ui_audit.cpp app/replay_health_ui_audit.h app/rx_flag_provenance_audit.cpp app/rx_flag_provenance_audit.h)
target_sources(CanDesk PRIVATE app/trace_signal_link.cpp app/trace_signal_link_audit.cpp app/trace_signal_link_audit.h)
target_link_libraries(CanDesk PRIVATE radardesk_ui radardesk_can_rx)
if(WIN32)
    target_sources(CanDesk PRIVATE assets/CanDesk.rc)
    target_include_directories(CanDesk PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/assets")
elseif(UNIX AND NOT APPLE)
    install(FILES assets/CanDesk.desktop DESTINATION share/applications)
    install(FILES assets/CanDesk.png DESTINATION share/icons/hicolor/512x512/apps)
endif()
if(CANDESK_ENABLE_ZLG_RX)
    # Also materialize the runtime beside an ordinary native developer build, not
    # only inside the portable package. All targets sharing bin/<config> see it.
    set(_zlg_notice "${CMAKE_CURRENT_SOURCE_DIR}/third_party/zlg/200u-x64/zlgcan License.txt")
    file(SHA256 "${_zlg_notice}" _zlg_notice_actual)
    if(NOT _zlg_notice_actual STREQUAL "97015eff9462b088e19acf0d411f389dfe246e42e236d42e97ef4fae1acc2873")
        message(FATAL_ERROR "The original ZLG copyright notice and license is missing or altered")
    endif()
    add_custom_command(TARGET CanDesk POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:CanDesk>/licenses/zlg"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${_zlg_notice}"
                "$<TARGET_FILE_DIR:CanDesk>/licenses/zlg/zlgcan License.txt" VERBATIM)
    foreach(_entry IN LISTS RD_ZLG_RUNTIME)
        string(REPLACE "|" ";" _parts "${_entry}")
        list(GET _parts 0 _file)
        get_filename_component(_subdir "${_file}" DIRECTORY)
        add_custom_command(TARGET CanDesk POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:CanDesk>/${_subdir}"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${CANDESK_ZLG_SDK_ROOT}/${_file}"
                    "$<TARGET_FILE_DIR:CanDesk>/${_file}" VERBATIM)
    endforeach()
endif()
if(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 8)
    target_link_libraries(CanDesk PRIVATE Qt6::Network ole32 shell32 uuid)
endif()
target_compile_definitions(CanDesk PRIVATE RADARDESK_VERSION="${CANDESK_PRODUCT_VERSION}")

if(CANDESK_ENABLE_SERIALPORT AND TARGET Qt6::SerialPort)
    message(STATUS "CanDesk: optional explicit RX/TX Qt SerialPort enabled")
    add_library(radardesk_serial STATIC drivers/serial_receiver.cpp drivers/serial_receiver.h
                                       drivers/serial_panel.cpp drivers/serial_panel.h)
    target_link_libraries(radardesk_serial PUBLIC radardesk_core Qt6::SerialPort Qt6::Widgets)
    target_link_libraries(CanDesk PRIVATE radardesk_serial)
    target_compile_definitions(CanDesk PRIVATE RADARDESK_HAVE_SERIALPORT=1)
else()
    message(STATUS "CanDesk: Qt SerialPort not available/disabled; Mock UART remains usable")
endif()

include(CTest)
if(BUILD_TESTING)
    # Windows GUI-subsystem executables normally log to the debugger instead
    # of CTest's stderr pipe. Force real native assertion output in all CI.
    set(_rd_gui_test_env "QT_QPA_PLATFORM=offscreen;QT_FORCE_STDERR_LOGGING=1")
    if(WIN32)
        list(APPEND _rd_gui_test_env "RADARDESK_TEST_WINDOWS_CJK=1")
    endif()
    # The Qt offscreen plugin on Windows uses FreeType's directory font
    # database, not the native Windows font database. Official Qt kits no
    # longer bundle fonts. Supply existing system fonts to headless tests,
    # never copy/install fonts or alter the application runtime environment.
    # Respect an explicit QT_QPA_FONTDIR present at CMake configure time.
    if(WIN32 AND CMAKE_HOST_WIN32 AND "$ENV{QT_QPA_FONTDIR}" STREQUAL ""
       AND NOT "$ENV{WINDIR}" STREQUAL "")
        file(TO_CMAKE_PATH "$ENV{WINDIR}/Fonts" _rd_windows_test_fonts)
        if(IS_DIRECTORY "${_rd_windows_test_fonts}")
            list(APPEND _rd_gui_test_env "QT_QPA_FONTDIR=${_rd_windows_test_fonts}")
        endif()
    endif()

    # Probe glyphs actually shaped by Qt (family names alone do not establish coverage).
    add_executable(font_coverage_tests tests/font_coverage_test.cpp)
    target_link_libraries(font_coverage_tests PRIVATE radardesk_ui)
    target_compile_definitions(font_coverage_tests PRIVATE RD_FONT_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    add_test(NAME fault_window_responsive_gui COMMAND CanDesk --fault-window-async-audit --screenshot-dir "${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/fault-window-responsive")
    set_tests_properties(fault_window_responsive_gui PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 180)
    add_test(NAME recovery_transaction_gui COMMAND CanDesk --recovery-transaction-audit)
    set_tests_properties(recovery_transaction_gui PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 120)
    add_test(NAME replay_csv_transaction_gui COMMAND CanDesk --replay-csv-audit)
    set_tests_properties(replay_csv_transaction_gui PROPERTIES ENVIRONMENT "${_rd_gui_test_env};RADARDESK_TEST_LIVE_CSV_WATCH=1" TIMEOUT 120)
    add_test(NAME cross_format_export_gui COMMAND CanDesk --cross-format-audit --theme light --window-size 1366x768
             --screenshot-dir "${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/cross-format-light")
    add_test(NAME cross_format_export_hidpi COMMAND CanDesk --cross-format-audit --theme dark --font-size 11 --window-size 900x520
             --screenshot-dir "${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/cross-format-dark-150")
    set_tests_properties(cross_format_export_gui PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 90)
    set_tests_properties(cross_format_export_hidpi PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.5" TIMEOUT 90)
    add_test(NAME font_coverage_offscreen COMMAND font_coverage_tests)
    set_tests_properties(font_coverage_offscreen PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 30)
    if(WIN32)
        add_test(NAME font_coverage_native_windows COMMAND font_coverage_tests)
        set_tests_properties(font_coverage_native_windows PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=windows;QT_FORCE_STDERR_LOGGING=1" TIMEOUT 30)
    endif()

    # Actual RX/TX workbench at each 9/10/11pt setting, light and dark.
    # On Windows capture both the deterministic offscreen and native platform
    # plugin; QT_SCALE_FACTOR is synthetic scaling, not a physical monitor test.
    foreach(rd_font_case IN ITEMS "900x520,1.5" "1366x768,1.25" "1920x1080,1")
        string(REPLACE "," ";" rd_params "${rd_font_case}")
        list(GET rd_params 0 rd_size)
        list(GET rd_params 1 rd_scale)
        set(rd_name "workbench_font_${rd_size}")
        add_test(NAME ${rd_name} COMMAND CanDesk --workbench-font-audit --window-size "${rd_size}"
                 --screenshot-dir "${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/font-${rd_size}")
        set_tests_properties(${rd_name} PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=${rd_scale}" TIMEOUT 90)
        if(WIN32)
            add_test(NAME ${rd_name}_native COMMAND CanDesk --workbench-font-audit --window-size "${rd_size}"
                     --screenshot-dir "${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/font-native-${rd_size}")
            set_tests_properties(${rd_name}_native PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=windows;QT_FORCE_STDERR_LOGGING=1;QT_SCALE_FACTOR=${rd_scale}" TIMEOUT 90)
        endif()
    endforeach()

    # The public-release parser is network-free and runs on all platforms.
    add_executable(update_release_tests tests/update_release_test.cpp)
    target_include_directories(update_release_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(update_release_tests PRIVATE Qt6::Core)
    add_test(NAME update_release_tests COMMAND update_release_tests)
    set_tests_properties(update_release_tests PROPERTIES TIMEOUT 20)
    # Compile the actual network/UI implementation on Linux too. Its test
    # never contacts GitHub or launches a file; desktop entry stays Windows-only.
    find_package(Qt6 6.4 REQUIRED COMPONENTS Network)
    add_executable(update_dialog_tests tests/update_dialog_test.cpp)
    target_include_directories(update_dialog_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(update_dialog_tests PRIVATE Qt6::Core Qt6::Widgets Qt6::Network)
    if(WIN32)
        target_link_libraries(update_dialog_tests PRIVATE ole32 shell32 uuid)
    endif()
    add_test(NAME update_dialog_tests COMMAND update_dialog_tests)
    set_tests_properties(update_dialog_tests PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 30)

    add_executable(update_fetch_tests tests/update_fetch_test.cpp)
    target_include_directories(update_fetch_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(update_fetch_tests PRIVATE Qt6::Core Qt6::Network)
    add_test(NAME update_fetch_tests COMMAND update_fetch_tests)
    set_tests_properties(update_fetch_tests PROPERTIES TIMEOUT 30)

    add_executable(tx_inspector_state_tests tests/tx_inspector_state_test.cpp)
    target_include_directories(tx_inspector_state_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(tx_inspector_state_tests PRIVATE Qt6::Core)
    add_test(NAME tx_inspector_state_tests COMMAND tx_inspector_state_tests)
    set_tests_properties(tx_inspector_state_tests PROPERTIES TIMEOUT 20)
    add_test(NAME tx_inspector_gui COMMAND CanDesk --tx-inspector-audit --window-size 1366x768 --theme light)
    set_tests_properties(tx_inspector_gui PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 60)
    add_test(NAME dbc_start_provenance_gui COMMAND CanDesk --dbc-provenance-audit --window-size 1366x768 --theme light)
    add_test(NAME dbc_start_provenance_gui_hidpi COMMAND CanDesk --dbc-provenance-audit --window-size 1366x768 --theme dark --font-size 11)
    set_tests_properties(dbc_start_provenance_gui PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 60)
    set_tests_properties(dbc_start_provenance_gui_hidpi PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.25" TIMEOUT 60)

    foreach(test IN ITEMS core pipeline dbc dbc_numeric demo_story asc_import bookmark_provenance replay_seek replay_archive replay_sources external_can capture_contract workspace_registry)
        add_executable(${test}_tests tests/${test}_test.cpp)
        target_link_libraries(${test}_tests PRIVATE radardesk_core)
        add_test(NAME ${test}_tests COMMAND ${test}_tests)
        set_tests_properties(${test}_tests PROPERTIES WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} TIMEOUT 40)
    endforeach()

    set_tests_properties(replay_archive_tests capture_contract_tests PROPERTIES TIMEOUT 180)
    add_executable(live_csv_atomic_tests tests/live_csv_atomic_test.cpp)
    target_link_libraries(live_csv_atomic_tests PRIVATE radardesk_core)
    add_test(NAME live_csv_atomic_tests COMMAND live_csv_atomic_tests)
    set_tests_properties(live_csv_atomic_tests PROPERTIES TIMEOUT 180)
    add_executable(fault_window_visibility_tests tests/fault_window_visibility_test.cpp)
    target_link_libraries(fault_window_visibility_tests PRIVATE radardesk_core)
    add_test(NAME fault_window_visibility_tests COMMAND fault_window_visibility_tests)
    set_tests_properties(fault_window_visibility_tests PROPERTIES TIMEOUT 180)
    add_executable(fault_window_atomic_tests tests/fault_window_atomic_test.cpp)
    target_link_libraries(fault_window_atomic_tests PRIVATE radardesk_core)
    add_test(NAME fault_window_atomic_tests COMMAND fault_window_atomic_tests
             --evidence-dir "${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/fault-window-atomic")
    set_tests_properties(fault_window_atomic_tests PROPERTIES TIMEOUT 120)
    add_executable(fault_window_provenance_tests tests/fault_window_provenance_test.cpp)
    target_link_libraries(fault_window_provenance_tests PRIVATE radardesk_core)
    add_test(NAME fault_window_provenance_tests COMMAND fault_window_provenance_tests)
    add_executable(recovery_transaction_tests tests/recovery_transaction_test.cpp)
    target_link_libraries(recovery_transaction_tests PRIVATE radardesk_core)
    add_test(NAME recovery_transaction_tests COMMAND recovery_transaction_tests)
    set_tests_properties(recovery_transaction_tests PROPERTIES TIMEOUT 120)
    add_executable(replay_csv_transaction_tests tests/replay_csv_transaction_test.cpp)
    target_link_libraries(replay_csv_transaction_tests PRIVATE radardesk_core)
    add_test(NAME replay_csv_transaction_tests COMMAND replay_csv_transaction_tests)
    set_tests_properties(replay_csv_transaction_tests PROPERTIES TIMEOUT 120)

    add_executable(replay_exact_seek_tests tests/replay_exact_seek_test.cpp tests/dense_replay_fixture.h)
    target_link_libraries(replay_exact_seek_tests PRIVATE radardesk_core)
    add_test(NAME replay_exact_seek_tests COMMAND replay_exact_seek_tests)
    set_tests_properties(replay_exact_seek_tests PROPERTIES TIMEOUT 90)
    add_executable(replay_archive_find_tests tests/replay_archive_find_test.cpp tests/archive_find_fixture.h)
    target_link_libraries(replay_archive_find_tests PRIVATE radardesk_core)
    add_test(NAME replay_archive_find_tests COMMAND replay_archive_find_tests)
    set_tests_properties(replay_archive_find_tests PROPERTIES TIMEOUT 120)

    foreach(test IN ITEMS ui_panel tx_panel tx_dbc_roundtrip tx_source_drafts tx_receipt tx_draft_exchange signal_scope dbc_browser session_catalog fault_trigger channel_stats trace_pro trace_window_load theme demo_story_panel trace_link workspace_binding workspace_overlap terminal_density device_workspace_widgets free_workspace_canvas workspace_desktop_strip terminal_highlight terminal_highlight_delegate terminal_highlight_dialog compact_dock_title replay_transport_strip)
        add_executable(${test}_tests tests/${test}_test.cpp)
        target_link_libraries(${test}_tests PRIVATE radardesk_ui)
        add_test(NAME ${test}_tests COMMAND ${test}_tests)
        set_tests_properties(${test}_tests PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} TIMEOUT 30)
    endforeach()
    set_tests_properties(trace_window_load_tests PROPERTIES TIMEOUT 90)
    add_executable(terminal_overflow_provenance_tests tests/terminal_overflow_provenance_test.cpp)
    target_link_libraries(terminal_overflow_provenance_tests PRIVATE radardesk_ui)
    add_test(NAME terminal_overflow_provenance_tests COMMAND terminal_overflow_provenance_tests)
    set_tests_properties(terminal_overflow_provenance_tests PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 45)
    add_test(NAME tx_draft_project_gui COMMAND CanDesk --tx-draft-exchange-audit --window-size 900x520
             --theme dark --font-size 11 --screenshot-dir "${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/tx-draft")
    set_tests_properties(tx_draft_project_gui PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.5" TIMEOUT 60)

    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/tx")
    set_property(TEST tx_panel_tests APPEND PROPERTY ENVIRONMENT
        "RD_MANAGED_TX_SCREENSHOT=${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/tx/managed-editor.png")

    add_executable(terminal_wrap_cache_tests tests/terminal_wrap_cache_test.cpp)
    target_link_libraries(terminal_wrap_cache_tests PRIVATE radardesk_ui)
    add_test(NAME terminal_wrap_cache_tests COMMAND terminal_wrap_cache_tests)
    add_test(NAME terminal_wrap_cache_hidpi_tests COMMAND terminal_wrap_cache_tests)
    set_tests_properties(terminal_wrap_cache_tests PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 120)
    set_tests_properties(terminal_wrap_cache_hidpi_tests PROPERTIES
        ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.25;RADARDESK_EXPECT_HIDPI=1" TIMEOUT 120)

    add_executable(trace_payload_font_tests tests/trace_payload_font_test.cpp)
    target_link_libraries(trace_payload_font_tests PRIVATE radardesk_ui)
    add_test(NAME trace_payload_font_gui COMMAND trace_payload_font_tests --capture "${CMAKE_BINARY_DIR}/navigation-captures/trace-payload-font-light")
    add_test(NAME trace_payload_font_hidpi COMMAND trace_payload_font_tests --dark --capture "${CMAKE_BINARY_DIR}/navigation-captures/trace-payload-font-dark")
    set_tests_properties(trace_payload_font_gui PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 60)
    set_tests_properties(trace_payload_font_hidpi PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.5" TIMEOUT 60)
    if(WIN32)
        add_test(NAME trace_payload_font_native_windows COMMAND trace_payload_font_tests --dark
                 --capture "${CMAKE_BINARY_DIR}/navigation-captures/trace-payload-font-native-windows")
        set_tests_properties(trace_payload_font_native_windows PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=windows;QT_FORCE_STDERR_LOGGING=1" TIMEOUT 60)
    endif()

    add_executable(trace_source_identity_tests tests/trace_source_identity_test.cpp)
    target_link_libraries(trace_source_identity_tests PRIVATE radardesk_ui)
    add_test(NAME trace_source_identity_gui COMMAND trace_source_identity_tests --capture "${CMAKE_BINARY_DIR}/navigation-captures/trace-source-light")
    add_test(NAME trace_source_identity_hidpi COMMAND trace_source_identity_tests --dark --capture "${CMAKE_BINARY_DIR}/navigation-captures/trace-source-dark")
    set_tests_properties(trace_source_identity_gui PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 45)
    set_tests_properties(trace_source_identity_hidpi PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.5" TIMEOUT 45)

    add_executable(trace_inline_signal_tests tests/trace_inline_signal_test.cpp)
    target_link_libraries(trace_inline_signal_tests PRIVATE radardesk_ui)
    add_test(NAME trace_inline_signal_tests COMMAND trace_inline_signal_tests "${CMAKE_BINARY_DIR}/navigation-captures/trace-inline-light")
    add_test(NAME trace_inline_signal_hidpi_tests COMMAND trace_inline_signal_tests "${CMAKE_BINARY_DIR}/navigation-captures/trace-inline-dark")
    set_tests_properties(trace_inline_signal_tests PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 60)
    set_tests_properties(trace_inline_signal_hidpi_tests PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.5;RADARDESK_EXPECT_HIDPI=1;RADARDESK_INLINE_DARK=1" TIMEOUT 60)

    add_test(NAME signal_scope_hidpi_tests COMMAND signal_scope_tests)
    set_tests_properties(signal_scope_hidpi_tests PROPERTIES
        ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.25;RADARDESK_EXPECT_HIDPI=1"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} TIMEOUT 30)
    add_test(NAME replay_transport_strip_hidpi_tests COMMAND replay_transport_strip_tests)
    set_tests_properties(replay_transport_strip_hidpi_tests PROPERTIES
        ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.25;RADARDESK_EXPECT_HIDPI=1"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} TIMEOUT 30)

    add_executable(trace_compact_view_tests tests/trace_compact_view_test.cpp)
    target_link_libraries(trace_compact_view_tests PRIVATE radardesk_ui)
    add_test(NAME trace_compact_view_tests COMMAND trace_compact_view_tests)
    add_test(NAME trace_compact_view_hidpi_tests COMMAND trace_compact_view_tests)
    set_tests_properties(trace_compact_view_tests PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 40)
    set_tests_properties(trace_compact_view_hidpi_tests PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.25;RADARDESK_EXPECT_HIDPI=1" TIMEOUT 40)

    add_executable(session_fault_loss_tests tests/session_fault_loss_test.cpp)
    target_link_libraries(session_fault_loss_tests PRIVATE radardesk_ui)
    add_test(NAME session_fault_loss_tests COMMAND session_fault_loss_tests
             "${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/session-loss-light")
    add_test(NAME session_fault_loss_compact COMMAND session_fault_loss_tests
             "${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/session-loss-compact" --compact)
    set_tests_properties(session_fault_loss_tests PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 40)
    set_tests_properties(session_fault_loss_compact PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.5" TIMEOUT 40)
    add_test(NAME session_catalog_hidpi_tests COMMAND session_catalog_tests)
    set_tests_properties(session_catalog_hidpi_tests PROPERTIES
        ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.25;RADARDESK_EXPECT_HIDPI=1"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} TIMEOUT 30)

    add_executable(stats_coverage_tests tests/stats_coverage_test.cpp)
    target_link_libraries(stats_coverage_tests PRIVATE radardesk_ui)
    add_test(NAME stats_coverage_tests COMMAND stats_coverage_tests)
    add_test(NAME stats_coverage_hidpi_tests COMMAND stats_coverage_tests)
    set_tests_properties(stats_coverage_tests PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 60)
    set_tests_properties(stats_coverage_hidpi_tests PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.25;RADARDESK_EXPECT_HIDPI=1" TIMEOUT 60)

    # Re-run the exact acceptance panel workflow at a fractional device scale.
    # Keep the default test at the host's normal DPI too.
    add_test(NAME demo_story_panel_hidpi_tests COMMAND demo_story_panel_tests)
    set_tests_properties(demo_story_panel_hidpi_tests PROPERTIES
        ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.25;RADARDESK_EXPECT_HIDPI=1"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} TIMEOUT 30)

    foreach(test IN ITEMS zlg_adapter can_rx_controller can_device_panel)
        add_executable(${test}_tests tests/${test}_test.cpp)
        target_link_libraries(${test}_tests PRIVATE radardesk_can_rx)
        add_test(NAME ${test}_tests COMMAND ${test}_tests)
        set_tests_properties(${test}_tests PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} TIMEOUT 40)
    endforeach()
    # Capture the real narrow panel at fractional DPI with a fake backend only.
    add_test(NAME can_device_panel_copy_hidpi COMMAND can_device_panel_tests
        ${CMAKE_BINARY_DIR}/navigation-captures/can-device-150)
    set_tests_properties(can_device_panel_copy_hidpi PROPERTIES
        ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.5;RADARDESK_EXPECT_HIDPI=1"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} TIMEOUT 60)
    # The file-only test reads original PE bytes on Linux too; it never executes a vendor binary.
    set_property(TEST zlg_adapter_tests APPEND PROPERTY ENVIRONMENT
        "RD_TEST_ZLG_SDK=${CMAKE_CURRENT_SOURCE_DIR}/third_party/zlg/200u-x64/zlgcan.dll")
    if(TARGET radardesk_serial AND UNIX AND NOT APPLE)
        add_executable(serial_tests tests/serial_test.cpp)
        target_link_libraries(serial_tests PRIVATE radardesk_serial util)
        add_test(NAME serial_tests COMMAND serial_tests)
        set_tests_properties(serial_tests PROPERTIES TIMEOUT 15)
    endif()

    add_test(NAME free_workspace_gui COMMAND CanDesk --free-workspace-regression --window-size 1366x768)
    set_tests_properties(free_workspace_gui PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 180)
    add_test(NAME free_workspace_hidpi COMMAND CanDesk --free-workspace-regression --window-size 1366x768 --font-size 11)
    set_tests_properties(free_workspace_hidpi PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.25" TIMEOUT 180)
    add_test(NAME desktop_strip_hidpi COMMAND workspace_desktop_strip_tests)
    set_tests_properties(desktop_strip_hidpi PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.25" TIMEOUT 60)
    add_test(NAME replay_transport_gui COMMAND CanDesk --replay-transport-audit --window-size 1366x768 --theme light)
    set_tests_properties(replay_transport_gui PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 60)
    add_test(NAME replay_transport_minimum_hidpi COMMAND CanDesk --replay-transport-audit --window-size 900x520 --theme dark --font-size 11)
    set_tests_properties(replay_transport_minimum_hidpi PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.25;RADARDESK_EXPECT_COMPACT_REPLAY=1" TIMEOUT 60)
    add_test(NAME session_result_gui COMMAND CanDesk --session-result-audit --window-size 1366x768 --theme light)
    set_tests_properties(session_result_gui PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 60)
    add_test(NAME ui_audit_gui COMMAND CanDesk --ui-audit --window-size 1366x768 --theme light)
    set_tests_properties(ui_audit_gui PROPERTIES ENVIRONMENT "${_rd_gui_test_env};RADARDESK_UI_AUDIT_LOG=${CMAKE_CURRENT_BINARY_DIR}/ui-audit-ui_audit_gui.log" TIMEOUT 180)
    add_test(NAME ui_audit_narrow COMMAND CanDesk --ui-audit --window-size 960x640 --theme light)
    set_tests_properties(ui_audit_narrow PROPERTIES ENVIRONMENT "${_rd_gui_test_env};RADARDESK_UI_AUDIT_LOG=${CMAKE_CURRENT_BINARY_DIR}/ui-audit-ui_audit_narrow.log" TIMEOUT 180)
    add_test(NAME ui_audit_minimum_hidpi COMMAND CanDesk --ui-audit --window-size 900x520 --theme dark --font-size 11)
    set_tests_properties(ui_audit_minimum_hidpi PROPERTIES ENVIRONMENT "${_rd_gui_test_env};RADARDESK_UI_AUDIT_LOG=${CMAKE_CURRENT_BINARY_DIR}/ui-audit-ui_audit_minimum_hidpi.log;QT_SCALE_FACTOR=1.25" TIMEOUT 180)
    add_test(NAME ui_audit_small_hidpi COMMAND CanDesk --ui-audit --window-size 1090x610 --theme dark --font-size 11)
    set_tests_properties(ui_audit_small_hidpi PROPERTIES ENVIRONMENT "${_rd_gui_test_env};RADARDESK_UI_AUDIT_LOG=${CMAKE_CURRENT_BINARY_DIR}/ui-audit-ui_audit_small_hidpi.log;QT_SCALE_FACTOR=1.25" TIMEOUT 180)
    # Exercise real widget geometry and Explorer focus/selection pixels at 200%
    # in both toolbar presentations. Match the simulated screen to the requested
    # logical viewport on Qt versions that support offscreen screen descriptions.
    foreach(rd_edge_case IN ITEMS "minimum,900,520,dark" "expanded,1920,1080,light")
        string(REPLACE "," ";" rd_edge_parts "${rd_edge_case}")
        list(GET rd_edge_parts 0 rd_edge_name)
        list(GET rd_edge_parts 1 rd_edge_width)
        list(GET rd_edge_parts 2 rd_edge_height)
        list(GET rd_edge_parts 3 rd_edge_theme)
        set(rd_edge_test "ui_audit_${rd_edge_name}_200")
        set(rd_edge_platform_args)
        if(Qt6_VERSION VERSION_GREATER_EQUAL "6.8")
            math(EXPR rd_edge_px_width "${rd_edge_width} * 2")
            math(EXPR rd_edge_px_height "${rd_edge_height} * 2")
            set(rd_edge_screen "${rd_edge_test}-screen.json")
            file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/${rd_edge_screen}"
                "{\"screens\":[{\"name\":\"Synthetic 200 percent\",\"x\":0,\"y\":0,\"width\":${rd_edge_px_width},\"height\":${rd_edge_px_height},\"logicalDpi\":96,\"logicalBaseDpi\":96}],\"windowFrameMargins\":true}")
            set(rd_edge_platform_args -platform "offscreen:configfile=${rd_edge_screen}")
        endif()
        add_test(NAME "${rd_edge_test}" COMMAND CanDesk ${rd_edge_platform_args}
                 --ui-audit --window-size "${rd_edge_width}x${rd_edge_height}" --theme "${rd_edge_theme}" --font-size 11
                 --screenshot-dir "${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/${rd_edge_test}")
        set_tests_properties("${rd_edge_test}" PROPERTIES
            WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
            ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=2;RADARDESK_UI_AUDIT_LOG=${CMAKE_CURRENT_BINARY_DIR}/${rd_edge_test}.log"
            TIMEOUT 180)
    endforeach()
    add_test(NAME terminal_highlight_delegate_hidpi COMMAND terminal_highlight_delegate_tests)
    set_tests_properties(terminal_highlight_delegate_hidpi PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.25" TIMEOUT 60)
    add_test(NAME terminal_highlight_dialog_hidpi COMMAND terminal_highlight_dialog_tests)
    set_tests_properties(terminal_highlight_dialog_hidpi PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.25;RADARDESK_EXPECT_HIDPI=1" TIMEOUT 60)
    add_test(NAME data_first_workspace_gui COMMAND CanDesk --data-first-workspace-audit --window-size 1366x768 --theme light)
    set_tests_properties(data_first_workspace_gui PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 120)
    add_test(NAME data_first_workspace_minimum_hidpi COMMAND CanDesk --data-first-workspace-audit --window-size 900x520 --theme dark --font-size 11)
    set_tests_properties(data_first_workspace_minimum_hidpi PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.25;RADARDESK_EXPECT_MINIMUM_DATA_FIRST=1" TIMEOUT 120)
    add_test(NAME terminal_density_gui COMMAND CanDesk --terminal-density-audit --window-size 1366x768 --theme light)
    set_tests_properties(terminal_density_gui PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 120)
    add_test(NAME terminal_density_hidpi COMMAND CanDesk --terminal-density-audit --window-size 900x520 --theme dark --font-size 11)
    set_tests_properties(terminal_density_hidpi PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.25" TIMEOUT 120)
    add_test(NAME terminal_highlight_gui COMMAND CanDesk --terminal-highlight-audit --window-size 1366x768 --theme light)
    set_tests_properties(terminal_highlight_gui PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 180)
    add_test(NAME terminal_highlight_hidpi COMMAND CanDesk --terminal-highlight-audit --window-size 1090x610 --theme dark --font-size 11)
    set_tests_properties(terminal_highlight_hidpi PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.25" TIMEOUT 180)
    add_test(NAME compact_dock_title_hidpi COMMAND compact_dock_title_tests)
    set_tests_properties(compact_dock_title_hidpi PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.25" TIMEOUT 90)
    add_test(NAME compact_canvas_hidpi COMMAND free_workspace_canvas_tests)
    set_tests_properties(compact_canvas_hidpi PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.25" TIMEOUT 90)
    set_tests_properties(compact_dock_title_tests free_workspace_canvas_tests PROPERTIES TIMEOUT 90)
    add_test(NAME compact_workspace_gui COMMAND CanDesk --compact-workspace-audit --window-size 1366x768 --theme light)
    set_tests_properties(compact_workspace_gui PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 180)
    add_test(NAME compact_workspace_hidpi COMMAND CanDesk --compact-workspace-audit --window-size 1090x610 --theme dark --font-size 11)
    set_tests_properties(compact_workspace_hidpi PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.25" TIMEOUT 180)
    add_test(NAME archive_find_gui COMMAND CanDesk --archive-find-audit --window-size 1366x768 --theme light)
    set_tests_properties(archive_find_gui PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 120)
    add_test(NAME archive_find_hidpi COMMAND CanDesk --archive-find-audit --window-size 900x520 --theme dark --font-size 11)
    set_tests_properties(archive_find_hidpi PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.25" TIMEOUT 120)
    add_test(NAME replay_invalid_notice_gui COMMAND CanDesk --replay-invalid-notice-audit --window-size 1366x768 --theme light)
    set_tests_properties(replay_invalid_notice_gui PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 75)
    add_test(NAME replay_invalid_notice_hidpi COMMAND CanDesk --replay-invalid-notice-audit --window-size 900x520 --theme dark --font-size 11)
    set_tests_properties(replay_invalid_notice_hidpi PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.5" TIMEOUT 75)
    add_test(NAME endpoint_navigation_gui COMMAND CanDesk --endpoint-navigation-audit --theme light --window-size 1366x768
             --screenshot-dir "${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/endpoint-light")
    add_test(NAME endpoint_navigation_hidpi COMMAND CanDesk --endpoint-navigation-audit --theme dark --window-size 900x520 --font-size 11
             --screenshot-dir "${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/endpoint-dark-150")
    set_tests_properties(endpoint_navigation_gui PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 75)
    set_tests_properties(endpoint_navigation_hidpi PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.5" TIMEOUT 75)
    add_test(NAME bookmark_identity_gui COMMAND CanDesk --bookmark-identity-audit --theme light --window-size 1366x768
             --screenshot-dir "${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/bookmark-source-light")
    add_test(NAME bookmark_identity_hidpi COMMAND CanDesk --bookmark-identity-audit --theme dark --font-size 11 --window-size 900x520
             --screenshot-dir "${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/bookmark-source-dark-150")
    set_tests_properties(bookmark_identity_gui PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.25" TIMEOUT 75)
    set_tests_properties(bookmark_identity_hidpi PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.5" TIMEOUT 75)
    add_test(NAME fault_trace_mode_cross_gui COMMAND CanDesk --cross-format-audit --theme light --window-size 1366x768
             --screenshot-dir "${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/fault-trace-mode")
    set_tests_properties(fault_trace_mode_cross_gui PROPERTIES ENVIRONMENT "${_rd_gui_test_env};RADARDESK_AUDIT_TRACE_MODE_FAULT_WINDOW=1" TIMEOUT 90)
    add_test(NAME fault_dense_cursor_cross_gui COMMAND CanDesk --bookmark-dense-boundary-probe --theme light --window-size 1366x768)
    set_tests_properties(fault_dense_cursor_cross_gui PROPERTIES ENVIRONMENT "${_rd_gui_test_env};RADARDESK_AUDIT_DENSE_FAULT_WINDOW=1" TIMEOUT 120)
    add_test(NAME bookmark_dense_boundary_gui COMMAND CanDesk --bookmark-dense-boundary-probe --theme light --window-size 1366x768
             --screenshot-dir "${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/dense-bookmark-light")
    add_test(NAME bookmark_dense_boundary_hidpi COMMAND CanDesk --bookmark-dense-boundary-probe --theme dark --font-size 11 --window-size 900x520
             --screenshot-dir "${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/dense-bookmark-dark")
    set_tests_properties(bookmark_dense_boundary_gui PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.25" TIMEOUT 75)
    set_tests_properties(bookmark_dense_boundary_hidpi PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.5" TIMEOUT 75)
    add_test(NAME rx_flag_provenance_ui COMMAND CanDesk --rx-flag-provenance-audit --theme light --window-size 1366x768
             --screenshot-dir "${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/rx-flags-provenance-light")
    add_test(NAME rx_flag_provenance_ui_hidpi COMMAND CanDesk --rx-flag-provenance-audit --theme dark --font-size 11 --window-size 900x520
             --screenshot-dir "${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/rx-flags-provenance-dark-150")
    set_tests_properties(rx_flag_provenance_ui PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.25" TIMEOUT 90)
    set_tests_properties(rx_flag_provenance_ui_hidpi PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.5" TIMEOUT 90)
    add_test(NAME replay_health_ui COMMAND CanDesk --replay-health-ui-audit --theme light --window-size 1366x768
             --screenshot-dir "${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/replay-health-light")
    add_test(NAME replay_health_ui_hidpi COMMAND CanDesk --replay-health-ui-audit --theme dark --font-size 11 --window-size 900x520
             --screenshot-dir "${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/replay-health-dark-150")
    set_tests_properties(replay_health_ui PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.25" TIMEOUT 75)
    set_tests_properties(replay_health_ui_hidpi PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.5" TIMEOUT 75)
    add_test(NAME replay_provenance_ui COMMAND CanDesk --replay-provenance-ui-audit --theme light --window-size 1366x768
             --screenshot-dir "${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/replay-provenance-light")
    add_test(NAME replay_provenance_ui_hidpi COMMAND CanDesk --replay-provenance-ui-audit --theme dark --font-size 11 --window-size 900x520
             --screenshot-dir "${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/replay-provenance-dark-150")
    set_tests_properties(replay_provenance_ui PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.25" TIMEOUT 75)
    set_tests_properties(replay_provenance_ui_hidpi PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.5" TIMEOUT 75)
    add_test(NAME asc_import_gui COMMAND CanDesk --asc-import-audit --theme light --window-size 1366x768
             --screenshot-dir "${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/asc-import-light")
    add_test(NAME asc_import_hidpi COMMAND CanDesk --asc-import-audit --theme dark --font-size 11 --window-size 900x520
             --screenshot-dir "${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/asc-import-dark-150")
    set_tests_properties(asc_import_gui PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 60)
    set_tests_properties(asc_import_hidpi PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.5" TIMEOUT 60)
    add_test(NAME rx_signal_link_gui COMMAND CanDesk --rx-signal-link-audit --theme light --window-size 1366x768
             --screenshot-dir "${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/rx-signals-light")
    set_tests_properties(rx_signal_link_gui PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 50)
    add_test(NAME rx_signal_link_hidpi COMMAND CanDesk --rx-signal-link-audit --theme dark --font-size 11 --window-size 900x520
             --screenshot-dir "${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/rx-signals-dark-150")
    set_tests_properties(rx_signal_link_hidpi PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.5" TIMEOUT 50)
    add_test(NAME dbc_channel_entry_gui COMMAND CanDesk --dbc-channel-ui-audit --window-size 1366x768 --theme light)
    set_tests_properties(dbc_channel_entry_gui PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 90)
    add_test(NAME dbc_channel_entry_hidpi COMMAND CanDesk --dbc-channel-ui-audit --window-size 900x520 --theme dark --font-size 11)
    set_tests_properties(dbc_channel_entry_hidpi PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.25" TIMEOUT 90)
    add_test(NAME project_dbc_recovery_gui COMMAND CanDesk --project-dbc-recovery-audit --window-size 1366x768 --theme light)
    set_tests_properties(project_dbc_recovery_gui PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 90)
    add_test(NAME project_dbc_recovery_hidpi COMMAND CanDesk --project-dbc-recovery-audit --window-size 900x520 --theme dark --font-size 11)
    set_tests_properties(project_dbc_recovery_hidpi PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.25" TIMEOUT 90)
    add_test(NAME replay_sources_gui COMMAND CanDesk --replay-sources-audit --window-size 960x640)
    set_tests_properties(replay_sources_gui PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 120)
    add_test(NAME workspace_lifecycle COMMAND CanDesk --workspace-lifecycle --window-size 1366x768)
    set_tests_properties(workspace_lifecycle PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 180)
    add_test(NAME workspace_widgets_hidpi COMMAND device_workspace_widgets_tests)
    set_tests_properties(workspace_widgets_hidpi PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.25;RADARDESK_EXPECT_HIDPI=1" TIMEOUT 60)
    add_test(NAME workspace_gui_smoke COMMAND CanDesk --workspace-smoke --window-size 1366x768)
    set_tests_properties(workspace_gui_smoke PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 60)
    add_test(NAME workspace_gui_hidpi COMMAND CanDesk --workspace-smoke --window-size 1366x768 --font-size 11)
    set_tests_properties(workspace_gui_hidpi PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1.25" TIMEOUT 60)
    add_test(NAME gui_smoke COMMAND CanDesk --smoke)
    add_test(NAME acceptance_gui_smoke COMMAND CanDesk --acceptance-smoke --window-size 1366x768)
    add_test(NAME settings_gui_smoke COMMAND CanDesk --settings-smoke --window-size 1366x768)
    # Logical viewport/DPI matrix exercises actual Qt widgets without falsely
    # treating the offscreen backend as an operating-system monitor test.
    foreach(rd_viewport IN ITEMS 900x520 1366x768 1920x1080)
        foreach(rd_scale IN ITEMS 100 125 150)
            if(rd_scale EQUAL 100)
                set(rd_factor "1")
            elseif(rd_scale EQUAL 125)
                set(rd_factor "1.25")
            else()
                set(rd_factor "1.5")
            endif()
            set(rd_navigation "workspace_navigation_${rd_viewport}_${rd_scale}")
            add_test(NAME "${rd_navigation}" COMMAND CanDesk --workspace-navigation-audit --window-size "${rd_viewport}"
                     --font-size 11 --theme light --screenshot-dir "${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/${rd_navigation}")
            set_tests_properties("${rd_navigation}" PROPERTIES ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=${rd_factor}" TIMEOUT 35)
        endforeach()
    endforeach()
    # Retain true wide and compact invalid-source controls in native CI captures.
    set_property(TEST replay_csv_transaction_gui APPEND PROPERTY ENVIRONMENT
                 "RADARDESK_TEST_CSV_GATE_SCREEN_DIR=${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/csv-source-gate")
    add_test(NAME replay_csv_source_gate_hidpi COMMAND CanDesk --replay-csv-audit --theme light)
    set_tests_properties(replay_csv_source_gate_hidpi PROPERTIES ENVIRONMENT
        "${_rd_gui_test_env};QT_SCALE_FACTOR=1.5;RADARDESK_TEST_CSV_GATE_ONLY=1;RADARDESK_TEST_CSV_GATE_SCREEN_DIR=${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/csv-source-gate-light-150" TIMEOUT 45)
    add_test(NAME workspace_navigation_fresh_dark_replay COMMAND CanDesk --workspace-navigation-audit
             --window-size 1366x768 --font-size 11 --theme dark
             --screenshot-dir "${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/fresh-dark")
    set_tests_properties(workspace_navigation_fresh_dark_replay PROPERTIES
        ENVIRONMENT "${_rd_gui_test_env};QT_SCALE_FACTOR=1;RD_NAVIGATION_FRESH_DARK=1" TIMEOUT 35)
    if(WIN32)
        add_test(NAME workspace_native_frame_windows COMMAND CanDesk --workspace-native-frame-audit --window-size 900x520 --theme light
                 --screenshot-dir "${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/native-windows")
        set_tests_properties(workspace_native_frame_windows PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=windows;QT_FORCE_STDERR_LOGGING=1;QT_SCALE_FACTOR=1" TIMEOUT 90 RUN_SERIAL TRUE)
    elseif(UNIX AND NOT APPLE)
        find_program(RD_XVFB_RUN xvfb-run)
        find_program(RD_OPENBOX openbox)
        find_program(RD_XDOTOOL xdotool)
        if(RD_XVFB_RUN AND RD_OPENBOX AND RD_XDOTOOL)
            add_test(NAME workspace_native_frame_xcb COMMAND "${RD_XVFB_RUN}" -a -s "-screen 0 1600x1000x24"
                     bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/run_native_xcb_test.sh" $<TARGET_FILE:CanDesk>
                     --workspace-native-frame-audit --window-size 900x520 --theme light
                     --screenshot-dir "${CMAKE_CURRENT_BINARY_DIR}/navigation-captures/native-xcb")
            set_tests_properties(workspace_native_frame_xcb PROPERTIES
                ENVIRONMENT "QT_QPA_PLATFORM=xcb;QT_FORCE_STDERR_LOGGING=1;QT_SCALE_FACTOR=1" TIMEOUT 90 RUN_SERIAL TRUE)
            # Repeated native menu/file picker after cancellation must work
            # through real mouse and key events, not the unit path helper.
            # QtTest is linked only into this disposable test executable.
            find_package(Qt6 6.4 REQUIRED COMPONENTS Test)
            add_executable(tx_draft_native_picker_tests tests/tx_draft_native_picker_test.cpp)
            target_link_libraries(tx_draft_native_picker_tests PRIVATE radardesk_ui Qt6::Test)
            add_test(NAME tx_draft_native_picker_xcb COMMAND "${RD_XVFB_RUN}" -a -s "-screen 0 1280x900x24"
                bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/run_native_xcb_test.sh" $<TARGET_FILE:tx_draft_native_picker_tests>)
            set_tests_properties(tx_draft_native_picker_xcb PROPERTIES
                ENVIRONMENT "QT_QPA_PLATFORM=xcb;QT_FORCE_STDERR_LOGGING=1;QT_SCALE_FACTOR=1" TIMEOUT 65 RUN_SERIAL TRUE)
        endif()
    endif()
    add_test(NAME bookmark_window_gui COMMAND CanDesk --bookmark-window-audit --window-size 1366x768)
    set_tests_properties(bookmark_window_gui PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 60)
    add_test(NAME bookmark_gui_smoke COMMAND CanDesk --bookmark-smoke --window-size 1366x768)
    add_test(NAME can_device_gui_smoke COMMAND CanDesk --can-device-smoke --window-size 1366x768)
    set_tests_properties(gui_smoke acceptance_gui_smoke settings_gui_smoke bookmark_gui_smoke can_device_gui_smoke PROPERTIES ENVIRONMENT "${_rd_gui_test_env}" TIMEOUT 60)
endif()
# Opt-in sustained native workload. Never runs by default or on physical CAN.
option(CANDESK_BUILD_STRESS_TEST "Build opt-in synthetic native GUI stress test" OFF)
if(CANDESK_BUILD_STRESS_TEST AND UNIX AND NOT APPLE)
    add_executable(radardesk_burn_in tests/burn_in.cpp app/bookmark_source_review.cpp app/trace_signal_link.cpp app/mainwindow.cpp app/workbench.cpp app/storyworkflow.cpp app/device_workspace.cpp app/mainwindow.h)
    target_link_libraries(radardesk_burn_in PRIVATE radardesk_ui radardesk_can_rx)
    target_compile_definitions(radardesk_burn_in PRIVATE RADARDESK_VERSION="${CANDESK_PRODUCT_VERSION}")
    if(TARGET radardesk_serial)
        target_link_libraries(radardesk_burn_in PRIVATE radardesk_serial)
        target_compile_definitions(radardesk_burn_in PRIVATE RADARDESK_HAVE_SERIALPORT=1)
    endif()
endif()
install(TARGETS CanDesk RUNTIME DESTINATION bin)
install(DIRECTORY examples/ DESTINATION examples)
install(FILES README.md README_zh.md LICENSE THIRD_PARTY_NOTICES.md RELEASE_NOTES.md DESTINATION share/CanDesk)
install(FILES assets/CanDesk.png DESTINATION share/CanDesk/assets)
