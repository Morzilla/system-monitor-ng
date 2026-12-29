# SPDX-FileCopyrightText: 2026 Morzilla
# SPDX-License-Identifier: GPL-2.0-or-later

# what the tests use too: no window in it
add_library(sysmoncore STATIC
    admin.cpp admin.h
    export.cpp export.h
    format.cpp format.h
    gpuuse.cpp gpuuse.h
    grouping.cpp grouping.h
    hardware.cpp hardware.h
    history.cpp history.h
    names.cpp names.h
    processcontrol.cpp processcontrol.h
    procinfo.cpp procinfo.h
    sessions.cpp sessions.h
    software.cpp software.h
)
target_include_directories(sysmoncore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(sysmoncore PUBLIC Qt6::Core Qt6::DBus KF6::CoreAddons KF6::Service PRIVATE KF6::ConfigCore PkgConfig::UDEV)

# what acts on the system's own processes, as root: started with pkexec, see helper.cpp
set(SYSMON_HELPER "${KDE_INSTALL_FULL_LIBEXECDIR}/ng-system-monitor-helper")
target_compile_definitions(sysmoncore PRIVATE SYSMON_HELPER="${SYSMON_HELPER}")
add_executable(ng-system-monitor-helper helper.cpp)
install(TARGETS ng-system-monitor-helper DESTINATION ${KDE_INSTALL_LIBEXECDIR})
# (polkit reads it only from /usr/share; from elsewhere the password is asked for with polkit's own words)
configure_file(org.ng.systemmonitor.policy.in org.ng.systemmonitor.policy @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/org.ng.systemmonitor.policy DESTINATION ${KDE_INSTALL_DATADIR}/polkit-1/actions)

# the pages and what feeds them, a QML module inside the program
qt_add_library(sysmonui STATIC)
qt_policy(SET QTP0001 NEW)
# (each at the top of the module, where they see its types without naming it)
set(pages
    ui/Main.qml
    ui/ProcessesPage.qml
    ui/PerformancePage.qml
    ui/KeyScrollView.qml
    ui/Segment.qml
    ui/IconButton.qml
    ui/SaveDialog.qml
    ui/SidePanel.qml
    ui/CoresDialog.qml
    ui/ProcessMenu.qml
    ui/ComputerInfo.qml
    ui/MinuteGraph.qml
    ui/Card.qml
    ui/Look.qml
)
foreach(page ${pages})
    get_filename_component(name ${page} NAME)
    set_source_files_properties(${page} PROPERTIES QT_RESOURCE_ALIAS ${name})
endforeach()
qt_add_qml_module(sysmonui
    URI org.ng.systemmonitor
    VERSION 1.0
    SOURCES
        machine.cpp machine.h
        monitor.cpp monitor.h
        rowmodel.cpp rowmodel.h
        sidecard.cpp sidecard.h
        windows.cpp windows.h
    QML_FILES
        ${pages}
)
target_link_libraries(sysmonui PUBLIC
    sysmoncore
    KF6::ConfigCore
    KF6::WindowSystem
    KSysGuard::ProcessCore
    KSysGuard::Sensors
    Plasma::KWaylandClient
    Qt6::Gui
    Qt6::Qml
    Qt6::Quick
)
# (libksysguard's headers include each other from their own folder)
target_include_directories(sysmonui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

add_executable(ng-system-monitor main.cpp windowplace.cpp windowplace.h)
target_compile_definitions(ng-system-monitor PRIVATE SYSMON_VERSION="${PROJECT_VERSION}")
target_link_libraries(ng-system-monitor PRIVATE
    sysmonui
    sysmonuiplugin
    KF6::ConfigGui
    KF6::CoreAddons
    KF6::DBusAddons
    KF6::I18n
    KF6::I18nQml
    KF6::WindowSystem
    Qt6::QuickControls2
    Qt6::Widgets
)
# the window's place, kept by the compositor: Qt has it only in its private headers, from 6.11
find_package(Qt6GuiPrivate 6.11 QUIET)
target_compile_definitions(ng-system-monitor PRIVATE WITH_WINDOW_SESSION=$<BOOL:${Qt6GuiPrivate_FOUND}>)
if(Qt6GuiPrivate_FOUND)
    target_link_libraries(ng-system-monitor PRIVATE Qt6::GuiPrivate)
endif()
install(TARGETS ng-system-monitor ${KDE_INSTALL_TARGETS_DEFAULT_ARGS})
