/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// A small button with only a picture; its text is what it says when pointed at.

import QtQuick
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami

QQC2.AbstractButton {
    id: button
    required property Look look
    property string source
    property bool open // (what it opens is there: its name would lie over it)
    implicitWidth: 34
    implicitHeight: 34
    hoverEnabled: true
    Accessible.name: text
    QQC2.ToolTip.text: text
    QQC2.ToolTip.visible: hovered && !open
    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
    background: Rectangle {
        radius: 12
        color: button.hovered ? button.look.control : button.look.line
        border.width: button.visualFocus ? 2 : 0
        border.color: button.look.ring
    }
    contentItem: Item {
        Kirigami.Icon {
            anchors.centerIn: parent
            width: 16
            height: 16
            source: button.source
            isMask: true
            color: button.look.text
        }
    }
}
