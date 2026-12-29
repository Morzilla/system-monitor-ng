# SPDX-FileCopyrightText: 2026 Morzilla
# SPDX-License-Identifier: GPL-2.0-or-later
include(ECMAddTests)

ecm_add_tests(groupingtest.cpp controltest.cpp historytest.cpp hardwaretest.cpp sessionstest.cpp LINK_LIBRARIES sysmoncore Qt6::Test Qt6::DBus)

target_compile_definitions(controltest PRIVATE HELPER="$<TARGET_FILE:ng-system-monitor-helper>")
add_dependencies(controltest ng-system-monitor-helper)

# the window driven by a script, for hidden.sh: not a test by itself, and not installed
add_executable(sysmondrive drive.cpp)
target_link_libraries(sysmondrive PRIVATE sysmonui sysmonuiplugin KF6::I18n KF6::I18nQml Qt6::GuiPrivate Qt6::QuickPrivate Qt6::Test Qt6::Widgets Qt6::QuickControls2)
