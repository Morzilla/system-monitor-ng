/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// One of two or more ways to see the same thing.

import QtQuick
import QtQuick.Controls as QQC2

QQC2.AbstractButton {
    id: segment
    property bool on
    required property Look look
    implicitHeight: Math.max(28, look.textLine + 4)
    leftPadding: 14
    rightPadding: 14
    hoverEnabled: true
    Accessible.role: Accessible.RadioButton
    Accessible.name: text
    Accessible.checked: on
    background: Rectangle {
        radius: 10
        color: segment.on ? segment.look.control : "transparent"
        border.width: segment.visualFocus ? 2 : 0
        border.color: segment.look.ring
    }
    contentItem: QQC2.Label {
        text: segment.text
        color: segment.on ? segment.look.chosenText : segment.look.text
        font.weight: segment.on ? Font.DemiBold : Font.Normal
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }
}
