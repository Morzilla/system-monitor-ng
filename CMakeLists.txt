# SPDX-FileCopyrightText: 2026 Morzilla
# SPDX-License-Identifier: GPL-2.0-or-later
cmake_minimum_required(VERSION 3.20)
project(system-monitor-ng VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(ECM 6.20 REQUIRED NO_MODULE)
set(CMAKE_MODULE_PATH ${ECM_MODULE_PATH})

include(KDEInstallDirs)
include(KDECMakeSettings)
include(KDECompilerSettings NO_POLICY_SCOPE)
include(FeatureSummary)

find_package(Qt6 6.8 REQUIRED COMPONENTS Core DBus Gui Network Qml Quick QuickControls2 Widgets)
find_package(KF6 6.20 REQUIRED COMPONENTS Config CoreAddons DBusAddons I18n Kirigami Service WindowSystem)
# the processes, their network and GPU figures, and the machine's sensors
find_package(KSysGuard REQUIRED)
# which app has a window open (KWin tells it to the programs whose desktop file asks for it)
find_package(KWayland REQUIRED)

# the names of the computer's parts
find_package(PkgConfig REQUIRED)
pkg_check_modules(UDEV REQUIRED IMPORTED_TARGET libudev)

add_subdirectory(src)

if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS GuiPrivate QuickPrivate Test)
    enable_testing()
    add_subdirectory(autotests)
endif()

install(FILES org.ng.systemmonitor.desktop DESTINATION ${KDE_INSTALL_APPDIR})

feature_summary(WHAT ALL FATAL_ON_MISSING_REQUIRED_PACKAGES)
