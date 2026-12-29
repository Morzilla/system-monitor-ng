/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// Which cores an app may use. A core with two threads is one choice here; where a program had only one of the two, it
// stays so until that core is pressed.

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

QQC2.Popup {
    id: dialog

    required property Monitor monitor
    required property Look look
    signal done
    property string name
    property var cores: []
    property var states: [] // 0 none, 1 some of its threads, 2 all
    property var now: []
    readonly property int count: states.filter(state => state > 0).length

    function set(index, state) {
        const list = states.slice();
        list[index] = state;
        states = list;
    }

    Connections {
        target: dialog.monitor
        function onCoresAskedChanged() {
            const asked = dialog.monitor.coresAsked;
            if (asked.name !== undefined) {
                dialog.name = asked.name;
                dialog.cores = asked.cores;
                dialog.states = asked.cores.map(core => core.state);
                dialog.now = asked.now;
                dialog.open();
            } else {
                dialog.close();
            }
        }
    }

    parent: QQC2.Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(500 * look.grow, parent.width - 40)
    height: Math.min(implicitHeight, parent.height - 24)
    padding: 20
    modal: true
    dim: true
    focus: true
    QQC2.Overlay.modal: Rectangle { color: Qt.rgba(0, 0, 0, dialog.look.dark ? 0.45 : 0.22) }
    onOpened: every.forceActiveFocus(Qt.TabFocusReason)
    onClosed: {
        monitor.forgetCores();
        Qt.callLater(() => dialog.done());
    }
    background: Rectangle {
        radius: 16
        color: Qt.alpha(dialog.look.base, dialog.look.dark ? 0.93 : 0.90)
        border.color: dialog.look.dark ? dialog.look.cardEdge : dialog.look.line
    }
    contentItem: ColumnLayout {
        spacing: 12
        Accessible.role: Accessible.Dialog
        Accessible.name: title.text
        Kirigami.Heading {
            id: title
            Layout.fillWidth: true
            level: 2
            font.weight: Font.DemiBold
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            text: dialog.look.t("Which cores may %1 use?", "Quali core può usare %1?").arg(dialog.name)
        }
        QQC2.Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: dialog.look.hint
            text: dialog.look.t("With fewer cores it leaves the others free, but it may become slower. It lasts until it is closed.",
                                "Con meno core lascia liberi gli altri, ma può diventare più lenta. Vale finché non si chiude.")
        }
        RowLayout {
            spacing: 8
            QQC2.Button {
                id: every
                text: dialog.look.t("All", "Tutti")
                onClicked: dialog.states = dialog.cores.map(() => 2)
            }
            QQC2.Button {
                text: dialog.look.t("Half", "Metà")
                onClicked: dialog.states = dialog.cores.map((core, i) => i < Math.ceil(dialog.cores.length / 2) ? 2 : 0)
            }
            QQC2.Button {
                visible: dialog.cores.some(core => core.saving) && dialog.cores.some(core => !core.saving)
                text: dialog.look.t("Only the saving ones", "Solo quelli a risparmio")
                onClicked: dialog.states = dialog.cores.map(core => core.saving ? 2 : 0)
            }
            Item { Layout.fillWidth: true }
            QQC2.Label { text: dialog.look.t("%1 of %2", "%1 di %2").arg(dialog.count).arg(dialog.cores.length); color: dialog.look.hint }
        }
        QQC2.ScrollView {
            id: scroll
            Layout.fillWidth: true
            // (it gives way where the window is low)
            Layout.fillHeight: true
            Layout.preferredHeight: Math.min(grid.implicitHeight, 300)
            contentWidth: availableWidth
            background: null
            GridLayout {
                id: grid
                width: scroll.availableWidth
                columns: Math.max(2, Math.floor(width / (108 * dialog.look.grow)))
                uniformCellWidths: true
                columnSpacing: 8
                rowSpacing: 8
                Repeater {
                    model: dialog.cores.length
                    QQC2.AbstractButton {
                        id: core
                        required property int index
                        readonly property int state_: dialog.states[index] ?? 0
                        Layout.fillWidth: true
                        implicitHeight: Math.max(44, dialog.look.textLine + 16)
                        hoverEnabled: true
                        text: dialog.cores[index]?.name ?? ""
                        Accessible.role: Accessible.CheckBox
                        Accessible.name: text
                        Accessible.checkable: true
                        Accessible.checked: state_ === 2
                        Accessible.checkStateMixed: state_ === 1
                        onActiveFocusChanged: {
                            if (activeFocus) {
                                const view = scroll.contentItem;
                                view.contentY = Math.max(Math.min(view.contentY, y), y + height - view.height);
                            }
                        }
                        onClicked: dialog.set(index, state_ === 2 ? 0 : 2)
                        background: Rectangle {
                            radius: 11
                            color: core.state_ > 0 ? dialog.look.chosen : core.hovered ? dialog.look.control : dialog.look.card
                            border.width: core.visualFocus ? 2 : 1
                            border.color: core.visualFocus || core.state_ > 0 ? dialog.look.ring : dialog.look.line
                        }
                        contentItem: RowLayout {
                            spacing: 6
                            Kirigami.Icon {
                                Layout.leftMargin: 4
                                implicitWidth: 16
                                implicitHeight: 16
                                source: core.state_ === 1 ? "list-remove-symbolic" : "checkmark-symbolic"
                                isMask: true
                                color: dialog.look.chosenText
                                opacity: core.state_ > 0 ? 1 : 0
                            }
                            QQC2.Label {
                                Layout.fillWidth: true
                                text: core.text
                                color: core.state_ > 0 ? dialog.look.chosenText : dialog.look.text
                                elide: Text.ElideRight
                            }
                        }
                    }
                }
            }
        }
        QQC2.Label {
            Layout.fillWidth: true
            visible: dialog.count === 0
            text: dialog.look.t("Leave it at least one.", "Lasciane almeno uno.")
            color: dialog.look.hot
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 4
            spacing: 8
            Item { Layout.fillWidth: true }
            QQC2.Button {
                text: dialog.look.t("Cancel", "Annulla")
                onClicked: dialog.close()
            }
            QQC2.Button {
                text: dialog.look.t("Apply", "Applica")
                enabled: dialog.count > 0
                onClicked: {
                    let cpus = [];
                    dialog.cores.forEach((core, i) => {
                        cpus = cpus.concat(core.cpus.filter(cpu => dialog.states[i] === 2 || (dialog.states[i] === 1 && dialog.now.includes(cpu))));
                    });
                    dialog.monitor.setCores(cpus);
                }
            }
        }
    }
}
