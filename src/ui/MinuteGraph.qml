/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// A figure over the last minute. The newest value is at the right edge; a minute that has just begun starts from
// the right, so that nothing is drawn where nothing was measured.

import QtQuick
import QtQuick.Shapes

Item {
    id: graph

    property var values: []
    property var under: [] // what this one stands on: it is coloured only from there up
    property real peak: 100 // the value at the upper edge
    property color color: "steelblue"
    property color line: "#30808080"
    property int lines: 3
    property int columns: 0 // the parts the minute is divided into by upright lines
    property real thickness: 1.8
    property bool filled: true
    property bool dashed
    readonly property int length: 28 // (values in a minute, History::Length)

    readonly property var points: place(values)
    readonly property var ground: under.length > 0 ? place(under.slice(-values.length)) : []
    function place(values) {
        const list = [];
        const count = values.length;
        const inset = thickness / 2;
        for (let i = 0; i < count; ++i) {
            const x = width * (length - count + i) / (length - 1);
            const share = Math.max(0, Math.min(1, values[i] / peak));
            list.push(Qt.point(x, height - inset - share * (height - 2 * inset)));
        }
        return list;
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
    Shape {
        anchors.fill: parent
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
