cmake_minimum_required(VERSION 3.21)
project(LegionConsole VERSION 0.2.0 LANGUAGES CXX)

if(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
    set(CMAKE_INSTALL_PREFIX "/usr" CACHE PATH "Installation prefix" FORCE)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(legion_telemetry src/telemetry.cpp src/linux_telemetry.cpp src/fan_curve.cpp src/system_monitor.cpp)
target_include_directories(legion_telemetry PUBLIC src)

include(CTest)
if(BUILD_TESTING)
    add_executable(telemetry_test tests/telemetry_test.cpp)
    target_link_libraries(telemetry_test PRIVATE legion_telemetry)
    add_test(NAME telemetry_simulator COMMAND telemetry_test)
    add_executable(system_monitor_test tests/system_monitor_test.cpp)
    target_link_libraries(system_monitor_test PRIVATE legion_telemetry)
    add_test(NAME system_monitor COMMAND system_monitor_test)
endif()

option(LEGION_BUILD_GUI "Build the Qt desktop application" ON)
if(LEGION_BUILD_GUI)
    find_package(Qt6 REQUIRED COMPONENTS Widgets Concurrent Sql DBus Network)
    add_library(legion_charging src/control/charging.cpp)
    target_include_directories(legion_charging PUBLIC src)
    target_link_libraries(legion_charging PUBLIC Qt6::Core)
    add_library(legion_desktop_controls src/desktop_controls.cpp src/nvidia_telemetry.cpp)
    target_include_directories(legion_desktop_controls PUBLIC src)
    target_link_libraries(legion_desktop_controls PUBLIC Qt6::DBus PRIVATE legion_telemetry)
    add_executable(legion-console src/main.cpp src/history.cpp src/live_graph.cpp src/monitor_pages.cpp src/storage_health.cpp src/process_page.cpp src/dashboard.cpp src/battery_page.cpp src/performance_page.cpp src/fan_page.cpp src/console_navigation.cpp src/desktop_pages.cpp src/network_page.cpp)
    target_sources(legion-console PRIVATE assets/icons.qrc)
    target_compile_definitions(legion-console PRIVATE LEGION_CONSOLE_VERSION="${PROJECT_VERSION}")
    set_target_properties(legion-console PROPERTIES AUTORCC ON)
    target_link_libraries(legion-console PRIVATE legion_telemetry legion_charging legion_desktop_controls Qt6::Widgets Qt6::Concurrent Qt6::Sql Qt6::DBus Qt6::Network)
    if(BUILD_TESTING)
        find_package(Qt6 REQUIRED COMPONENTS Test)
        add_executable(linux_telemetry_test tests/linux_telemetry_test.cpp)
        set_target_properties(linux_telemetry_test PROPERTIES AUTOMOC ON)
        target_link_libraries(linux_telemetry_test PRIVATE legion_telemetry Qt6::Test)
        add_test(NAME linux_telemetry COMMAND linux_telemetry_test)
        add_executable(charging_test tests/charging_test.cpp)
        set_target_properties(charging_test PROPERTIES AUTOMOC ON)
        target_link_libraries(charging_test PRIVATE legion_charging Qt6::Test)
        add_test(NAME charging_backend COMMAND charging_test)
        add_executable(desktop_controls_test tests/desktop_controls_test.cpp)
        set_target_properties(desktop_controls_test PROPERTIES AUTOMOC ON)
        target_link_libraries(desktop_controls_test PRIVATE legion_desktop_controls Qt6::Test)
        add_test(NAME desktop_control_contract COMMAND desktop_controls_test)
        add_executable(desktop_pages_test tests/desktop_pages_test.cpp src/console_navigation.cpp src/desktop_pages.cpp src/network_page.cpp src/fan_page.cpp src/live_graph.cpp)
        set_target_properties(desktop_pages_test PROPERTIES AUTOMOC ON)
        target_link_libraries(desktop_pages_test PRIVATE legion_telemetry legion_desktop_controls Qt6::Test Qt6::Widgets Qt6::Concurrent)
        add_test(NAME desktop_pages COMMAND desktop_pages_test -platform offscreen)
        add_executable(live_history_test tests/live_history_test.cpp src/live_graph.cpp src/history.cpp)
        set_target_properties(live_history_test PROPERTIES AUTOMOC ON)
        target_link_libraries(live_history_test PRIVATE legion_telemetry Qt6::Widgets Qt6::Test Qt6::Sql)
        add_test(NAME live_history COMMAND live_history_test -platform offscreen)
        add_executable(monitor_pages_test tests/monitor_pages_test.cpp src/live_graph.cpp src/monitor_pages.cpp src/storage_health.cpp
            src/process_page.cpp src/network_page.cpp src/console_navigation.cpp src/dashboard.cpp assets/icons.qrc)
        set_target_properties(monitor_pages_test PROPERTIES AUTOMOC ON AUTORCC ON)
        target_link_libraries(monitor_pages_test PRIVATE legion_telemetry legion_desktop_controls
            Qt6::Widgets Qt6::Test Qt6::Concurrent)
        add_test(NAME monitoring_pages COMMAND monitor_pages_test -platform offscreen)
        set_tests_properties(monitoring_pages PROPERTIES TIMEOUT 25)
        add_test(NAME dashboard_smoke COMMAND legion-console
            --simulate limited --exit-after-ms 1200 -platform offscreen)
        add_test(NAME discrete_only_dashboard_smoke COMMAND legion-console
            --simulate no-igpu --exit-after-ms 1200 -platform offscreen)
        set_tests_properties(discrete_only_dashboard_smoke PROPERTIES TIMEOUT 10
            ENVIRONMENT "XDG_DATA_HOME=${CMAKE_CURRENT_BINARY_DIR}/discrete-test-data")
        add_test(NAME live_dashboard_smoke COMMAND legion-console --exit-after-ms 1200 -platform offscreen)
        set_tests_properties(dashboard_smoke live_dashboard_smoke PROPERTIES TIMEOUT 10)
        set_tests_properties(dashboard_smoke PROPERTIES
            ENVIRONMENT "XDG_DATA_HOME=${CMAKE_CURRENT_BINARY_DIR}/sim-test-data")
        set_tests_properties(live_dashboard_smoke PROPERTIES
            ENVIRONMENT "XDG_DATA_HOME=${CMAKE_CURRENT_BINARY_DIR}/test-data")
    endif()
    add_executable(legion-console-hardware src/control/service.cpp)
    set_target_properties(legion-console-hardware PROPERTIES AUTOMOC ON)
    target_link_libraries(legion-console-hardware PRIVATE legion_charging legion_telemetry Qt6::DBus)

    include(GNUInstallDirs)
    install(TARGETS legion-console-hardware RUNTIME DESTINATION ${CMAKE_INSTALL_LIBEXECDIR})
    set(LEGION_SERVICE io.github.adharxhs.LegionConsole.Hardware)
    configure_file(packaging/${LEGION_SERVICE}.service.in ${LEGION_SERVICE}.service @ONLY)
    configure_file(packaging/legion-console-hardware.service.in legion-console-hardware.service @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/legion-console-hardware.service
        DESTINATION lib/systemd/system)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/${LEGION_SERVICE}.service
        DESTINATION ${CMAKE_INSTALL_DATADIR}/dbus-1/system-services)
    install(FILES packaging/${LEGION_SERVICE}.conf DESTINATION ${CMAKE_INSTALL_DATADIR}/dbus-1/system.d)
    install(FILES packaging/io.github.adharxhs.LegionConsole.policy
        DESTINATION ${CMAKE_INSTALL_DATADIR}/polkit-1/actions)
    install(TARGETS legion-console RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

if(LEGION_BUILD_GUI)
    set(LEGION_DESKTOP_ID io.github.adharxhs.LegionConsole)
    install(FILES packaging/${LEGION_DESKTOP_ID}.desktop
        DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(FILES packaging/${LEGION_DESKTOP_ID}.autostart.desktop
        DESTINATION /etc/xdg/autostart RENAME ${LEGION_DESKTOP_ID}.desktop)
    set(LEGION_ICON_ROOT ${CMAKE_INSTALL_DATADIR}/icons/hicolor)
    set(LEGION_ICON_NAME legion-console-app)
    install(FILES assets/app-icons/legion-console.svg
        DESTINATION ${LEGION_ICON_ROOT}/scalable/apps RENAME ${LEGION_ICON_NAME}.svg)
    foreach(size IN ITEMS 16 24 32 48 64 128 256)
        set(icon_dir ${LEGION_ICON_ROOT}/${size}x${size})
        install(FILES assets/app-icons/${size}.png
            DESTINATION ${icon_dir}/apps
            RENAME ${LEGION_ICON_NAME}.png)
        set(full_icon_dir ${CMAKE_INSTALL_FULL_DATADIR}/icons/hicolor/${size}x${size})
        list(APPEND legion_icon_dirs ${full_icon_dir} ${full_icon_dir}/apps)
    endforeach()

    set(CPACK_GENERATOR RPM)
    set(CPACK_PACKAGE_NAME legion-console)
    set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Linux Task Manager and control console for Lenovo Legion and LOQ laptops")
    set(CPACK_PACKAGING_INSTALL_PREFIX "${CMAKE_INSTALL_PREFIX}")
    set(CPACK_RPM_FILE_NAME "${CPACK_PACKAGE_NAME}-${PROJECT_VERSION}.rpm")
    set(CPACK_RPM_PACKAGE_RELEASE 23)
    set(CPACK_RPM_PACKAGE_RELEASE_DIST ON)
    set(CPACK_RPM_PACKAGE_LICENSE "Unspecified")
    set(CPACK_RPM_PACKAGE_REQUIRES "qt6-qtbase, qt6-qtsvg, polkit")
    set(CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION
        /usr/share/icons /usr/share/icons/hicolor /usr/share/icons/hicolor/scalable
        /usr/share/icons/hicolor/scalable/apps ${legion_icon_dirs} /usr/share/applications
        /usr/share/dbus-1 /usr/share/dbus-1/system.d /usr/share/dbus-1/system-services
        /usr/share/polkit-1 /usr/share/polkit-1/actions /usr/libexec /usr/lib/systemd /usr/lib/systemd/system)
    include(CPack)
endif()
