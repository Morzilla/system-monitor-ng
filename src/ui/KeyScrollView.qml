/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
import QtQuick
import QtQuick.Controls as QQC2

// A view that the keyboard scrolls too. It comes there only if there is something to scroll.
QQC2.ScrollView {
    id: view
    required property Look look
    readonly property bool scrolls: contentHeight > height + 1
    activeFocusOnTab: scrolls
    function scrollBy(step) {
        contentItem.contentY = Math.max(0, Math.min(contentHeight - height, contentItem.contentY + step));
    }
    Keys.onUpPressed: scrollBy(-56)
    Keys.onDownPressed: scrollBy(56)
    Keys.onPressed: event => {
        const steps = ({ [Qt.Key_PageUp]: -height * 0.9, [Qt.Key_PageDown]: height * 0.9, [Qt.Key_Home]: -Infinity, [Qt.Key_End]: Infinity });
        if (event.key in steps) {
            scrollBy(steps[event.key]);
            event.accepted = true;
        }
    }
    background: Rectangle {
        visible: view.visualFocus
        anchors { fill: parent; margins: -4 }
        radius: 12
        color: "transparent"
        border { width: 2; color: view.look.accentText }
    }
}
