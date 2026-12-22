/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// The menu of an app or a process: what the side panel's buttons do, and a few things more. It is always about what
// is chosen, so that the panel beside says the same thing.

import QtQuick
import QtQuick.Controls as QQC2

QQC2.Menu {
    id: menu

    required property Monitor monitor
    required property Look look
    readonly property var app: monitor.details
    readonly property bool allowed: app.allowed ?? false
    property string key
    property bool expandable
    property bool expanded

    modal: true // (the wheel would move the list, and the menu with it)
    dim: false
    // what it was about is over
    onAppChanged: if (visible && !(app.present ?? false)) close()
    // An entry that is not shown stays in the menu with no height. (Taking entries out and putting them back as the menu
    // opens leaves the highlighted one unpainted.) Qt's own keys would stop on it, and on the line: these step over.
    function go(from, step) {
        let next = 0;
        while (next < count && itemAt(next) !== from) {
            ++next;
        }
        for (next += step; next >= 0 && next < count; next += step) {
            const item = itemAt(next);
            if (item.enabled && item.visible && item.text !== undefined) {
                item.forceActiveFocus(step > 0 ? Qt.TabFocusReason : Qt.BacktabFocusReason);
                return;
            }
        }
    }

    component Entry: QQC2.MenuItem {
        id: entry
        property bool shown: true
        enabled: shown
        visible: shown
        height: shown ? implicitHeight : 0
        Keys.onDownPressed: menu.go(entry, 1)
        Keys.onUpPressed: menu.go(entry, -1)
    }

    Entry {
        shown: !menu.allowed
        enabled: false
        text: menu.app.mixed ? menu.look.t("Commands of different sessions", "Comandi di sessioni diverse")
            : menu.monitor.admin === "on" && menu.app.several ? menu.look.t("Choose one of its processes", "Scegli uno dei suoi processi")
            : menu.look.t("Part of the system", "Fa parte del sistema")
        icon.name: "security-high-symbolic"
    }
    Entry {
        shown: !menu.allowed && (menu.app.system ?? false) && menu.monitor.admin === "off"
        text: menu.look.t("Manage as administrator…", "Gestisci come amministratore…")
        icon.name: "system-lock-screen-symbolic"
        onTriggered: menu.monitor.startAdmin()
    }
    Entry {
        shown: menu.allowed
        text: menu.app.system ? menu.look.t("Close…", "Chiudi…") : menu.look.t("Close", "Chiudi")
        icon.name: "window-close-symbolic"
        onTriggered: menu.monitor.close()
    }
    Entry {
        shown: menu.allowed
        enabled: shown && !menu.app.slowing
        text: menu.app.slow ? menu.look.t("Normal speed", "Torna normale") : menu.look.t("Slow down", "Rallenta")
        icon.name: menu.app.slow ? "speedometer-symbolic" : "media-playback-pause-symbolic"
        onTriggered: menu.monitor.setSlow(!menu.app.slow)
    }
    Entry {
        shown: menu.allowed && (menu.app.canChooseCores ?? false)
        text: menu.look.t("Choose its cores…", "Scegli i core…")
        icon.name: "view-grid-symbolic"
        onTriggered: menu.monitor.askCores()
    }
    Entry {
        shown: menu.allowed
        text: menu.look.t("Force close…", "Forza chiusura…")
        icon.name: "process-stop-symbolic"
        onTriggered: menu.monitor.askForceClose()
    }
    QQC2.MenuSeparator {}
    Entry {
        shown: menu.expandable
        text: menu.expanded ? menu.look.t("Hide its processes", "Nascondi i suoi processi") : menu.look.t("Show its processes", "Mostra i suoi processi")
        icon.name: menu.expanded ? "arrow-up-symbolic" : "arrow-down-symbolic"
        onTriggered: menu.monitor.toggle(menu.key)
    }
    Entry {
        text: menu.monitor.detailed ? menu.look.t("Show its app", "Mostra la sua app") : menu.look.t("Show under Details", "Mostra in Dettagli")
        icon.name: "view-list-details-symbolic"
        onTriggered: menu.monitor.detailed ? menu.monitor.showApp() : menu.monitor.detailed = true
    }
    Entry {
        shown: menu.app.programShown ?? false
        text: menu.look.t("Open the program's folder", "Apri la cartella del programma")
        icon.name: "folder-open-symbolic"
        onTriggered: menu.monitor.showProgram()
    }
    Entry {
        text: menu.app.pid || menu.app.count === "1" ? menu.look.t("Copy the PID", "Copia il PID") : menu.look.t("Copy the PIDs", "Copia i PID")
        icon.name: "edit-copy-symbolic"
        onTriggered: menu.monitor.copyPids()
    }
}
