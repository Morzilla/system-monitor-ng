/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
import QtQuick

Rectangle {
    required property Look look
    radius: 14
    color: look.card
    border.color: look.cardEdge
    border.width: 1
}
