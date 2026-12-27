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
    width: Math.min(Screen.desktopAvailableWidth, 1360 * look.grow)
    height: Math.min(Screen.desktopAvailableHeight, 840 * look.grow)
    minimumWidth: 900
    minimumHeight: 560
    // (shown by the program, once it is where it was)
    visible: false

    property string page: "processes"
    // (the names of the pages make room for the list in a small window)
    readonly property bool narrow: width < 1080 * look.grow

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
        implicitHeight: Math.max(38, look.textLine + 12)
        hoverEnabled: true
        focusPolicy: Qt.StrongFocus
        property string tip: text
        property bool alwaysTip
        property int count // beside the icon, if there are any
        onClicked: if (name) root.page = name
        Accessible.role: Accessible.PageTab
        Accessible.name: text
        Accessible.selected: current
        QQC2.ToolTip.text: tip
        QQC2.ToolTip.visible: (root.narrow || alwaysTip) && hovered && tip !== ""
        background: Rectangle {
            // (a pill in the accent's two colours where Breeze NG paints the side bar, as in its other side bars)
            radius: sideCard.styled ? height / 2 : 12
            color: button.current ? (sideCard.styled ? "transparent" : look.chosen) : button.hovered ? look.control : "transparent"
            gradient: button.current && sideCard.styled ? chosenGradient : null
            Gradient {
                id: chosenGradient
                orientation: Gradient.Horizontal
                GradientStop { position: 0; color: sideCard.chosen }
                GradientStop { position: 1; color: sideCard.chosenEnd }
            }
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
                color: button.current ? (sideCard.styled ? sideCard.chosenText : look.chosenText) : look.text
            }
            Rectangle {
                visible: button.count > 0
                anchors { left: pageIcon.right; leftMargin: -5; bottom: pageIcon.top; bottomMargin: -7 }
                width: Math.max(height, countText.implicitWidth + 6)
                height: 14
                radius: 7
                color: look.main
                QQC2.Label { id: countText; anchors.centerIn: parent; text: button.count; color: "white"; font { pixelSize: 10; weight: Font.DemiBold } }
            }
            QQC2.Label {
                visible: !root.narrow
                anchors { left: pageIcon.right; leftMargin: 11; right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
                text: button.text
                elide: Text.ElideRight
                color: button.current ? (sideCard.styled ? sideCard.chosenText : look.chosenText) : look.text
                font.weight: button.current ? Font.DemiBold : Font.Normal
            }
        }
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            Layout.fillHeight: true
            Layout.preferredWidth: (root.narrow ? 58 : Math.round(206 * look.grow)) + sideCard.inside
            color: sideCard.styled ? "transparent" : look.dark ? Qt.rgba(1, 1, 1, 0.05) : Qt.rgba(1, 1, 1, 0.30)
            topRightRadius: 14
            SideCard {
                id: sideCard
                // (the style's card stands this much inside the side bar, for its shadow)
                readonly property int inside: styled ? 6 : 0
                anchors.fill: parent
            }
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 10
                anchors.topMargin: 10 + sideCard.inside
                anchors.rightMargin: 10 + sideCard.inside
                spacing: 3
                PageButton { name: "processes"; text: look.t("Processes", "Processi"); iconName: "view-list-details-symbolic" }
                PageButton { name: "performance"; text: look.t("Performance", "Prestazioni"); iconName: "speedometer-symbolic" }
                Item {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.topMargin: 6
                    ComputerInfo {
                        visible: !root.narrow
                        anchors { left: parent.left; right: parent.right; rightMargin: -8; bottom: parent.bottom }
                        height: Math.min(parent.height, implicitHeight)
                        monitor: monitor
                        look: look
                    }
                }
                // (where there is no room for it, it comes beside)
                PageButton {
                    id: infoButton
                    visible: root.narrow
                    current: infoPopup.visible
                    text: look.t("This computer and who is connected", "Questo computer e chi è collegato")
                    tip: current ? "" : text
                    iconName: "computer-symbolic"
                    count: Math.max(0, monitor.others)
                    Accessible.role: Accessible.ButtonMenu
                    Accessible.description: count > 0 ? look.t("Other people: %1", "Altre persone: %1").arg(count) : ""
                    onVisibleChanged: if (!visible) infoPopup.close()
                    onClicked: infoPopup.visible ? infoPopup.close() : infoPopup.open()
                    QQC2.Popup {
                        id: infoPopup
                        x: infoButton.width + 12
                        y: infoButton.height - height
                        width: Math.min(272 * look.grow, root.width - 100)
                        height: Math.min(implicitHeight, root.height - 24)
                        margins: 12
                        topPadding: 6
                        bottomPadding: 6
                        leftPadding: 6
                        rightPadding: 0
                        focus: true
                        closePolicy: QQC2.Popup.CloseOnEscape | QQC2.Popup.CloseOnPressOutsideParent
                        background: Rectangle {
                            radius: 16
                            color: Qt.alpha(look.base, 0.96) // (nothing dims what is under it)
                            border.color: look.dark ? look.cardEdge : look.line
                        }
                        onClosed: Qt.callLater(() => {
                            // (who pressed on something else is there by now)
                            if (infoButton.visible && !root.activeFocusItem?.parent) {
                                infoButton.forceActiveFocus(Qt.PopupFocusReason);
                            }
                        })
                        contentItem: ComputerInfo {
                            focus: true
                            monitor: monitor
                            look: look
                        }
                    }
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
