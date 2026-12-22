# SPDX-FileCopyrightText: 2026 Morzilla
# SPDX-License-Identifier: GPL-2.0-or-later

# what the tests use too: no window in it
add_library(sysmoncore STATIC
    format.cpp format.h
    gpuuse.cpp gpuuse.h
    grouping.cpp grouping.h
    names.cpp names.h
    processcontrol.cpp processcontrol.h
    procinfo.cpp procinfo.h
)
target_include_directories(sysmoncore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(sysmoncore PUBLIC Qt6::Core Qt6::DBus KF6::CoreAddons KF6::Service)

# the pages and what feeds them, a QML module inside the program
qt_add_library(sysmonui STATIC)
qt_policy(SET QTP0001 NEW)
# (each at the top of the module, where they see its types without naming it)
set(pages
    ui/Main.qml
    ui/ProcessesPage.qml
    ui/PerformancePage.qml
    ui/SidePanel.qml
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
        windows.cpp windows.h
    QML_FILES
        ${pages}
)
target_link_libraries(sysmonui PUBLIC
    sysmoncore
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

add_executable(ng-system-monitor main.cpp)
target_compile_definitions(ng-system-monitor PRIVATE SYSMON_VERSION="${PROJECT_VERSION}")
target_link_libraries(ng-system-monitor PRIVATE
    sysmonui
    sysmonuiplugin
    KF6::CoreAddons
    KF6::DBusAddons
    KF6::I18n
    KF6::I18nQml
    KF6::WindowSystem
    Qt6::QuickControls2
    Qt6::Widgets
)
install(TARGETS ng-system-monitor ${KDE_INSTALL_TARGETS_DEFAULT_ARGS})
