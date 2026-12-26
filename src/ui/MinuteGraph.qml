/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// A figure over the last minute. The newest value is at the right edge; a minute that has just begun starts from
// the right, so that nothing is drawn where nothing was measured.

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Shapes
import org.kde.kirigami as Kirigami

Item {
    id: graph

    property var values: []
    property var under: [] // what this one stands on: it is coloured only from there up
    property real peak: 100 // the value at the upper edge
    property color color: "steelblue"
    property color line: "#30808080"
    property int lines: 3
    property int columns: 0 // the parts the minute is divided into by upright lines
    // what the level lines are worth, from the top: written at the left of the graph, where the page leaves scaleWidth free
    property var scale: []
    property color scaleColor: "gray"
    readonly property real scaleWidth: scale.length > 0 ? Math.ceil(Math.max(...scale.map(text => metrics.advanceWidth(text)))) + 7 : 0
    property real thickness: 1.8
    property bool filled: true
    property bool dashed
    property int length: 28 // (values in a minute: History::Length, or Machine.length for the machine's own)

    // The graph flows: the newest value comes in from the right edge while this goes from 1 to 0. Only the picture is
    // moved then, the lines are not made again; the oldest value stands outside at the left, for the gap there.
    property bool flowing: false
    property real slide: 0
    // It moves by as much as this at a time, a whole pixel of the screen or a few: less than one cannot be seen, and
    // costs a new picture of the whole window, with the compositor's blur behind it. Counted from the first value that
    // came, so that a line keeps its shades as it goes from one value to the next.
    property real stride: 1
    property int came: 0
    readonly property real step: width / Math.max(1, length - (flowing ? 2 : 1))
    readonly property real shift: flowing ? step * came - Math.round(step * (came - slide) / stride) * stride : 0

    readonly property var points: place(values)
    readonly property var ground: under.length > 0 ? place(under.slice(-values.length)) : []
    function place(values) {
        const list = [];
        const count = values.length;
        const inset = thickness / 2;
        for (let i = 0; i < count; ++i) {
            const x = width - step * (count - 1 - i);
            const share = Math.max(0, Math.min(1, values[i] / peak));
            list.push(Qt.point(x, height - inset - share * (height - 2 * inset)));
        }
        return list;
    }

    FontMetrics { id: metrics; font: Kirigami.Theme.smallFont }
    Repeater {
        model: graph.scale
        QQC2.Label {
            required property int index
            required property string modelData
            readonly property real apart: (graph.height - 1) / (graph.scale.length - 1)
            readonly property real room: metrics.height * 1.4 // (the two ends stand inside the graph, nearer to the next)
            // (all of them, every second one or the two ends, by the height there is)
            readonly property int every: apart >= room ? 1 : apart * 2 >= room ? 2 : graph.scale.length - 1
            visible: index % every === 0 && (index === 0 || graph.height >= 2 * metrics.height)
            x: -7 - width
            y: Math.round(Math.max(0, Math.min(graph.height - height, apart * index - height / 2)))
            text: modelData
            color: graph.scaleColor
            font: metrics.font
            Accessible.ignored: true
        }
    }
    Repeater {
        model: graph.lines
        Rectangle {
            required property int index
            width: graph.width
            height: 1
            y: Math.round((graph.height - 1) * index / (graph.lines - 1))
            color: graph.line
        }
    }
    Repeater {
        model: Math.max(0, graph.columns - 1)
        Rectangle {
            required property int index
            width: 1
            height: graph.height
            x: Math.round((graph.width - 1) * (index + 1) / graph.columns)
            color: graph.line
        }
    }
    Item {
        anchors.fill: parent
        clip: graph.flowing
        Shape {
            width: parent.width
            height: parent.height
            x: graph.shift
            visible: graph.points.length > 1
            preferredRendererType: Shape.CurveRenderer
            ShapePath {
                strokeColor: "transparent"
                strokeWidth: -1
                fillColor: graph.filled ? Qt.alpha(graph.color, 0.18) : "transparent"
                PathPolyline {
                    path: graph.ground.length > 1 && graph.points.length > 1 ? graph.points.concat(graph.ground.slice().reverse(), [graph.points[0]])
                        : graph.points.length > 1 ? [Qt.point(graph.points[0].x, graph.height)].concat(graph.points, [Qt.point(graph.width, graph.height), Qt.point(graph.points[0].x, graph.height)]) : []
                }
            }
            ShapePath {
                strokeColor: graph.color
                strokeWidth: graph.thickness
                fillColor: "transparent"
                strokeStyle: graph.dashed ? ShapePath.DashLine : ShapePath.SolidLine
                dashPattern: [3, 2]
                joinStyle: ShapePath.RoundJoin
                PathPolyline { path: graph.points }
            }
        }
    }
}
