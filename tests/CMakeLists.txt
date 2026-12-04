# SettingsRepo defaults url_scheme_auto_register from the platform UrlScheme, so every target compiling it needs that source.
function(throned_test_needs_url_scheme TARGET_NAME)
    if (WIN32)
        target_sources(${TARGET_NAME} PRIVATE ${PROJECT_SOURCE_DIR}/src/sys/windows/UrlScheme.cpp)
    elseif (APPLE)
        target_sources(${TARGET_NAME} PRIVATE ${PROJECT_SOURCE_DIR}/src/sys/macos/UrlScheme.cpp)
    else ()
        target_sources(${TARGET_NAME} PRIVATE ${PROJECT_SOURCE_DIR}/src/sys/linux/UrlScheme.cpp)
    endif ()
endfunction()

add_custom_target(throned-unit-tests)

function(throned_add_qt_test TARGET_NAME)
    set(options OFFSCREEN)
    set(one_value_args TIMEOUT)
    set(multi_value_args SOURCES LIBRARIES)
    cmake_parse_arguments(PARSE_ARGV 1 TEST
            "${options}" "${one_value_args}" "${multi_value_args}")

    qt_add_executable(${TARGET_NAME} ${TEST_SOURCES})
    add_dependencies(throned-unit-tests ${TARGET_NAME})
    set_target_properties(${TARGET_NAME} PROPERTIES
            AUTOMOC ON
            UNITY_BUILD OFF
            # CTest needs a console executable to capture Qt Test output on Windows.
            WIN32_EXECUTABLE FALSE
    )
    target_include_directories(${TARGET_NAME} PRIVATE
            "${PROJECT_SOURCE_DIR}"
            "${PROJECT_BINARY_DIR}"
    )
    target_link_libraries(${TARGET_NAME} PRIVATE Qt6::Test ${TEST_LIBRARIES})

    if (TEST_OFFSCREEN)
        qt_import_plugins(${TARGET_NAME} INCLUDE Qt6::QOffscreenIntegrationPlugin)
        add_test(NAME ${TARGET_NAME} COMMAND ${TARGET_NAME} -platform offscreen)
    else ()
        add_test(NAME ${TARGET_NAME} COMMAND ${TARGET_NAME})
    endif ()
    set_tests_properties(${TARGET_NAME} PROPERTIES ENVIRONMENT "QT_FORCE_STDERR_LOGGING=1")

    if (TEST_TIMEOUT)
        set_tests_properties(${TARGET_NAME} PROPERTIES TIMEOUT ${TEST_TIMEOUT})
    endif ()
endfunction()

throned_add_qt_test(throned_window_notices_tests
        OFFSCREEN
        TIMEOUT 30
        SOURCES
            test_window_notices.cpp
            ${PROJECT_SOURCE_DIR}/src/ui/widget/PendingRestartNotice.cpp
            ${PROJECT_SOURCE_DIR}/src/ui/widget/HijackDeprecationNotice.cpp
            ${PROJECT_SOURCE_DIR}/src/ui/widget/SimpleModeNotice.cpp
            ${PROJECT_SOURCE_DIR}/src/database/SettingsRepo.cpp
            ${PROJECT_SOURCE_DIR}/src/database/SettingsSchema.cpp
            ${PROJECT_SOURCE_DIR}/src/global/Validation.cpp
            ${PROJECT_SOURCE_DIR}/src/database/MarkersRepo.cpp
            ${PROJECT_SOURCE_DIR}/src/database/Database.cpp
            ${PROJECT_SOURCE_DIR}/src/global/Notice.cpp
            ${PROJECT_SOURCE_DIR}/src/ui/widget/UpdateStatusWidget.cpp
            ${PROJECT_SOURCE_DIR}/include/ui/widget/UpdateStatusWidget.h
            ${PROJECT_SOURCE_DIR}/src/ui/widget/MaterialIcon.cpp
            ${PROJECT_SOURCE_DIR}/include/ui/setting/ThemeManager.hpp
        LIBRARIES Qt6::Widgets Qt6::Network Qt6::Svg
            Throned::FkYAML Throned::Protocol Throned::SQLiteCpp
)
throned_test_needs_url_scheme(throned_window_notices_tests)
if (WIN32)
    target_sources(throned_window_notices_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/sys/windows/WinVersion.cpp)
    target_link_libraries(throned_window_notices_tests PRIVATE ntdll)
    add_test(NAME throned_mica_theme_change
        COMMAND Throned -ui-preview ${PROJECT_BINARY_DIR}/mica-theme-cycle
            -ui-preview-theme-cycle -theme "Mica (Windows 11)")
    # WIN32_EXECUTABLE has no console, so Qt sends a failed assertion to the debugger unless forced.
    set_tests_properties(throned_mica_theme_change PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
        ENVIRONMENT "QT_FORCE_STDERR_LOGGING=1")
    add_test(NAME throned_mica_activation
        COMMAND Throned -ui-preview ${PROJECT_BINARY_DIR}/mica-activation
            -ui-preview-backdrop -ui-preview-mica-activation -theme "Mica (Windows 11)")
    set_tests_properties(throned_mica_activation PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
        ENVIRONMENT "QT_FORCE_STDERR_LOGGING=1")
endif ()

throned_add_qt_test(throned_diagnostics_tests
        OFFSCREEN
        TIMEOUT 30
        SOURCES
            test_diagnostics.cpp
            ${PROJECT_SOURCE_DIR}/src/ui/stats/diagnostics_window.cpp
            ${PROJECT_SOURCE_DIR}/include/ui/stats/diagnostics_window.h
            ${PROJECT_SOURCE_DIR}/src/ui/widget/MaterialIcon.cpp
            ${PROJECT_SOURCE_DIR}/src/ui/widget/ThronedTitleBar.cpp
            ${PROJECT_SOURCE_DIR}/src/ui/stats/TrafficChartWidget.cpp
            ${PROJECT_SOURCE_DIR}/include/ui/stats/TrafficChartWidget.h
            ${PROJECT_SOURCE_DIR}/include/ui/setting/ThemeManager.hpp
        LIBRARIES Qt6::Widgets Qt6::Network Qt6::Svg
            Throned::FkYAML Throned::Protocol Throned::SQLiteCpp
)

throned_add_qt_test(throned_traffic_stats_tests
        TIMEOUT 30
        SOURCES
            test_traffic_stats.cpp
            ${PROJECT_SOURCE_DIR}/src/database/TrafficStatsRepo.cpp
            ${PROJECT_SOURCE_DIR}/include/database/TrafficStatsRepo.h
            ${PROJECT_SOURCE_DIR}/src/database/Database.cpp
            ${PROJECT_SOURCE_DIR}/src/global/Notice.cpp
        LIBRARIES Qt6::Widgets Throned::SQLiteCpp
)

throned_add_qt_test(throned_site_reachability_tests
        OFFSCREEN
        TIMEOUT 30
        SOURCES
            test_site_reachability.cpp
            ${PROJECT_SOURCE_DIR}/src/ui/stats/dialog_site_reachability.cpp
            ${PROJECT_SOURCE_DIR}/include/ui/stats/dialog_site_reachability.h
            ${PROJECT_SOURCE_DIR}/include/ui/setting/ThemeManager.hpp
        LIBRARIES Qt6::Widgets Qt6::Network
            Throned::FkYAML Throned::Protocol Throned::SQLiteCpp
)

throned_add_qt_test(throned_tests
        SOURCES test_validate.cpp ${PROJECT_SOURCE_DIR}/src/configs/validate.cpp)

throned_add_qt_test(throned_route_tests
        SOURCES test_route_rule.cpp ${PROJECT_SOURCE_DIR}/src/database/entities/RouteRule.cpp ${PROJECT_SOURCE_DIR}/src/global/Validation.cpp
            stub_process_rules.cpp
        LIBRARIES Qt6::Widgets Qt6::Network Throned::FkYAML Throned::SQLiteCpp)

throned_add_qt_test(throned_app_routes_tests
        SOURCES test_app_routes.cpp
            ${PROJECT_SOURCE_DIR}/src/database/entities/AppRoutes.cpp
            ${PROJECT_SOURCE_DIR}/src/database/entities/RuleLine.cpp
            ${PROJECT_SOURCE_DIR}/src/database/entities/RouteRule.cpp
            ${PROJECT_SOURCE_DIR}/src/global/Validation.cpp
            stub_process_rules.cpp
        LIBRARIES Qt6::Widgets Qt6::Network Throned::FkYAML Throned::SQLiteCpp)
target_compile_definitions(throned_app_routes_tests PRIVATE APP_CATALOG="${PROJECT_SOURCE_DIR}/res/routing/apps.json")

throned_add_qt_test(throned_rule_line_tests
        SOURCES test_rule_line.cpp ${PROJECT_SOURCE_DIR}/src/database/entities/RuleLine.cpp
        LIBRARIES Qt6::Widgets Qt6::Network)

throned_add_qt_test(throned_store_applications_tests
        SOURCES test_store_applications.cpp ${PROJECT_SOURCE_DIR}/src/ui/setting/StoreApplications.cpp)

throned_add_qt_test(throned_share_link_tests
        SOURCES test_share_link.cpp ${PROJECT_SOURCE_DIR}/src/global/ShareLinkB64.cpp)

throned_add_qt_test(throned_outbound_tests
        TIMEOUT 30
        SOURCES
            test_outbounds.cpp
            ${PROJECT_SOURCE_DIR}/src/configs/outbounds/masque.cpp
            ${PROJECT_SOURCE_DIR}/src/configs/outbounds/naive.cpp
            ${PROJECT_SOURCE_DIR}/src/configs/outbounds/trusttunnel.cpp
            ${PROJECT_SOURCE_DIR}/src/configs/outbounds/http.cpp
            ${PROJECT_SOURCE_DIR}/src/configs/common/Outbound.cpp
            ${PROJECT_SOURCE_DIR}/src/configs/common/DialFields.cpp
            ${PROJECT_SOURCE_DIR}/src/configs/common/TLS.cpp
            ${PROJECT_SOURCE_DIR}/src/configs/common/QUICFields.cpp
            ${PROJECT_SOURCE_DIR}/src/configs/common/transport.cpp
            ${PROJECT_SOURCE_DIR}/src/configs/common/multiplex.cpp
            ${PROJECT_SOURCE_DIR}/src/configs/common/xrayStreamSetting.cpp
            ${PROJECT_SOURCE_DIR}/src/configs/common/xrayMultiplex.cpp
            ${PROJECT_SOURCE_DIR}/src/configs/common/ResolverSource.cpp
            ${PROJECT_SOURCE_DIR}/src/database/IpListsRepo.cpp
            ${PROJECT_SOURCE_DIR}/src/configs/common/utils.cpp
            ${PROJECT_SOURCE_DIR}/src/configs/ParseDiagnostics.cpp
            ${PROJECT_SOURCE_DIR}/src/global/Validation.cpp
            ${PROJECT_SOURCE_DIR}/src/database/SettingsRepo.cpp
            ${PROJECT_SOURCE_DIR}/src/database/SettingsSchema.cpp
            ${PROJECT_SOURCE_DIR}/src/database/Database.cpp
            ${PROJECT_SOURCE_DIR}/src/global/Notice.cpp
            ${PROJECT_SOURCE_DIR}/src/global/Utils.cpp
            ${PROJECT_SOURCE_DIR}/src/global/LogBuffer.cpp
            stub_route_dns.cpp
            ${PROJECT_SOURCE_DIR}/src/global/ReleaseNotes.cpp
        LIBRARIES Qt6::Widgets Qt6::Network Qt6::Svg
            Throned::FkYAML Throned::Protocol Throned::SQLiteCpp
)
throned_test_needs_url_scheme(throned_outbound_tests)
if (WIN32)
    target_sources(throned_outbound_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/sys/windows/guihelper.cpp
        ${PROJECT_SOURCE_DIR}/src/sys/windows/WinVersion.cpp)
    target_link_libraries(throned_outbound_tests PRIVATE ${PLATFORM_LIBRARIES})
endif ()

throned_add_qt_test(throned_sub_info_tests
        SOURCES test_sub_info.cpp ${PROJECT_SOURCE_DIR}/src/configs/sub/SubInfo.cpp)

throned_add_qt_test(throned_log_level_tests SOURCES test_log_level.cpp)

throned_add_qt_test(throned_simple_server_sheet_tests
        OFFSCREEN
        TIMEOUT 30
        SOURCES
            test_simple_server_sheet.cpp
            ${PROJECT_SOURCE_DIR}/src/ui/widget/SimpleSheet.cpp
            ${PROJECT_SOURCE_DIR}/include/ui/widget/SimpleSheet.h
            ${PROJECT_SOURCE_DIR}/src/ui/widget/MaterialIcon.cpp
            ${PROJECT_SOURCE_DIR}/include/ui/setting/ThemeManager.hpp
        LIBRARIES Qt6::Widgets Qt6::Svg
)

throned_add_qt_test(throned_release_notes_tests
        SOURCES test_release_notes.cpp ${PROJECT_SOURCE_DIR}/src/global/ReleaseNotes.cpp)

throned_add_qt_test(throned_simple_routes_page_tests
        OFFSCREEN TIMEOUT 30
        SOURCES test_simple_routes_page.cpp
            ${PROJECT_SOURCE_DIR}/src/ui/widget/SimpleRoutesPage.cpp
            ${PROJECT_SOURCE_DIR}/src/ui/widget/ThronedToggle.cpp
            ${PROJECT_SOURCE_DIR}/include/ui/widget/SimpleRoutesPage.h
            ${PROJECT_SOURCE_DIR}/src/ui/widget/SimpleSheet.cpp
            ${PROJECT_SOURCE_DIR}/include/ui/widget/SimpleSheet.h
            ${PROJECT_SOURCE_DIR}/src/ui/widget/MaterialIcon.cpp
            ${PROJECT_SOURCE_DIR}/include/ui/setting/ThemeManager.hpp
            ${PROJECT_SOURCE_DIR}/src/database/entities/AppRoutes.cpp
            ${PROJECT_SOURCE_DIR}/src/database/entities/RuleLine.cpp
            ${PROJECT_SOURCE_DIR}/src/database/entities/RouteRule.cpp
            stub_process_rules.cpp
            ${PROJECT_SOURCE_DIR}/src/global/Validation.cpp
        LIBRARIES Qt6::Widgets Qt6::Network Qt6::Svg Throned::FkYAML Throned::SQLiteCpp)
qt_add_resources(throned_simple_routes_page_tests "simple_test_catalog"
        PREFIX "/routing" BASE "${PROJECT_SOURCE_DIR}/res/routing"
        FILES "${PROJECT_SOURCE_DIR}/res/routing/apps.json")

add_test(NAME throned_protocol_editors
    COMMAND Throned -ui-preview ${PROJECT_BINARY_DIR}/protocol-editors
        -ui-preview-protocols -theme "Throned Graphite")
set_tests_properties(throned_protocol_editors PROPERTIES TIMEOUT 30
    ENVIRONMENT "QT_FORCE_STDERR_LOGGING=1")
if (UNIX AND NOT APPLE)
    set_property(TEST throned_protocol_editors APPEND PROPERTY
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif ()

foreach (language en ru fa zh)
    add_test(NAME throned_simple_mode_${language}
        COMMAND Throned -ui-preview ${PROJECT_BINARY_DIR}/simple-${language}
            -ui-preview-simple -theme "Throned Graphite" -lang ${language})
    set_tests_properties(throned_simple_mode_${language} PROPERTIES TIMEOUT 30
        ENVIRONMENT "QT_FORCE_STDERR_LOGGING=1")
    if (UNIX AND NOT APPLE)
        set_property(TEST throned_simple_mode_${language} APPEND PROPERTY
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endif ()
    add_test(NAME throned_narrow_layout_${language}
        COMMAND Throned -ui-preview ${PROJECT_BINARY_DIR}/narrow-${language}
            -ui-preview-narrow-check -theme "Throned Graphite" -lang ${language})
    set_tests_properties(throned_narrow_layout_${language} PROPERTIES TIMEOUT 30
        ENVIRONMENT "QT_FORCE_STDERR_LOGGING=1")
    if (UNIX AND NOT APPLE)
        set_property(TEST throned_narrow_layout_${language} APPEND PROPERTY
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endif ()
endforeach ()

add_test(NAME throned_compact_ux
    COMMAND Throned -ui-preview ${PROJECT_BINARY_DIR}/compact-ux
        -ui-preview-compact-ux -theme "Throned Graphite" -lang en)
set_tests_properties(throned_compact_ux PROPERTIES TIMEOUT 30
    ENVIRONMENT "QT_FORCE_STDERR_LOGGING=1")
if (UNIX AND NOT APPLE)
    set_property(TEST throned_compact_ux APPEND PROPERTY ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif ()

add_test(NAME throned_test_progress
    COMMAND Throned -ui-preview ${PROJECT_BINARY_DIR}/test-progress
        -ui-preview-test-progress -theme "Throned Graphite" -lang en)
set_tests_properties(throned_test_progress PROPERTIES TIMEOUT 30
    ENVIRONMENT "QT_FORCE_STDERR_LOGGING=1")
if (UNIX AND NOT APPLE)
    set_property(TEST throned_test_progress APPEND PROPERTY ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif ()
