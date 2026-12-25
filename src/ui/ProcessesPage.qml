/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// What is running: one row for each app, in three groups, with what it uses of the computer. The colour of a figure
// says how much it is, so that the heavy ones are found at a glance.

import QtCore
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import QtQuick.Shapes
import org.kde.kirigami as Kirigami

Item {
    id: page

    required property Monitor monitor
    required property Look look

    readonly property real figureWidth: Math.round(Math.max(80 + 48 * (look.grow - 1), Math.min(112 * look.grow, list.width * 0.112)))
    // in a small window the last columns make room for the names (the side panel still has their figures)
    readonly property int room: Math.max(2, Math.min(5, Math.floor((list.width - 230 - 120 * (look.grow - 1)) / figureWidth)))
    // (the one the list is in the order of is always there)
    readonly property var shown: [0, 1, 2, 3, 4].filter(i => i < room - (monitor.sortColumn >= room ? 1 : 0) || i === monitor.sortColumn)
    readonly property bool narrow: width < 960 * look.grow
    property bool folded // the side panel, where there is little room
    readonly property var columns: [
        look.t("CPU", "CPU"),
        look.t("Memory", "Memoria"),
        look.t("Disk", "Disco"),
        look.t("Network", "Rete"),
        look.t("GPU", "GPU")
    ]

    function choose(row) {
        const owner = monitor.rows.ownerAt(row);
        if (owner !== "") {
            monitor.chosen = owner;
        }
    }
    // the menu of a row: what is chosen becomes that very row, also a process inside an app
    function openMenu(item, x, y) {
        if (!item || item.gone || item.owner === "") {
            return;
        }
        list.currentIndex = item.index;
        list.forceActiveFocus(Qt.MouseFocusReason);
        monitor.chosen = item.indented ? item.key : item.owner;
        // (what the search has opened cannot be closed)
        menu.expandable = item.expandable && !(item.expanded && monitor.query !== "");
        menu.expanded = item.expanded;
        menu.key = item.key;
        menu.popup(item, x, y);
    }
    signal save(url file)
    SaveDialog {
        id: saveDialog
        monitor: page.monitor
        look: page.look
        kind: page.look.t("Processes", "Processi")
        suffix: "csv"
        currentFolder: StandardPaths.writableLocation(StandardPaths.DocumentsLocation)
        nameFilters: [page.look.t("Table (*.csv)", "Tabella (*.csv)")]
        onChosen: file => page.save(file)
    }
    ProcessMenu {
        id: menu
        monitor: page.monitor
        look: page.look
        onClosed: list.forceActiveFocus(Qt.PopupFocusReason)
    }

    function show(key) {
        const row = monitor.rows.indexOf(key);
        if (row >= 0) {
            list.currentIndex = row;
            list.positionViewAtIndex(row, ListView.Contain);
        }
    }

    Connections {
        target: page.monitor
        // (what is said is in the side panel)
        function onMessageChanged() {
            if (page.monitor.message !== "") {
                page.folded = false;
            }
        }
        function onReveal(key) {
            page.show(key);
            list.forceActiveFocus();
        }
    }
    onVisibleChanged: if (visible) show(monitor.chosen)
    // what is chosen stays in sight when the list becomes another one, and the keys go on from there
    readonly property bool detailed: monitor.detailed
    readonly property bool searching: monitor.query !== ""
    onDetailedChanged: {
        // (if nobody has chosen, from the top: the one shown at the start may be anywhere)
        list.following = monitor.picked;
        Qt.callLater(() => monitor.picked ? show(monitor.chosen) : list.positionViewAtBeginning());
    }
    onSearchingChanged: if (!searching) Qt.callLater(() => show(monitor.chosen))

    // the head of a column: its total, its name, and whether the list is in its order
    component Head: QQC2.AbstractButton {
        id: head
        property int column
        property string total
        readonly property bool sorted: page.monitor.sortColumn === column
        readonly property bool known: column < 0 || page.monitor.available[column]
        hoverEnabled: true
        onClicked: page.monitor.sortBy(column)
        Accessible.name: text + (total ? " " + total : "") + (sorted ? ", " + (page.monitor.sortAscending ? page.look.t("sorted, lowest first", "in ordine, dal più basso") : page.look.t("sorted, highest first", "in ordine, dal più alto")) : "")
        readonly property string about: {
            if (!known) {
                return column === 3 ? page.look.t("This computer does not tell which app uses the network.", "Questo computer non dice quale app usa la rete.")
                                    : page.look.t("The graphics driver does not tell which app uses it.", "Il driver della scheda grafica non dice quale app la usa.");
            }
            switch (column) {
            case 0:
                return page.monitor.shortCommands === "" ? "" : page.look.t("Of this, %1 is of commands so short that they were over before they could be looked at.", "Di questo, il %1 è di comandi così brevi da finire prima di poterli guardare.").arg(page.monitor.shortCommands);
            case 2:
                return page.look.t("For each app, what it asked to read and write. Above, what the disk is really doing: it may write a little later.", "Per ogni app, quello che ha chiesto di leggere e scrivere. In alto, quello che il disco sta facendo davvero: può scrivere un po' dopo.");
            case 3:
                return page.look.t("For each app also the traffic that stays inside the computer. Above, only what goes in and out of it.", "Per ogni app anche il traffico che resta dentro il computer. In alto, solo quello che entra ed esce.");
            }
            return "";
        }
        QQC2.ToolTip.visible: hovered && about !== ""
        QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
        QQC2.ToolTip.text: about
        background: Rectangle {
            radius: 10
            color: head.hovered ? page.look.control : "transparent"
            border.width: head.visualFocus ? 2 : 0
            border.color: page.look.ring
        }
        leftPadding: 4
        rightPadding: 9
        contentItem: Column {
            topPadding: head.total ? 0 : Math.max(12, page.look.textLine / 2)
            QQC2.Label {
                visible: head.total !== ""
                width: parent.width
                horizontalAlignment: Text.AlignRight
                text: head.total
                fontSizeMode: Text.HorizontalFit // (as the figures under it)
                minimumPointSize: 6
                elide: Text.ElideLeft
                font.weight: Font.DemiBold
                font.features: { "tnum": 1 }
            }
            QQC2.Label {
                width: parent.width
                horizontalAlignment: head.column < 0 ? Text.AlignLeft : Text.AlignRight
                text: head.text + (head.sorted ? (page.monitor.sortAscending ? " ↑" : " ↓") : "")
                elide: Text.ElideRight
                font.pointSize: Kirigami.Theme.smallFont.pointSize
                font.weight: head.sorted ? Font.DemiBold : Font.Normal
                color: head.sorted ? page.look.accentText : page.look.hint
            }
        }
    }

    component Figure: Item {
        id: figure
        property string text
        property real heat
        property bool memory
        readonly property bool hot: heat >= 0.8 && !memory // (much memory in use is no trouble by itself)
        width: page.figureWidth
        height: parent.height
        Rectangle {
            anchors.fill: parent
            anchors.margins: 1.5
            radius: 9
            color: figure.hot ? page.look.hotCell : page.look.heat(figure.heat)
        }
        QQC2.Label {
            anchors.fill: parent
            anchors.leftMargin: 5
            anchors.rightMargin: 9
            fontSizeMode: Text.HorizontalFit // ("≥ 53,8 MB/s" in a small window)
            minimumPointSize: 6
            horizontalAlignment: Text.AlignRight
            verticalAlignment: Text.AlignVCenter
            text: figure.text
            color: figure.hot ? page.look.hot : figure.heat < 0 || figure.text === "–" ? page.look.hint : page.look.text
            font.weight: figure.hot ? Font.DemiBold : Font.Normal
            font.features: { "tnum": 1 }
        }
    }

    ColumnLayout {
        anchors { fill: parent; leftMargin: 18; rightMargin: 18; topMargin: 8; bottomMargin: 18 }
        spacing: 12

        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            Kirigami.Heading {
                text: page.look.t("Processes", "Processi")
                level: 1
                font.weight: Font.DemiBold
            }
            Kirigami.SearchField {
                id: search
                focusSequences: page.visible ? [StandardKey.Find] : []
                Layout.fillWidth: true
                Layout.maximumWidth: 420
                placeholderText: page.look.t("Search an app, a process or a PID", "Cerca un'app, un processo o un PID")
                Accessible.name: placeholderText
                text: page.monitor.query
                onTextChanged: page.monitor.query = text
                Keys.onEscapePressed: clear()
                Keys.onDownPressed: {
                    list.forceActiveFocus();
                    list.currentIndex = Math.max(0, list.currentIndex);
                }
                Connections {
                    target: page.monitor
                    function onViewChanged() {
                        if (search.text !== page.monitor.query) {
                            search.text = page.monitor.query;
                        }
                    }
                }
            }
            Item { Layout.fillWidth: true }
            Rectangle {
                implicitWidth: segments.implicitWidth + 6
                implicitHeight: segments.implicitHeight + 6
                radius: 12
                color: page.look.line
                Row {
                    id: segments
                    anchors.centerIn: parent
                    spacing: 2
                    Segment { look: page.look; text: page.look.t("By app", "Per app"); on: !page.monitor.detailed; onClicked: page.monitor.detailed = false }
                    Segment { look: page.look; text: page.look.t("Details", "Dettagli"); on: page.monitor.detailed; onClicked: page.monitor.detailed = true }
                }
            }
            IconButton {
                look: page.look
                text: page.monitor.query === "" ? page.look.t("Save the list of the processes…", "Salva la lista dei processi…") : page.look.t("Save the processes found…", "Salva i processi trovati…")
                source: "document-save-symbolic"
                onClicked: {
                    page.monitor.takeList();
                    saveDialog.ask();
                }
            }
            IconButton {
                visible: page.narrow
                look: page.look
                text: page.folded ? page.look.t("Show the panel of the chosen app", "Mostra il pannello dell'app scelta") : page.look.t("Hide the panel, to see all the columns", "Nascondi il pannello, per vedere tutte le colonne")
                source: page.folded ? "sidebar-expand-right-symbolic" : "sidebar-collapse-right-symbolic"
                onClicked: page.folded = !page.folded
            }
        }

        // Only when something is really heavy, and has been for a few seconds. It takes its room from the list: while the
        // pointer is over that, it neither comes nor goes, nor changes its height.
        Rectangle {
            id: notice
            property var shown: ({})
            property real still
            readonly property bool over: page.monitor.notice.title === undefined
            function update() {
                if (!page.monitor.held || (shown.title !== undefined && !over)) {
                    shown = page.monitor.notice;
                }
            }
            Component.onCompleted: update()
            Connections {
                target: page.monitor
                function onUpdated() { notice.update(); }
                function onViewChanged() {
                    notice.still = page.monitor.held ? notice.height : 0;
                    notice.update();
                }
            }
            visible: shown.title !== undefined
            opacity: over ? 0.6 : 1
            clip: true
            Layout.fillWidth: true
            implicitHeight: still > 0 ? still : noticeRow.implicitHeight + 16
            radius: 12
            color: page.look.hotCard
            Accessible.role: Accessible.AlertMessage
            Accessible.name: (shown.title ?? "") + " " + (shown.text ?? "")
            RowLayout {
                id: noticeRow
                anchors { fill: parent; leftMargin: 14; rightMargin: 8; topMargin: 8; bottomMargin: 8 }
                spacing: 11
                Kirigami.Icon {
                    implicitWidth: 17
                    implicitHeight: 17
                    source: "speedometer-symbolic"
                    isMask: true
                    color: page.look.hot
                }
                Flow {
                    id: noticeText
                    Layout.fillWidth: true
                    spacing: 5
                    QQC2.Label {
                        width: Math.min(implicitWidth, noticeText.width)
                        text: notice.shown.title ?? ""
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        font.weight: Font.DemiBold
                    }
                    QQC2.Label {
                        width: Math.min(implicitWidth, noticeText.width)
                        text: notice.shown.text ?? ""
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                    }
                }
                QQC2.Button {
                    text: page.look.t("Show", "Mostra")
                    onClicked: page.monitor.showNotice(notice.shown.key)
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 14

            Card {
                look: page.look
                Layout.fillWidth: true
                Layout.fillHeight: true

                Row {
                    id: heads
                    anchors { top: parent.top; left: parent.left; right: parent.right; topMargin: 4; leftMargin: 10; rightMargin: 14 }
                    height: Math.max(50, page.look.textLine + page.look.smallLine + 8)
                    Head {
                        width: parent.width - page.shown.length * page.figureWidth
                        height: parent.height
                        column: -1
                        text: page.detailed ? page.look.t("PID and name", "PID e nome") : page.look.t("Name", "Nome")
                    }
                    Repeater {
                        model: page.columns
                        Head {
                            required property int index
                            required property string modelData
                            visible: page.shown.includes(index)
                            width: page.figureWidth
                            height: heads.height
                            column: index
                            text: modelData
                            total: page.monitor.totals[index] ?? ""
                        }
                    }
                }

                ListView {
                    id: list
                    anchors { top: heads.bottom; left: parent.left; right: parent.right; bottom: parent.bottom; leftMargin: 10; rightMargin: 14; bottomMargin: 8 }
                    clip: true
                    model: page.monitor.rows
                    reuseItems: true
                    activeFocusOnTab: true
                    keyNavigationEnabled: true
                    highlightFollowsCurrentItem: false
                    boundsBehavior: Flickable.StopAtBounds
                    currentIndex: -1
                    Accessible.role: Accessible.Table
                    Accessible.name: page.look.t("Processes", "Processi")
                    QQC2.ScrollBar.vertical: QQC2.ScrollBar {
                        id: bar
                        onPressedChanged: list.following = false
                        parent: list.parent
                        anchors { top: list.top; right: parent.right; rightMargin: 2; bottom: list.bottom }
                    }

                    // An update moves the rows, and the view would go with one of them: it stays where it is, or with
                    // what is chosen until somebody scrolls.
                    property bool following
                    property real place
                    onMovementStarted: following = false
                    onCurrentIndexChanged: if (hover.hovered) following = false
                    WheelHandler {
                        blocking: false
                        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                        onWheel: event => {
                            list.following = false;
                            event.accepted = false;
                        }
                    }
                    Connections {
                        target: page.monitor.rows
                        function onAboutToUpdate() {
                            list.place = list.contentY - list.originY;
                        }
                        function onUpdated() {
                            if (list.moving || bar.pressed) {
                                return;
                            }
                            list.forceLayout();
                            list.contentY = list.originY + Math.max(0, Math.min(list.place, list.contentHeight - list.height));
                            if (list.following) {
                                list.positionViewAtIndex(page.monitor.rows.indexOf(page.monitor.chosen), ListView.Contain);
                            }
                        }
                    }

                    // While the pointer is over the rows, or a row is being reached with the keys, nothing moves.
                    HoverHandler { id: hover }
                    Binding {
                        target: page.monitor
                        property: "held"
                        value: page.visible && (hover.hovered || keys.running || menu.visible)
                    }
                    Timer { id: keys; interval: 6000 }

                    function step() {
                        following = false;
                        keys.restart();
                        positionViewAtIndex(currentIndex, ListView.Contain);
                        page.choose(currentIndex);
                    }
                    Keys.onPressed: event => {
                        const item = currentItem;
                        switch (event.key) {
                        case Qt.Key_Up:
                            decrementCurrentIndex();
                            step();
                            break;
                        case Qt.Key_Down:
                            incrementCurrentIndex();
                            step();
                            break;
                        case Qt.Key_PageUp:
                            currentIndex = Math.max(0, currentIndex - 10);
                            step();
                            break;
                        case Qt.Key_PageDown:
                            currentIndex = Math.min(count - 1, currentIndex + 10);
                            step();
                            break;
                        case Qt.Key_Home:
                            currentIndex = 0;
                            step();
                            break;
                        case Qt.Key_End:
                            currentIndex = count - 1;
                            step();
                            break;
                        case Qt.Key_Right:
                            if (item?.expandable && !item.expanded) {
                                page.monitor.toggle(item.key);
                            }
                            break;
                        case Qt.Key_Left:
                            if (item?.expandable && item.expanded) {
                                page.monitor.toggle(item.key);
                            } else if (item?.indented) {
                                currentIndex = page.monitor.rows.indexOf(item.owner);
                                step();
                            }
                            break;
                        case Qt.Key_Return:
                        case Qt.Key_Enter:
                        case Qt.Key_Space:
                            if (item?.expandable) {
                                page.monitor.toggle(item.key);
                            }
                            break;
                        case Qt.Key_Menu:
                            page.openMenu(item, 60, item?.height ?? 0);
                            break;
                        case Qt.Key_F10:
                            if (!(event.modifiers & Qt.ShiftModifier)) {
                                return;
                            }
                            page.openMenu(item, 60, item?.height ?? 0);
                            break;
                        default:
                            return;
                        }
                        event.accepted = true;
                    }

                    delegate: Item {
                        id: row
                        required property int index
                        required property string key
                        required property string owner
                        required property int kind // 0 a group, 1 an app, 2 a process
                        required property string name
                        required property string note
                        required property string pid
                        required property string iconName
                        required property bool indented
                        required property bool expandable
                        required property bool expanded
                        required property bool gone
                        required property string cpuText
                        required property real cpuHeat
                        required property string memoryText
                        required property real memoryHeat
                        required property string diskText
                        required property real diskHeat
                        required property string networkText
                        required property real networkHeat
                        required property string gpuText
                        required property real gpuHeat
                        // (a row used again for another process can believe that the pointer is still on it)
                        readonly property bool hovered: area.containsMouse && hover.hovered
                        ListView.onPooled: area.hoverEnabled = false
                        ListView.onReused: area.hoverEnabled = true
                        readonly property bool chosen: kind !== 0 && key === page.monitor.chosen

                        width: ListView.view.width
                        height: kind === 0 ? Math.max(36, page.look.textLine + 8) : indented ? Math.max(31, page.look.textLine + 6)
                            : page.monitor.detailed ? Math.max(34, page.look.textLine + 8) : Math.max(40, page.look.textLine + 12)
                        opacity: gone ? 0.5 : 1

                        Accessible.role: Accessible.Row
                        Accessible.name: name + ", " + (pid ? "PID " + pid + ", " : "") + note + (gone ? "" : ", CPU " + cpuText + ", " + page.columns[1] + " " + memoryText)
                        Accessible.selected: chosen

                        Rectangle {
                            anchors.fill: parent
                            radius: 10
                            color: row.chosen ? page.look.chosen : row.hovered && row.kind !== 0 ? Qt.alpha(page.look.accent, 0.06) : "transparent"
                            border.width: list.activeFocus && row.ListView.isCurrentItem ? 2 : 0
                            border.color: page.look.ring
                        }
                        MouseArea {
                            id: area
                            anchors.fill: parent
                            hoverEnabled: true
                            acceptedButtons: Qt.LeftButton | Qt.RightButton
                            // (at the press, as every menu here)
                            onPressed: mouse => {
                                if (mouse.button === Qt.RightButton) {
                                    page.openMenu(row, mouse.x, mouse.y);
                                }
                            }
                            onClicked: mouse => {
                                if (mouse.button === Qt.RightButton) {
                                    return;
                                }
                                list.currentIndex = row.index;
                                list.forceActiveFocus(Qt.MouseFocusReason);
                                if (row.kind === 0 || (row.expandable && mouse.x < 36)) {
                                    page.monitor.toggle(row.key);
                                } else {
                                    page.choose(row.index);
                                }
                            }
                            onDoubleClicked: mouse => { if (mouse.button === Qt.LeftButton && row.kind === 1 && row.expandable) page.monitor.toggle(row.key); }
                        }

                        Shape {
                            x: 10
                            anchors.verticalCenter: parent.verticalCenter
                            width: 12
                            height: 12
                            visible: row.expandable
                            rotation: row.expanded ? 90 : 0
                            preferredRendererType: Shape.CurveRenderer
                            ShapePath {
                                strokeColor: page.look.text
                                strokeWidth: 1.6
                                fillColor: "transparent"
                                capStyle: ShapePath.RoundCap
                                joinStyle: ShapePath.RoundJoin
                                startX: 4
                                startY: 2
                                PathLine { x: 8; y: 6 }
                                PathLine { x: 4; y: 10 }
                            }
                        }
                        Kirigami.Icon {
                            id: appIcon
                            x: page.monitor.detailed ? 8 : 36
                            anchors.verticalCenter: parent.verticalCenter
                            width: 24
                            height: 24
                            visible: row.iconName !== ""
                            source: row.iconName
                            fallback: "application-x-executable"
                        }
                        // (in a place of its own: it is what this list is for)
                        QQC2.Label {
                            id: pidLabel
                            anchors { left: appIcon.right; leftMargin: 8; verticalCenter: parent.verticalCenter }
                            width: Math.round(58 * page.look.grow)
                            visible: row.pid !== ""
                            text: row.pid
                            color: page.look.hint
                            font.features: { "tnum": 1 }
                        }
                        Item {
                            id: names
                            anchors { left: parent.left; leftMargin: row.kind === 0 ? 36 : appIcon.x + 34 + (row.pid ? pidLabel.width + 8 : 0); right: row.kind === 0 && row.expanded ? parent.right : figures.left; rightMargin: 8; top: parent.top; bottom: parent.bottom }
                            QQC2.Label {
                                id: nameLabel
                                anchors.verticalCenter: parent.verticalCenter
                                width: Math.min(implicitWidth, parent.width)
                                text: row.name
                                textFormat: Text.PlainText
                                elide: Text.ElideRight
                                font.weight: row.kind === 0 ? Font.DemiBold : row.kind === 1 ? Font.Medium : Font.Normal
                            }
                            QQC2.Label {
                                anchors { left: nameLabel.right; leftMargin: 9; right: parent.right; verticalCenter: parent.verticalCenter }
                                visible: width > 60 || width >= implicitWidth
                                text: row.note
                                textFormat: Text.PlainText
                                elide: Text.ElideRight
                                color: page.look.hint
                                font: Kirigami.Theme.smallFont
                                id: noteLabel
                            }
                        }
                        QQC2.ToolTip.text: row.name + (row.note ? " – " + row.note : "")
                        QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                        QQC2.ToolTip.visible: row.hovered && area.mouseX < figures.x && (nameLabel.truncated || noteLabel.truncated || (!noteLabel.visible && row.note !== ""))
                        Row {
                            id: figures
                            anchors { right: parent.right; top: parent.top; bottom: parent.bottom }
                            Figure { text: row.cpuText; heat: row.cpuHeat }
                            Figure { visible: page.shown.includes(1); text: row.memoryText; heat: row.memoryHeat; memory: true }
                            Figure { visible: page.shown.includes(2); text: row.diskText; heat: row.diskHeat }
                            Figure { visible: page.shown.includes(3); text: row.networkText; heat: row.networkHeat }
                            Figure { visible: page.shown.includes(4); text: row.gpuText; heat: row.gpuHeat }
                        }
                    }

                    Kirigami.PlaceholderMessage {
                        anchors.centerIn: parent
                        width: parent.width - 80
                        visible: list.count === 0
                        text: page.look.t("Nothing found", "Non ho trovato nulla")
                        explanation: page.look.t("Nothing running is called “%1”.", "Niente di aperto si chiama «%1».").arg(page.monitor.query)
                    }
                }
            }

            SidePanel {
                visible: !page.narrow || !page.folded
                onDone: list.forceActiveFocus()
                monitor: page.monitor
                look: page.look
                Layout.fillHeight: true
                Layout.preferredWidth: page.narrow ? Math.max(244, Math.min(244 * page.look.grow, page.width * 0.34)) : 262 * page.look.grow
            }
        }
    }
}
