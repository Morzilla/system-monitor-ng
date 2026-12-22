/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// System Monitor NG (mock-ups of 2026-12-22): at the left the pages, Processes and Performance. The window's
// background is the theme's: here there are only frosts over it.

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Kirigami.AbstractApplicationWindow {
    id: root

    title: (page === "processes" ? look.t("Processes", "Processi") : look.t("Performance", "Prestazioni")) + " — " + look.t("System Monitor NG", "Monitor di sistema NG")
    width: Math.min(Screen.desktopAvailableWidth, 1360)
    height: Math.min(Screen.desktopAvailableHeight, 840)
    minimumWidth: 900
    minimumHeight: 560
    // (shown by the program, once it is where it was)
    visible: false

    property string page: "processes"
    // (the names of the pages make room for the list in a small window)
    readonly property bool narrow: width < 1080

    Look { id: look }
    Monitor {
        id: monitor
        window: root
        onReveal: root.page = "processes"
    }

    // to the file that was chosen, and says how it went
    function save(file) {
        const wrong = monitor.save(file);
        const name = decodeURIComponent(file.toString().split("/").pop());
        if (wrong === "") {
            showPassiveNotification(look.t("Saved: %1", "Salvato: %1").arg(name), 6000, look.t("Show", "Mostra"), () => monitor.showInFolder(file));
        } else {
            showPassiveNotification(look.t("Not saved. %1", "Non salvato. %1").arg(wrong), 9000);
        }
    }

    Shortcut { sequences: [StandardKey.Quit]; onActivated: Qt.quit() }
    Shortcut { sequence: "Ctrl+1"; onActivated: root.page = "processes" }
    Shortcut { sequence: "Ctrl+2"; onActivated: root.page = "performance" }

    component PageButton: QQC2.AbstractButton {
        id: button
        property string name
        property string iconName
        property bool current: root.page === name
        Layout.fillWidth: true
        implicitHeight: 38
        hoverEnabled: true
        focusPolicy: Qt.StrongFocus
        property string tip: text
        property bool alwaysTip
        onClicked: if (name) root.page = name
        Accessible.role: Accessible.PageTab
        Accessible.name: text
        Accessible.selected: current
        QQC2.ToolTip.text: tip
        QQC2.ToolTip.visible: (root.narrow || alwaysTip) && hovered
        background: Rectangle {
            radius: 12
            color: button.current ? look.chosen : button.hovered ? look.control : "transparent"
            border.width: button.visualFocus ? 2 : 0
            border.color: look.ring
        }
        contentItem: Item {
            Kirigami.Icon {
                id: pageIcon
                x: root.narrow ? (parent.width - width) / 2 : 12
                anchors.verticalCenter: parent.verticalCenter
                width: 16
                height: 16
                source: button.iconName
                isMask: true
                color: button.current ? look.chosenText : look.text
            }
            QQC2.Label {
                visible: !root.narrow
                anchors { left: pageIcon.right; leftMargin: 11; right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
                text: button.text
                elide: Text.ElideRight
                color: button.current ? look.chosenText : look.text
                font.weight: button.current ? Font.DemiBold : Font.Normal
            }
        }
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            Layout.fillHeight: true
            Layout.preferredWidth: root.narrow ? 58 : 206
            color: look.dark ? Qt.rgba(1, 1, 1, 0.05) : Qt.rgba(1, 1, 1, 0.30)
            topRightRadius: 14
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 10
                spacing: 3
                PageButton { name: "processes"; text: look.t("Processes", "Processi"); iconName: "view-list-details-symbolic" }
                PageButton { name: "performance"; text: look.t("Performance", "Prestazioni"); iconName: "speedometer-symbolic" }
                Item { Layout.fillHeight: true }
                QQC2.Label {
                    visible: !root.narrow
                    Layout.fillWidth: true
                    Layout.margins: 10
                    text: monitor.machine.summary
                    color: look.hint
                    font: Kirigami.Theme.smallFont
                    lineHeight: 1.2
                    wrapMode: Text.Wrap
                }
                // the pieces of the system too: with the password, for as long as this is on
                PageButton {
                    visible: monitor.admin !== ""
                    enabled: monitor.admin !== "asking"
                    current: monitor.admin === "on"
                    text: current ? look.t("Administrator: on", "Amministratore: sì") : enabled ? look.t("Administrator…", "Amministratore…") : look.t("Password…", "Password…")
                    tip: current ? look.t("You can manage the system's processes too. Press to go back to yours only.", "Puoi gestire anche i processi di sistema. Premi per tornare solo ai tuoi.")
                        : look.t("Manage the system's processes too: asks for the administrator's password.", "Gestisci anche i processi di sistema: chiede la password di amministratore.")
                    alwaysTip: true
                    iconName: current ? "security-high-symbolic" : "lock-symbolic"
                    Accessible.role: Accessible.CheckBox
                    Accessible.checked: current
                    onClicked: {
                        root.page = "processes";
                        current ? monitor.stopAdmin() : monitor.startAdmin();
                    }
                }
            }
        }

        ProcessesPage {
            visible: root.page === "processes"
            Layout.fillWidth: true
            Layout.fillHeight: true
            monitor: monitor
            look: look
            onSave: file => root.save(file)
        }
        PerformancePage {
            visible: root.page === "performance"
            Layout.fillWidth: true
            Layout.fillHeight: true
            monitor: monitor
            look: look
            onAllProcesses: root.page = "processes"
            onSave: file => root.save(file)
        }
    }
}
