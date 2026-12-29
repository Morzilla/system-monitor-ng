/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// The computer as a whole: one card for each part, and the chosen one in large with who uses it most and its
// details.

import QtCore
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Item {
    id: page
    objectName: "performancePage"

    required property Monitor monitor
    required property Look look
    readonly property Machine machine: monitor.machine
    readonly property var part: machine.current
    // (made anew at each reading: once here, and not once for each card and each core)
    readonly property var cards: machine.cards
    readonly property var cores: machine.cores
    readonly property bool byCore: part.id === "cpu" && machine.byCore
    readonly property bool byThread: machine.byThread && machine.twoThreads !== ""

    // (told apart also by who does not see colours well: the second line has dashes, the saving cores an E)
    readonly property color secondThread: look.dark ? "#e08bc4" : "#a8437f"
    readonly property color savingCore: look.dark ? "#43b195" : "#23806a"

    // the second line of a graph that has two
    readonly property color secondLine: ({
            memory: look.dark ? "#3fb0a6" : "#1f8a80",
            disk: look.dark ? "#e0a04a" : "#a86410",
            network: look.dark ? "#6aa8e8" : "#2f6db5"
        })[part.id] ?? secondThread
    readonly property var lines: part.lines ?? []
    readonly property bool tight: width < 850 * look.grow // shorter words, or they push the graph out of its card

    signal allProcesses
    signal save(url file)

    // The graphs flowing: one clock for all of them, stopped where nobody looks or animations are off. Each step is a new
    // picture of the whole window, and of the blur behind it: there is one only when the graph has a whole pixel to go,
    // and no more than some twenty a second. Those of the cards go less than a pixel for each value: they do not flow.
    readonly property bool flowing: page.machine.flowing && Kirigami.Units.longDuration > 0
    property real stride: 1
    property real slide: 0
    property int came: 0
    property double newest: 0 // (when the last value came)
    function flow() {
        const pace = page.machine.pace;
        const pixels = page.monitor.pixels;
        const slide = Math.max(0, 1 - (Date.now() - page.newest) / pace);
        const graph = page.byCore ? cells.itemAt(0)?.graph : whole; // (the cores' are all of one size)
        const run = (graph?.step ?? 0) * pixels; // (for each value)
        page.stride = Math.max(1, Math.round(pixels), Math.ceil(run / (pace / 50))) / pixels;
        page.slide = slide;
        // (a line that is flat all along looks the same when it moves)
        if (run <= 0 || page.machine.span * graph.height * pixels < 0.5) {
            return;
        }
        const steps = run / pixels / page.stride;
        const at = (page.came - slide) * steps;
        const next = (Math.floor(at + 0.5) + 0.5 - at) / steps * pace;
        if (next < slide * pace) {
            page.machine.callIn(Math.ceil(next) + 1);
        }
    }
    Connections {
        target: page.machine
        enabled: page.flowing && page.visible
        function onDrawn() {
            page.newest = Date.now();
            page.came += 1;
            page.flow();
        }
        function onCalled() {
            page.flow();
        }
    }
    // the page as it is now, before the dialog: then, one chooses where
    function takePicture(done) {
        // (with more cores than fit, all of them instead of the ones in sight)
        const what = page.byCore && coreGrid.height > coreView.height + 1 ? coreGrid : page;
        what.grabToImage(result => {
            monitor.takePicture(result.image, look.base);
            done?.();
        }, Qt.size(Math.round(what.width * Screen.devicePixelRatio), Math.round(what.height * Screen.devicePixelRatio)));
    }
    SaveDialog {
        id: saveDialog
        monitor: page.monitor
        look: page.look
        kind: page.look.t("Performance", "Prestazioni")
        suffix: "png"
        currentFolder: StandardPaths.writableLocation(StandardPaths.PicturesLocation)
        nameFilters: [page.look.t("Picture (*.png)", "Immagine (*.png)")]
        onChosen: file => page.save(file)
    }

    // what a line of the cores' graphs is
    component Mark: RowLayout {
        id: mark
        property color color
        property bool dashed
        property alias text: markText.text
        spacing: 6
        Row {
            spacing: 3
            Repeater {
                model: mark.dashed ? 2 : 1
                Rectangle { width: mark.dashed ? 6 : 15; height: 2; radius: 1; color: mark.color }
            }
        }
        QQC2.Label { id: markText; Layout.fillWidth: true; Layout.maximumWidth: Math.ceil(implicitWidth); color: page.look.hint; font: Kirigami.Theme.smallFont; elide: Text.ElideRight }
    }

    // one of those who use the most: in a narrow card its bar goes under the name, which needs the room
    component User: GridLayout {
        id: user
        property var data_: ({})
        property bool quiet
        readonly property bool narrow: width < 340 * page.look.grow
        Layout.fillWidth: true
        Layout.preferredHeight: Math.max(34, implicitHeight)
        columns: narrow ? 2 : 3
        columnSpacing: 12
        rowSpacing: 3
        RowLayout {
            Layout.row: 0
            Layout.column: 0
            Layout.fillWidth: user.narrow
            Layout.preferredWidth: user.narrow ? 0 : Math.min(190 * page.look.grow, user.width * 0.4) + 22 + spacing
            spacing: 8
            // (as in the list of the processes; what has none keeps its place, so that the names are in line)
            Kirigami.Icon {
                implicitWidth: 22
                implicitHeight: 22
                source: user.data_.icon ?? ""
                fallback: "application-x-executable"
                opacity: (user.data_.icon ?? "") !== "" ? 1 : 0
            }
            QQC2.Label {
                Layout.fillWidth: true
                text: user.data_.name ?? ""
                textFormat: Text.PlainText
                font.weight: Font.Medium
                elide: Text.ElideRight
                HoverHandler { id: userHover }
                QQC2.ToolTip.text: text
                QQC2.ToolTip.visible: truncated && userHover.hovered
                QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
            }
        }
        Rectangle {
            Layout.row: user.narrow ? 1 : 0
            Layout.column: user.narrow ? 0 : 1
            Layout.columnSpan: user.narrow ? 2 : 1
            Layout.fillWidth: true
            implicitHeight: user.narrow ? 6 : 8
            radius: 4
            color: page.look.line
            Rectangle {
                width: Math.max(parent.height, parent.width * (user.data_.share ?? 0))
                height: parent.height
                radius: 4
                color: user.quiet ? page.look.hint : page.part.color ?? "gray"
                opacity: user.quiet ? 0.6 : 1
            }
        }
        QQC2.Label {
            Layout.row: 0
            Layout.column: user.narrow ? 1 : 2
            Layout.preferredWidth: user.narrow ? -1 : 84 * page.look.grow
            horizontalAlignment: Text.AlignRight
            text: user.data_.text ?? ""
            font.features: { "tnum": 1 }
        }
    }

    Binding {
        target: page.machine
        property: "detailed"
        value: page.visible
    }

    Kirigami.PlaceholderMessage {
        anchors.centerIn: parent
        width: parent.width - 120
        visible: page.machine.silent
        icon.name: "speedometer"
        text: page.look.t("No figures", "Nessun dato")
        explanation: page.look.t("The service that measures the computer (ksystemstats) does not answer.", "Il servizio che misura il computer (ksystemstats) non risponde.")
    }

    RowLayout {
        anchors { fill: parent; leftMargin: 18; rightMargin: 18; topMargin: 8; bottomMargin: 18 }
        spacing: 16
        visible: !page.machine.silent

        ColumnLayout {
            Layout.preferredWidth: Math.max(252, Math.min(252 * page.look.grow, page.width * 0.34))
            Layout.maximumWidth: Layout.preferredWidth
            Layout.fillHeight: true
            spacing: 9
            RowLayout {
                Layout.fillWidth: true
                // (as high as the first row of the other page, so that it stays where it is)
                Layout.preferredHeight: Math.max(36, implicitHeight)
                Kirigami.Heading {
                    Layout.fillWidth: true
                    text: page.look.t("Performance", "Prestazioni")
                    level: 1
                    font.weight: Font.DemiBold
                    fontSizeMode: Text.HorizontalFit
                    minimumPointSize: 10
                    elide: Text.ElideRight
                }
                IconButton {
                    id: paceButton
                    look: page.look
                    text: page.look.t("Speed of the graphs", "Velocità dei grafici")
                    source: "chronometer"
                    open: paceMenu.visible
                    Accessible.role: Accessible.ButtonMenu
                    onClicked: paceMenu.visible ? paceMenu.close() : paceMenu.popup(paceButton, 0, height + 4)
                    QQC2.Menu {
                        id: paceMenu
                        Repeater {
                            model: [
                                { pace: 500, flowing: true, text: page.look.t("Real time: flows without pause", "In tempo reale: scorre senza pause") },
                                { pace: 500, text: page.look.t("Fast: twice a second", "Veloce: due volte al secondo") },
                                { pace: 1000, text: page.look.t("Normal: every second", "Normale: ogni secondo") },
                                { pace: 2000, text: page.look.t("Slow: every 2 seconds", "Lenta: ogni 2 secondi") }
                            ]
                            QQC2.MenuItem {
                                required property var modelData
                                text: modelData.text
                                checkable: true
                                autoExclusive: true
                                checked: page.machine.pace === modelData.pace && page.machine.flowing === (modelData.flowing ?? false)
                                onTriggered: {
                                    page.machine.flowing = modelData.flowing ?? false;
                                    page.machine.pace = modelData.pace;
                                }
                            }
                        }
                    }
                }
                IconButton {
                    look: page.look
                    text: page.look.t("Save a picture of the graphs…", "Salva un'immagine dei grafici…")
                    source: "camera-photo-symbolic"
                    onClicked: page.takePicture(() => saveDialog.ask())
                }
            }
            QQC2.ScrollView {
                id: cardView
                Layout.fillWidth: true
                Layout.fillHeight: true
                contentWidth: availableWidth
                rightPadding: QQC2.ScrollBar.vertical.visible ? 14 : 0
                background: null
                ColumnLayout {
                    width: cardView.availableWidth
                    spacing: 9
                    QQC2.Label {
                        visible: page.cards.length === 0
                        Layout.fillWidth: true
                        text: page.look.t("Measuring…", "Sto misurando…")
                        color: page.look.hint
                    }
                    Repeater {
                        // (by number and not by the list itself: a new list at each reading would make new cards each time)
                        model: page.cards.length
                        QQC2.AbstractButton {
                            id: card
                            required property int index
                            readonly property var data_: page.cards[index] ?? {}
                            readonly property bool current: page.machine.chosen === data_.id
                            Layout.fillWidth: true
                            implicitHeight: Math.max(data_.hardware ? 90 : 82, implicitContentHeight + topPadding + bottomPadding)
                            topPadding: 5
                            bottomPadding: 5
                            leftPadding: 13
                            rightPadding: 13
                            hoverEnabled: true
                            onClicked: page.machine.chosen = data_.id
                            onActiveFocusChanged: {
                                if (activeFocus) {
                                    const view = cardView.contentItem;
                                    view.contentY = Math.max(Math.min(view.contentY, y), y + height - view.height);
                                }
                            }
                            Accessible.role: Accessible.RadioButton
                            Accessible.checked: current
                            Accessible.name: (data_.name ?? "") + " " + (data_.now ?? "")
                            Accessible.description: data_.hardwareFull ?? ""
                            QQC2.ToolTip.text: data_.hardwareFull ?? ""
                            QQC2.ToolTip.visible: hovered && (data_.hardwareFull ?? "") !== ""
                            QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                            background: Rectangle {
                                radius: 14
                                color: card.current ? page.look.chosen : page.look.card
                                border.width: card.visualFocus ? 2 : 1
                                border.color: card.current || card.visualFocus ? page.look.ring : card.hovered ? Qt.alpha(page.look.accent, 0.45) : page.look.cardEdge
                            }
                            contentItem: RowLayout {
                                spacing: 12
                                Rectangle {
                                    implicitWidth: page.tight && page.look.grow > 1 ? 48 : 76
                                    implicitHeight: 42
                                    radius: 7
                                    color: "transparent"
                                    border.color: page.look.line
                                    MinuteGraph {
                                        anchors.fill: parent
                                        anchors.margins: 1
                                        lines: 0
                                        thickness: 1.6
                                        length: page.machine.length
                                        values: card.data_.values ?? []
                                        peak: card.data_.top ?? 100
                                        color: card.data_.color ?? "gray"
                                    }
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 0
                                    QQC2.Label { Layout.fillWidth: true; text: card.data_.name ?? ""; font.weight: Font.DemiBold; elide: Text.ElideRight }
                                    QQC2.Label { Layout.fillWidth: true; visible: text !== ""; text: card.data_.hardware ?? ""; textFormat: Text.PlainText; color: page.look.hint; font: Kirigami.Theme.smallFont; elide: Text.ElideRight }
                                    QQC2.Label { Layout.fillWidth: true; text: card.data_.now ?? ""; font.weight: Font.DemiBold; font.pointSize: Kirigami.Theme.defaultFont.pointSize * 1.2; elide: Text.ElideRight }
                                    QQC2.Label { Layout.fillWidth: true; text: card.data_.sub ?? ""; color: page.look.hint; font: Kirigami.Theme.smallFont; elide: Text.ElideRight }
                                }
                            }
                        }
                    }
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 14

            Card {
                look: page.look
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumHeight: 220
                ColumnLayout {
                    anchors { fill: parent; leftMargin: 20; rightMargin: 20; topMargin: 18; bottomMargin: 18 }
                    spacing: 12
                    GridLayout {
                        id: partHead
                        // (the ways to see it go on a line of their own where they have no room; asked of the parent, as this is never
                        // narrower than what is in it)
                        readonly property bool crowded: partTitle.implicitWidth + partNow.implicitWidth + 36 + (waysBox.visible ? waysBox.implicitWidth : rateBox.visible ? rateBox.implicitWidth : 0) > parent.width
                        Layout.fillWidth: true
                        columns: 4
                        columnSpacing: 12
                        rowSpacing: 8
                        Kirigami.Heading { id: partTitle; Layout.row: 0; Layout.column: 0; level: 2; text: page.part.title ?? ""; font.weight: Font.DemiBold; Layout.alignment: Qt.AlignBaseline }
                        QQC2.Label { Layout.row: 0; Layout.column: 1; Layout.fillWidth: true; Layout.alignment: Qt.AlignBaseline; text: page.part.model ?? ""; textFormat: Text.PlainText; color: page.look.hint; elide: Text.ElideRight; opacity: page.look.grow > 1 && truncated && width < 60 * page.look.grow ? 0 : 1 } // (not a lone "…": its card has it too)
                        Rectangle {
                            id: waysBox
                            visible: page.part.id === "cpu"
                            Layout.row: partHead.crowded ? 1 : 0
                            Layout.column: partHead.crowded ? 0 : 2
                            Layout.columnSpan: partHead.crowded ? 4 : 1
                            implicitWidth: ways.implicitWidth + 6
                            implicitHeight: ways.implicitHeight + 6
                            radius: 12
                            color: page.look.line
                            Row {
                                id: ways
                                anchors.centerIn: parent
                                spacing: 2
                                Segment { look: page.look; text: page.look.t("Whole", "Totale"); on: !page.machine.byCore; onClicked: page.machine.byCore = false }
                                Segment { look: page.look; text: page.look.t("By core", "Per core"); on: page.machine.byCore && !page.byThread; onClicked: { page.machine.byThread = false; page.machine.byCore = true } }
                                Segment { visible: page.machine.twoThreads !== ""; look: page.look; text: page.look.t("By thread", "Per thread"); on: page.machine.byCore && page.byThread; onClicked: { page.machine.byThread = true; page.machine.byCore = true } }
                            }
                        }
                        Rectangle {
                            id: rateBox
                            visible: page.part.rates ?? false
                            Layout.row: partHead.crowded ? 1 : 0
                            Layout.column: partHead.crowded ? 0 : 2
                            Layout.columnSpan: partHead.crowded ? 4 : 1
                            implicitWidth: rateWays.implicitWidth + 6
                            implicitHeight: rateWays.implicitHeight + 6
                            radius: 12
                            color: page.look.line
                            Row {
                                id: rateWays
                                anchors.centerIn: parent
                                spacing: 2
                                Segment { look: page.look; text: page.tight ? page.look.t("Two lines", "Due linee") : page.part.id === "network" ? page.look.t("In and out", "Ricezione e invio") : page.look.t("Reads and writes", "Letture e scritture"); on: page.machine.separate; onClicked: page.machine.separate = true }
                                Segment { look: page.look; text: page.look.t("Total", "Totale"); on: !page.machine.separate; onClicked: page.machine.separate = false }
                            }
                        }
                        QQC2.Label { id: partNow; Layout.row: 0; Layout.column: 3; Layout.alignment: Qt.AlignBaseline; text: page.part.now ?? ""; font.pointSize: Kirigami.Theme.defaultFont.pointSize * (page.tight && page.look.grow > 1 ? 1.8 : 2.4); font.weight: Font.DemiBold }
                    }
                    // a graph for each of the processor's cores, with a line for each thing it can do at a time
                    KeyScrollView {
                        id: coreView
                        look: page.look
                        visible: page.byCore
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        implicitHeight: 0 // (what is in it takes its height from this)
                        contentWidth: availableWidth
                        contentHeight: coreGrid.height
                        GridLayout {
                            id: coreGrid
                            readonly property int count: page.cores.length
                            function leastHeight(rows) {
                                return rows * Math.max(48, page.look.smallLine + 28) + (rows - 1) * rowSpacing;
                            }
                            // (two figures stand beside the name)
                            readonly property real leastWidth: (page.look.grow > 1 && !page.byThread && page.machine.twoThreads !== "" ? 100 : 84) * page.look.grow
                            // as near as can be to cells twice as wide as high (of the whole view: its bars come by this)
                            readonly property int across: {
                                let best = 2;
                                let least = Infinity;
                                for (let n = 2; n <= Math.max(2, Math.floor(coreView.width / leastWidth)); ++n) {
                                    const high = coreView.height / Math.ceil(count / n);
                                    const off = Math.abs(Math.log(coreView.width / n / Math.max(1, high) / 2)) + (count % n ? 0.4 : 0) + (coreView.height < leastHeight(Math.ceil(count / n)) ? 1 : 0); // (rather than having to scroll)
                                    if (off < least) {
                                        least = off;
                                        best = n;
                                    }
                                }
                                return Math.min(best, Math.max(1, count));
                            }
                            width: coreView.availableWidth
                            height: Math.max(coreView.height, leastHeight(Math.ceil(count / across)))
                            columns: across
                            columnSpacing: 10
                            rowSpacing: 8
                            uniformCellWidths: true
                            uniformCellHeights: true
                            Repeater {
                                id: cells
                                model: coreGrid.count
                                Rectangle {
                                    id: coreCell
                                    readonly property MinuteGraph graph: threadGraphs.count > 0 ? threadGraphs.itemAt(0) : null
                                    required property int index
                                    readonly property var data_: page.cores[index] ?? {}
                                    readonly property var threads: data_.threads ?? []
                                    readonly property int thread: data_.thread ?? 0 // (0: all of them here)
                                    readonly property bool roomy: height >= coreName.height * 4.4 // (for the scale)
                                    readonly property string label: {
                                        const name = data_.name ?? "";
                                        const brief = name.replace("Core ", "");
                                        return width < 150 * page.look.grow ? (thread > 0 ? brief + " · " + thread : brief) : thread > 0 ? name + ", thread " + thread : name;
                                    }
                                    Layout.fillWidth: true
                                    Layout.fillHeight: true
                                    radius: 9
                                    color: "transparent"
                                    border.color: page.look.line
                                    Accessible.role: Accessible.Graphic
                                    Accessible.name: (data_.name ?? "") + (thread > 0 ? ", thread " + thread : "") + " " + threads.map(thread => thread.now).join(", ")
                                    Repeater {
                                        id: threadGraphs
                                        // (the second one last, over the first)
                                        model: coreCell.threads.length
                                        MinuteGraph {
                                            required property int index
                                            anchors { fill: parent; margins: 1; topMargin: coreName.height + 6; leftMargin: coreCell.roomy ? coreScale.scaleWidth + 6 : 0 }
                                            scale: index > 0 || !coreCell.roomy ? [] : coreScale.scale
                                            scaleColor: page.look.hint
                                            lines: index > 0 ? 0 : 3 // (one grid for the two threads)
                                            columns: index > 0 ? 0 : 4
                                            line: page.look.line
                                            thickness: 1.7
                                            length: page.machine.length
                                            flowing: page.flowing
                                            slide: page.slide
                                            stride: page.stride
                                            came: page.came
                                            values: coreCell.threads[index]?.values ?? []
                                            color: index > 0 || coreCell.thread > 1 ? page.secondThread : coreCell.data_.saving ? page.savingCore : page.part.color ?? "gray"
                                            filled: index === 0
                                            dashed: index > 0
                                        }
                                    }
                                    MinuteGraph { id: coreScale; visible: false; scale: ["100%", "50%", "0%"] } // (for its width, the same for both)
                                    QQC2.Label { id: coreName; x: 9; y: 4; text: coreCell.label; color: page.look.hint; font: Kirigami.Theme.smallFont }
                                    QQC2.Label {
                                        anchors { right: parent.right; rightMargin: 9; top: parent.top; topMargin: 4 }
                                        text: coreCell.threads.map(thread => thread.now).join(" · ")
                                        color: coreCell.threads.some(thread => thread.value >= 90) ? page.look.hot : page.look.text
                                        font { family: Kirigami.Theme.smallFont.family; pointSize: Kirigami.Theme.smallFont.pointSize; weight: Font.DemiBold; features: ({ "tnum": 1 }) }
                                    }
                                }
                            }
                        }
                    }
                    MinuteGraph {
                        id: whole
                        objectName: "wholeGraph"
                        visible: !page.byCore
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.leftMargin: scaleWidth
                        scale: page.part.scale ?? []
                        scaleColor: page.look.hint
                        lines: 5
                        columns: 4
                        thickness: 2.2
                        length: page.machine.length
                        flowing: page.flowing
                        slide: page.slide
                        stride: page.stride
                        came: page.came
                        line: page.look.line
                        values: (page.lines.length > 0 ? page.lines[0].values : page.part.values) ?? []
                        peak: page.part.top ?? 100
                        color: page.part.color ?? "gray"
                        Accessible.role: Accessible.Graphic
                        Accessible.name: [page.look.t("Use over the last minute", "Uso nell'ultimo minuto")].concat(page.lines.map(line => line.name + " " + line.now)).join(", ")
                        // The second one over it: of the memory on top of the first, as together they are what is not free.
                        MinuteGraph {
                            anchors.fill: parent
                            visible: page.lines.length > 1
                            lines: 0
                            thickness: 2.2
                            length: page.machine.length
                            flowing: page.flowing
                            slide: page.slide
                            stride: page.stride
                            came: page.came
                            values: page.lines[1]?.values ?? []
                            under: page.part.id === "memory" ? page.lines[0]?.values ?? [] : []
                            peak: whole.peak
                            color: page.secondLine
                            dashed: true
                        }
                    }
                    GridLayout {
                        id: legend
                        // (what the lines are goes under the times where there is no room between them)
                        readonly property bool crowded: ago.implicitWidth + marks.implicitWidth + untilNow.implicitWidth + 56 > parent.width - Layout.leftMargin
                        Layout.fillWidth: true
                        Layout.leftMargin: page.byCore || page.tight ? 0 : whole.scaleWidth
                        columns: 5
                        columnSpacing: 14
                        rowSpacing: 2
                        QQC2.Label { id: ago; Layout.row: 0; Layout.column: 0; text: page.tight ? page.look.t("60 s ago", "60 s fa") : page.look.t("60 seconds ago", "60 secondi fa"); color: page.look.hint; font: Kirigami.Theme.smallFont }
                        Item { Layout.row: 0; Layout.column: 1; Layout.fillWidth: true }
                        RowLayout {
                            id: marks
                            Layout.row: legend.crowded ? 1 : 0
                            Layout.column: legend.crowded ? 0 : 2
                            Layout.columnSpan: legend.crowded ? 5 : 1
                            Layout.alignment: Qt.AlignHCenter
                            spacing: 14
                            Mark {
                                visible: page.byCore && page.machine.twoKinds
                                color: page.part.color ?? "gray"
                                text: page.look.t("P: fast", "P: veloci")
                            }
                            Mark {
                                visible: page.byCore && page.machine.twoKinds
                                color: page.savingCore
                                text: page.look.t("E: saving", "E: a risparmio")
                            }
                            Mark {
                                visible: page.byCore && !page.machine.twoKinds && page.machine.twoThreads !== ""
                                color: page.part.color ?? "gray"
                                text: page.look.t("1st thread", "1° thread")
                            }
                            Mark {
                                visible: page.byCore && page.machine.twoThreads !== ""
                                color: page.secondThread
                                dashed: !page.byThread
                                text: page.look.t("2nd thread (%1)", "2° thread (%1)").arg(page.machine.twoThreads)
                            }
                            Repeater {
                                model: page.byCore ? 0 : page.lines.length
                                Mark {
                                    required property int index
                                    color: index > 0 ? page.secondLine : page.part.color ?? "gray"
                                    dashed: index > 0
                                    text: (page.lines[index]?.name ?? "") + " " + (page.lines[index]?.now ?? "")
                                }
                            }
                        }
                        Item { Layout.row: 0; Layout.column: 3; Layout.fillWidth: true }
                        QQC2.Label { id: untilNow; Layout.row: 0; Layout.column: 4; text: page.look.t("now", "adesso"); color: page.look.hint; font: Kirigami.Theme.smallFont }
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: false
                // (always the same with the same texts, or the graph above would jump; what has no room in them scrolls)
                Layout.preferredHeight: page.look.grow > 1 ? Math.min(236 * page.look.grow, (page.height - 40) * 0.42) : 236
                spacing: 14
                Card {
                    look: page.look
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.preferredWidth: 5
                    ColumnLayout {
                        anchors { fill: parent; leftMargin: 20; rightMargin: 20; topMargin: 14; bottomMargin: 14 }
                        spacing: 6
                        RowLayout {
                            Layout.fillWidth: true
                            Kirigami.Heading { id: usersTitle; Layout.fillWidth: true; level: 3; text: page.look.grow > 1 && usersWords.width + allTop.implicitWidth + 16 > parent.width ? page.look.t("Top apps", "In testa") : usersWords.text; font.weight: Font.DemiBold; elide: Text.ElideRight }
                            TextMetrics { id: usersWords; font: usersTitle.font; text: page.look.t("Who uses the most", "Chi ne usa di più") }
                            TextMetrics { id: allWords; font: Kirigami.Theme.defaultFont; text: page.look.t("All processes", "Tutti i processi") }
                            Kirigami.LinkButton { id: allTop; text: page.look.grow > 1 && usersWords.width + allWords.width + 16 > parent.width ? page.look.t("All", "Tutti") : allWords.text; Accessible.name: allWords.text; color: page.look.accentText; onClicked: page.allProcesses() }
                        }
                        KeyScrollView {
                            id: userView
                            look: page.look
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            contentWidth: availableWidth
                            contentHeight: users.height
                            rightPadding: QQC2.ScrollBar.vertical.visible ? 14 : 0
                            ColumnLayout {
                                id: users
                                width: userView.availableWidth
                                // (the rows come a little nearer before anything has to scroll, unless the texts are large)
                                height: page.look.grow > 1 ? implicitHeight : Math.min(implicitHeight, userView.availableHeight - 6)
                                spacing: 6
                                Repeater {
                                    model: page.monitor.top.length
                                    User {
                                        required property int index
                                        data_: page.monitor.top[index] ?? {}
                                    }
                                }
                                User {
                                    visible: page.monitor.rest.text !== undefined
                                    data_: ({ name: page.look.t("The rest", "Il resto"), text: page.monitor.rest.text ?? "", share: page.monitor.rest.share ?? 0 })
                                    quiet: true
                                }
                                QQC2.Label {
                                    visible: page.monitor.rest.why !== undefined
                                    Layout.fillWidth: true
                                    Layout.topMargin: -4
                                    text: page.monitor.rest.why ?? ""
                                    color: page.look.hint
                                    font: Kirigami.Theme.smallFont
                                    wrapMode: Text.Wrap
                                    maximumLineCount: page.look.grow > 1 ? 6 : 2
                                    elide: Text.ElideRight
                                }
                                QQC2.Label {
                                    visible: page.monitor.top.length === 0 && page.monitor.rest.text === undefined
                                    Layout.fillWidth: true
                                    wrapMode: Text.Wrap
                                    color: page.look.hint
                                    readonly property bool told: (page.part.id !== "network" || page.monitor.available[3]) && (!(page.part.id ?? "").startsWith("gpu") || page.monitor.available[4])
                                    text: page.monitor.totals[0] === "…" || !page.part.ready ? page.look.t("Measuring…", "Sto misurando…")
                                        : told ? page.look.t("Nobody right now.", "In questo momento nessuno.") : page.look.t("The system does not tell which app it is.", "Il sistema non dice quale app è.")
                                }
                            }
                        }
                    }
                }
                Card {
                    look: page.look
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.preferredWidth: 4
                    ColumnLayout {
                        anchors { fill: parent; leftMargin: 20; rightMargin: 20; topMargin: 14; bottomMargin: 14 }
                        spacing: 10
                        Kirigami.Heading { level: 3; text: page.look.t("In detail", "In dettaglio"); font.weight: Font.DemiBold }
                        KeyScrollView {
                            id: factView
                            look: page.look
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            contentWidth: availableWidth
                            contentHeight: facts.implicitHeight
                            rightPadding: QQC2.ScrollBar.vertical.visible ? 14 : 0
                            ColumnLayout {
                                id: facts
                                width: factView.availableWidth
                                spacing: 10
                                GridLayout {
                                    Layout.fillWidth: true
                                    columns: page.look.grow > 1 && width < 140 * page.look.grow ? 1 : 2
                                    columnSpacing: 16
                                    rowSpacing: 12
                                    uniformCellWidths: true
                                    Repeater {
                                        model: (page.part.facts ?? []).length
                                        ColumnLayout {
                                            id: fact
                                            required property int index
                                            readonly property var data_: (page.part.facts ?? [])[index] ?? {}
                                            Layout.fillWidth: true
                                            spacing: 0
                                            QQC2.Label { Layout.fillWidth: true; text: fact.data_.name ?? ""; color: page.look.hint; font: Kirigami.Theme.smallFont; wrapMode: Text.Wrap; maximumLineCount: 2; elide: Text.ElideRight }
                                            QQC2.Label { Layout.fillWidth: true; text: fact.data_.value ?? ""; font.weight: Font.DemiBold; font.pointSize: Kirigami.Theme.defaultFont.pointSize * (fact.width < 110 * page.look.grow ? 1 : 1.15); wrapMode: Text.Wrap; maximumLineCount: 2; elide: Text.ElideRight }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
