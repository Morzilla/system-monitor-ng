/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// The chosen app: its last minute, a few facts and what can be done with it. For a piece of the system there is
// nothing to be done, and it says why.

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Card {
    id: panel

    required property Monitor monitor
    readonly property var app: monitor.details
    // (with large texts in a low window, what is said about the buttons scrolls with the rest)
    readonly property bool low: look.grow > 1 && height < 500 * look.grow
    signal done // the keyboard has nowhere to go back to here

    component Fact: RowLayout {
        id: fact
        property string name
        property string value
        property bool path
        visible: value !== ""
        Layout.fillWidth: true
        spacing: 12
        QQC2.Label { text: fact.name; color: panel.look.hint; wrapMode: Text.Wrap; Layout.maximumWidth: panel.width * 0.55; Layout.alignment: Qt.AlignTop }
        QQC2.Label {
            Layout.fillWidth: true
            text: fact.value
            textFormat: Text.PlainText
            horizontalAlignment: Text.AlignRight
            wrapMode: fact.path ? Text.WrapAnywhere : panel.look.grow > 1 ? Text.Wrap : Text.NoWrap
            maximumLineCount: 2
            elide: Text.ElideRight
            HoverHandler { id: factHover }
            QQC2.ToolTip.text: text
            QQC2.ToolTip.visible: truncated && factHover.hovered
            QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
        }
    }
    component Minute: ColumnLayout {
        id: minute
        property string title
        property string now
        property alias values: line.values
        property alias peak: line.peak
        property alias color: line.color
        Layout.fillWidth: true
        spacing: 6
        RowLayout {
            Layout.fillWidth: true
            QQC2.Label { Layout.fillWidth: true; text: minute.title; color: panel.look.hint; font: Kirigami.Theme.smallFont; wrapMode: panel.look.grow > 1 ? Text.Wrap : Text.NoWrap; maximumLineCount: 2; elide: Text.ElideRight }
            QQC2.Label { text: minute.now; font.pointSize: Kirigami.Theme.smallFont.pointSize; font.weight: Font.DemiBold }
        }
        MinuteGraph {
            id: line
            Layout.fillWidth: true
            implicitHeight: 62
            line: panel.look.line
            Accessible.role: Accessible.Graphic
            Accessible.name: minute.title + ": " + minute.now
        }
    }

    // what the buttons do, or why there are none
    component About: ColumnLayout {
        Layout.fillWidth: true
        spacing: 8
        QQC2.Label {
            visible: panel.app.allowed ?? false
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: panel.look.hint
            font: Kirigami.Theme.smallFont
            text: panel.app.system ? panel.look.t("It is part of the system: Close asks it to end, Force close stops it at once. You are asked before.",
                                                  "Fa parte del sistema: Chiudi le chiede di finire, Forza chiusura la ferma subito. Prima ti viene chiesta conferma.")
                : (panel.app.asks ? panel.look.t("Close asks it to quit and lets you save.", "Chiudi le chiede di uscire e ti lascia salvare.")
                : panel.app.windowsKnown ? panel.look.t("Close asks it to quit.", "Chiudi le chiede di uscire.")
                : panel.look.t("Close asks it to quit, but what is not saved may be lost.", "Chiudi le chiede di uscire, ma quello che non hai salvato può andare perso."))
                + " " + panel.look.t("Force close stops it at once.", "Forza chiusura la ferma subito.")
        }
        QQC2.Label {
            Layout.fillWidth: true
            visible: (panel.app.allowed ?? false) && !panel.app.slow && (panel.app.slowWeak ?? false)
            wrapMode: Text.Wrap
            color: panel.look.hint
            font: Kirigami.Theme.smallFont
            text: panel.app.slowPassword
                ? panel.look.t("Slow down does little here, and going back needs the password.", "Rallenta qui può poco, e per tornare normale serve la password.")
                : panel.look.t("Slow down does little here: it was started together with other programs.", "Rallenta qui può poco: è stata avviata insieme ad altri programmi.")
        }
        Rectangle {
            visible: !panel.app.allowed
            Layout.fillWidth: true
            implicitHeight: why.implicitHeight + 22
            radius: 11
            color: panel.look.chosen
            QQC2.Label {
                id: why
                anchors { fill: parent; margins: 11 }
                wrapMode: Text.Wrap
                text: panel.app.mixed
                    ? panel.look.t("These are commands of different sessions, with nothing to do with each other. To close one of them, choose it under Details.",
                                   "Sono comandi di sessioni diverse, che non c'entrano fra loro. Per chiuderne uno, sceglilo in Dettagli.")
                    : panel.monitor.admin === "on" && panel.app.several
                    ? panel.look.t("There are several pieces of the system in here. Open the row, or go to Details, and choose one of them.",
                                   "Qui dentro ci sono più pezzi del sistema. Apri la riga, o vai in Dettagli, e scegline uno.")
                    : panel.monitor.admin === "on"
                    ? panel.look.t("It is the heart of the system: not even the administrator can close it from here.", "È il cuore del sistema: da qui non può chiuderlo nemmeno l'amministratore.")
                    : panel.look.t("It is part of the system: without it the desktop may stop working. That is why there is no Close button here.",
                                   "Fa parte del sistema: se si chiude, il desktop può smettere di funzionare. Per questo qui non c'è il pulsante Chiudi.")
            }
        }
    }

    QQC2.Label {
        anchors.centerIn: parent
        width: parent.width - 40
        visible: !panel.app.present
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
        color: panel.look.hint
        text: panel.monitor.message || (panel.monitor.chosen ? panel.look.t("It is not running any more. Choose another one.", "Non è più aperta. Scegline un'altra.") : panel.look.t("Choose an app to see more about it.", "Scegli un'app per saperne di più."))
    }

    KeyScrollView {
        id: scroll
        look: panel.look
        activeFocusOnTab: panel.low && scrolls
        anchors { top: parent.top; left: parent.left; right: parent.right; bottom: actions.top; margins: 16; bottomMargin: 10 }
        visible: panel.app.present ?? false
        contentWidth: availableWidth
        contentHeight: said.implicitHeight
        rightPadding: QQC2.ScrollBar.vertical.visible ? 14 : 0

        ColumnLayout {
            id: said
            width: scroll.availableWidth
            spacing: 14
            RowLayout {
                Layout.fillWidth: true
                spacing: 11
                Kirigami.Icon {
                    implicitWidth: 40
                    implicitHeight: 40
                    source: panel.app.icon ?? ""
                    fallback: "application-x-executable"
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 0
                    Kirigami.Heading {
                        Layout.fillWidth: true
                        level: 3
                        text: panel.app.name ?? ""
                        textFormat: Text.PlainText
                        font.weight: Font.DemiBold
                        wrapMode: Text.Wrap
                        maximumLineCount: 2
                        elide: Text.ElideRight
                    }
                    QQC2.Label {
                        Layout.fillWidth: true
                        visible: text !== ""
                        text: panel.app.what ?? ""
                        textFormat: Text.PlainText
                        color: panel.look.hint
                        font: Kirigami.Theme.smallFont
                        elide: Text.ElideRight
                    }
                }
            }
            Minute {
                title: panel.look.t("CPU, last minute", "CPU, ultimo minuto")
                now: panel.app.cpu ?? ""
                values: panel.app.cpuValues ?? []
                peak: panel.app.cpuTop ?? 100
                color: panel.look.accentLine
            }
            Minute {
                title: panel.look.t("Memory, last minute", "Memoria, ultimo minuto")
                now: panel.app.memory ?? ""
                values: panel.app.memoryValues ?? []
                peak: panel.app.memoryTop ?? 1
                color: "#8f6fd6"
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 7
                Fact { name: panel.look.t("Disk", "Disco"); value: panel.app.disk ?? "" }
                Fact { name: panel.look.t("Network", "Rete"); value: panel.app.network ?? "" }
                Fact { name: "GPU"; value: panel.app.gpu ?? "" }
                Fact { name: panel.look.t("Processes", "Processi"); value: panel.app.count ?? "" }
                Fact { name: "PID"; value: panel.app.pid ?? "" }
                Fact { name: panel.look.t("Cores it may use", "Core che può usare"); value: panel.app.cores ?? "" }
                Fact { name: panel.look.t("Running for", "Aperta da"); value: panel.app.since ?? "" }
                Fact { name: panel.look.t("Program", "Programma"); value: panel.app.program ?? ""; path: true }
            }
            About { visible: panel.low }
        }
    }

    ColumnLayout {
        id: actions
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 16 }
        visible: panel.app.present ?? false
        spacing: 8

        QQC2.Label {
            Layout.fillWidth: true
            visible: text !== ""
            text: panel.monitor.message
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            font: Kirigami.Theme.smallFont
            Accessible.role: Accessible.AlertMessage
        }
        ColumnLayout {
            visible: panel.app.allowed ?? false
            Layout.fillWidth: true
            spacing: 8
            QQC2.AbstractButton {
                id: closeButton
                Layout.fillWidth: true
                implicitHeight: Math.max(36, panel.look.textLine + 12)
                leftPadding: 12
                rightPadding: 12
                hoverEnabled: true
                background: Rectangle {
                    radius: 12
                    color: closeButton.down ? Qt.darker(panel.look.main, 1.15) : closeButton.hovered ? Qt.darker(panel.look.main, 1.07) : panel.look.main
                    border.width: closeButton.visualFocus ? 2 : 0
                    border.color: panel.look.text
                }
                TextMetrics {
                    id: whole
                    font: closeLabel.font
                    text: panel.look.t("Close %1", "Chiudi %1").arg(panel.app.name ?? "")
                }
                contentItem: QQC2.Label {
                    id: closeLabel
                    text: closeButton.text
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    font.weight: Font.DemiBold
                    color: "white"
                }
                // (a long name is already the title of the panel)
                text: whole.width < width - 24 ? whole.text : panel.look.t("Close", "Chiudi")
                Accessible.name: whole.text
                onClicked: panel.monitor.close()
            }
            GridLayout {
                id: pair
                Layout.fillWidth: true
                // (one under the other where the words have no room)
                columns: Math.max(slowWords.width, forceWords.width) + 8 <= (parent.width - 8) / 2 ? 2 : 1
                columnSpacing: 8
                rowSpacing: 8
                TextMetrics { id: slowWords; font: forceButton.font; text: slowButton.text }
                TextMetrics { id: forceWords; font: forceButton.font; text: forceButton.text }
                QQC2.Button {
                    id: slowButton
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    text: panel.app.slow ? panel.look.t("Normal speed", "Torna normale") : panel.look.t("Slow down", "Rallenta")
                    enabled: !panel.app.slowing
                    onClicked: panel.monitor.setSlow(!panel.app.slow)
                }
                QQC2.Button {
                    id: forceButton
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    text: panel.look.t("Force close", "Forza chiusura")
                    onClicked: panel.monitor.askForceClose()
                }
            }
            About { visible: !panel.low }
        }
        About { visible: !panel.low && panel.app.allowed === false }
        QQC2.Button {
            Layout.fillWidth: true
            visible: (panel.app.system ?? false) && !panel.app.allowed && ["off", "asking"].includes(panel.monitor.admin)
            enabled: panel.monitor.admin === "off"
            icon.name: "system-lock-screen-symbolic"
            TextMetrics { id: adminWords; font: forceButton.font; text: panel.look.t("Manage as administrator…", "Come amministratore…") }
            // (and the lock and the edges)
            text: panel.look.grow > 1 && adminWords.width + 50 > parent.width ? panel.look.t("Administrator…", "Amministratore…") : adminWords.text
            Accessible.name: panel.look.t("Manage as administrator…", "Gestisci come amministratore…")
            onClicked: panel.monitor.startAdmin()
        }
    }

    // The question is about the processes of the moment it was asked, which the monitor keeps: if they end by
    // themselves meanwhile, it goes away.
    Connections {
        target: panel.monitor
        function onAskedChanged() {
            if (panel.monitor.asked.name !== undefined) {
                confirm.name = panel.monitor.asked.name;
                confirm.count = panel.monitor.asked.count;
                confirm.system = panel.monitor.asked.system;
                confirm.gentle = panel.monitor.asked.gentle;
                confirm.open();
            } else {
                confirm.close();
            }
        }
    }
    CoresDialog {
        monitor: panel.monitor
        look: panel.look
        onDone: panel.done()
    }
    QQC2.Popup {
        id: confirm
        property string name
        property int count
        property bool system
        property bool gentle
        parent: QQC2.Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(440 * panel.look.grow, parent.width - 40)
        padding: 20
        modal: true
        dim: true
        QQC2.Overlay.modal: Rectangle { color: Qt.rgba(0, 0, 0, panel.look.dark ? 0.45 : 0.22) }
        focus: true
        onOpened: cancel.forceActiveFocus(Qt.TabFocusReason) // (not the button that loses the work)
        onClosed: {
            panel.monitor.forgetForceClose();
            // (after the popup has put the focus where it thinks it was)
            Qt.callLater(() => {
                if (forceButton.visible) {
                    forceButton.forceActiveFocus(Qt.TabFocusReason);
                } else {
                    panel.done();
                }
            });
        }
        background: Rectangle {
            radius: 16
            color: Qt.alpha(panel.look.base, panel.look.dark ? 0.93 : 0.90)
            border.color: panel.look.dark ? panel.look.cardEdge : panel.look.line
        }
        contentItem: ColumnLayout {
            spacing: 10
            Accessible.role: Accessible.Dialog
            Accessible.name: question.text
            Kirigami.Heading {
                id: question
                Layout.fillWidth: true
                level: 2
                font.weight: Font.DemiBold
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
                text: (confirm.gentle ? panel.look.t("Close %1?", "Chiudere %1?") : panel.look.t("Force %1 to close?", "Forzare la chiusura di %1?")).arg(confirm.name)
            }
            QQC2.Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: (confirm.system ? panel.look.t("It is part of the system: without it the desktop, the network or the whole session may stop, and what you have not saved is lost. If it is a service, the system may start it again by itself.",
                                                     "Fa parte del sistema: senza, possono fermarsi il desktop, la rete o tutta la sessione, e quello che non hai salvato va perso. Se è un servizio, il sistema può riavviarlo da solo.")
                    : panel.look.t("It stops at once, without saving: what you have not saved in it is lost.", "Si ferma subito, senza salvare: quello che non hai salvato va perso."))
                    + (confirm.count > 1 ? " " + panel.look.t("It has %1 processes, and all of them are stopped.", "Ha %1 processi, e vengono fermati tutti.").arg(confirm.count) : "")
            }
            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 8
                spacing: 8
                Item { Layout.fillWidth: true }
                QQC2.Button {
                    id: cancel
                    text: panel.look.t("Cancel", "Annulla")
                    onClicked: confirm.close()
                    Keys.onReturnPressed: click()
                    Keys.onEnterPressed: click()
                }
                QQC2.Button {
                    text: confirm.gentle ? panel.look.t("Close", "Chiudi") : panel.look.t("Force close", "Forza chiusura")
                    icon.name: confirm.gentle ? "window-close" : "process-stop"
                    onClicked: panel.monitor.forceClose()
                    Keys.onReturnPressed: click()
                    Keys.onEnterPressed: click()
                }
            }
        }
    }
}
