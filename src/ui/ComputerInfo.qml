/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// This computer in a few lines, and who is connected to it: at the bottom of the side bar, or beside it where that is
// narrow. What is not known has no line. It scrolls where there is no room for all of it.

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

QQC2.ScrollView {
    id: info

    required property Monitor monitor
    required property Look look
    readonly property Machine machine: monitor.machine
    readonly property var facts: machine.about
    readonly property var people: monitor.people
    readonly property font strong: Qt.font({ family: Kirigami.Theme.defaultFont.family, pointSize: Kirigami.Theme.defaultFont.pointSize, weight: Font.DemiBold })
    // (the keyboard comes here only if there is something to scroll)
    readonly property bool scrolls: content.height > height - topPadding - bottomPadding + 1

    // (each by itself: the style gives them one by one too; at the right with the room for the scroll bar)
    leftPadding: 10
    rightPadding: 18
    topPadding: 10
    bottomPadding: 10
    implicitHeight: content.implicitHeight + topPadding + bottomPadding
    contentWidth: availableWidth
    contentHeight: content.implicitHeight
    QQC2.ScrollBar.horizontal.policy: QQC2.ScrollBar.AlwaysOff
    activeFocusOnTab: scrolls || activeFocus
    Accessible.role: Accessible.Grouping
    Accessible.name: look.t("This computer", "Questo computer")

    function scrollBy(step) {
        contentItem.contentY = Math.max(0, Math.min(contentHeight - availableHeight, contentItem.contentY + step));
    }
    Keys.onUpPressed: scrollBy(-40)
    Keys.onDownPressed: scrollBy(40)
    background: Rectangle {
        visible: info.visualFocus
        radius: 12
        color: "transparent"
        border { width: 2; color: info.look.ring }
    }

    component Small: QQC2.Label {
        id: small
        property string tip
        Layout.fillWidth: true
        textFormat: Text.PlainText
        color: info.look.hint
        font: Kirigami.Theme.smallFont
        elide: Text.ElideRight
        HoverHandler { id: smallHover }
        QQC2.ToolTip.text: tip || text
        QQC2.ToolTip.visible: smallHover.hovered && (tip !== "" || truncated)
        QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
    }

    ColumnLayout {
        id: content
        width: info.availableWidth
        spacing: 4

        Small {
            text: info.machine.name || info.look.t("This computer", "Questo computer")
            color: info.look.text
            font: info.strong
        }
        Small {
            Layout.topMargin: -4
            Layout.bottomMargin: 4
            visible: text !== ""
            text: info.machine.system.value ?? ""
            tip: info.machine.system.tip !== text ? info.machine.system.tip ?? "" : ""
        }
        Repeater {
            // (by number: a new list would make new lines each time)
            model: info.facts.length
            RowLayout {
                id: fact
                required property int index
                readonly property var data_: info.facts[index] ?? {}
                Layout.fillWidth: true
                spacing: 8
                Accessible.role: Accessible.StaticText
                Accessible.name: (data_.name ?? "") + ": " + (data_.value ?? "")
                Small { Layout.fillWidth: false; text: fact.data_.name ?? ""; Accessible.ignored: true }
                Small {
                    text: fact.data_.value ?? ""
                    tip: fact.data_.tip ?? ""
                    color: info.look.text
                    horizontalAlignment: Text.AlignRight
                    Accessible.ignored: true
                }
            }
        }

        Rectangle {
            visible: info.monitor.others >= 0
            Layout.fillWidth: true
            Layout.topMargin: 6
            Layout.bottomMargin: 4
            implicitHeight: 1
            color: info.look.line
        }
        Small {
            visible: info.people.length > 0
            Layout.bottomMargin: 2
            text: info.look.t("Connected", "Chi è collegato")
            color: info.look.text
            font: info.strong
        }
        Repeater {
            model: info.people.length
            RowLayout {
                id: person
                required property int index
                readonly property var data_: info.people[index] ?? {}
                readonly property string who: (data_.name ?? "") + (data_.me ? info.look.t(" (you)", " (tu)") : "")
                Layout.fillWidth: true
                Layout.bottomMargin: 4
                spacing: 8
                Accessible.role: Accessible.StaticText
                Accessible.name: [who, data_.where, data_.since].filter(part => part).join(", ")
                Rectangle {
                    Layout.alignment: Qt.AlignTop
                    Layout.topMargin: 2
                    implicitWidth: 26
                    implicitHeight: 26
                    radius: 13
                    color: picture.visible ? "transparent" : info.look.chosen
                    QQC2.Label {
                        anchors.centerIn: parent
                        visible: !picture.visible
                        // (a letter may be made of two units)
                        text: (Array.from(person.data_.name ?? "")[0] ?? "?").toUpperCase()
                        textFormat: Text.PlainText
                        color: info.look.chosenText
                        font { pixelSize: 13; weight: Font.DemiBold }
                        Accessible.ignored: true
                    }
                    Kirigami.ShadowedImage {
                        id: picture
                        anchors.fill: parent
                        visible: status === Image.Ready
                        radius: 13
                        color: "transparent"
                        asynchronous: true
                        fillMode: Image.PreserveAspectCrop
                        sourceSize: Qt.size(64, 64)
                        source: person.data_.picture ?? ""
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 0
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 4
                        // (a long name gives way, and not the word that tells who it is)
                        Small {
                            Layout.fillWidth: true
                            Layout.maximumWidth: Math.ceil(implicitWidth)
                            text: person.data_.name ?? ""
                            tip: person.data_.login !== text ? text + " · " + person.data_.login : ""
                            color: info.look.text
                            font: Kirigami.Theme.defaultFont
                            Accessible.ignored: true
                        }
                        Small { visible: person.data_.me ?? false; Layout.fillWidth: false; text: info.look.t("(you)", "(tu)"); Accessible.ignored: true }
                        Item { Layout.fillWidth: true }
                    }
                    Small {
                        text: person.data_.where ?? ""
                        wrapMode: Text.Wrap
                        maximumLineCount: 2
                        Accessible.ignored: true
                    }
                    Small { visible: text !== ""; text: person.data_.since ?? ""; Accessible.ignored: true }
                }
            }
        }
        Small {
            visible: info.monitor.others === 0
            text: info.look.t("Nobody else is connected", "Nessun altro è collegato")
            wrapMode: Text.Wrap
        }
    }
}
