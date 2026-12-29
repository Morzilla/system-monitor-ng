/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// The colours of the NG glass, and the texts in Italian or English: one of these in every page.

import QtQuick
import org.kde.kirigami as Kirigami

Item {
    id: look
    // (of no size, but not hidden: Kirigami gives a hidden item no colours)
    width: 0
    height: 0

    readonly property bool italian: Qt.locale().name.startsWith("it")
    function t(en, it) {
        return italian ? it : en;
    }

    // How much larger the texts are than the 10 points this was drawn with (never less than 1). Widths that hold a text
    // are multiplied by it, and a window counts as narrow sooner; heights come from the lines themselves.
    readonly property real grow: Math.max(1, Kirigami.Theme.defaultFont.pointSize / 10)
    readonly property real textLine: textMetrics.height
    readonly property real smallLine: smallMetrics.height
    FontMetrics { id: textMetrics; font: Kirigami.Theme.defaultFont }
    FontMetrics { id: smallMetrics; font: Kirigami.Theme.smallFont }

    // (the glass gives its windows a background with no alpha: here it is the colour that counts)
    readonly property color base: Qt.rgba(Kirigami.Theme.backgroundColor.r, Kirigami.Theme.backgroundColor.g, Kirigami.Theme.backgroundColor.b, 1)
    readonly property bool dark: Kirigami.ColorUtils.brightnessForColor(base) === Kirigami.ColorUtils.Dark
    // a card of the glass and the frost of a control on it: one step less see-through each
    readonly property color card: dark ? Qt.rgba(1, 1, 1, 0.07) : Qt.rgba(1, 1, 1, 0.34)
    readonly property color cardEdge: dark ? Qt.rgba(1, 1, 1, 0.10) : Qt.rgba(1, 1, 1, 0.55)
    readonly property color control: dark ? Qt.rgba(1, 1, 1, 0.10) : Qt.rgba(1, 1, 1, 0.42)
    readonly property color line: dark ? Qt.rgba(1, 1, 1, 0.10) : Qt.rgba(0.16, 0.31, 0.51, 0.13)

    readonly property color text: Kirigami.Theme.textColor
    // What a text or a mark must stand out from at its worst: a control on a card, or in the light a chosen thing. (The
    // glass adds the window's lights and what is behind it, which cannot be known: hence more than the usual 4.5.)
    readonly property color worst: dark ? over(control, over(card, base)) : over(chosen, base)
    // quieter than the text, as far as it can still be read there
    readonly property color hint: {
        for (let part = 0.28; part > 0.02; part -= 0.03) {
            const mixed = Kirigami.ColorUtils.linearInterpolation(Kirigami.Theme.textColor, base, part);
            if (contrast(mixed, worst) >= (dark ? 6.4 : 8.4)) {
                return mixed;
            }
        }
        return Kirigami.Theme.textColor;
    }
    // (some light schemes choose with a hue so pale that a line or a button in it could not be seen)
    readonly property color accent: dark ? Kirigami.Theme.highlightColor : readable(Kirigami.Theme.highlightColor, base, 2.8)
    // the accent as a text: the same hue, lighter or darker until it can be read
    readonly property color accentText: readable(accent, worst, dark ? 5.5 : 6.5)
    // the same for a line, that needs less
    readonly property color accentLine: dark ? readable(accent, base, 4) : accent
    // the ring of what has the keyboard, and the edge of what is chosen
    readonly property color ring: readable(accent, dark ? over(chosen, worst) : worst, 3.4)
    // the accent as the ground of the one main button, dark enough for its white text
    readonly property color main: {
        let found = Qt.rgba(accent.r, accent.g, accent.b, 1);
        for (let light = accent.hslLightness; contrast(found, Qt.rgba(1, 1, 1, 1)) < 5 && light > 0.02; light -= 0.02) {
            found = Qt.hsla(Math.max(0, accent.hslHue), accent.hslSaturation, light, 1);
        }
        return found;
    }
    // the text of what is chosen, over the accent's tint: in the dark the accent on itself cannot be read
    readonly property color chosenText: dark ? text : accentText
    readonly property color chosen: Qt.alpha(accent, dark ? 0.24 : 0.17)

    // something heavy
    readonly property color hot: dark ? "#ffc58a" : "#854406"
    readonly property color hotCell: Qt.rgba(0.94, 0.59, 0.24, dark ? 0.26 : 0.30)
    readonly property color hotCard: Qt.rgba(0.94, 0.63, 0.27, dark ? 0.16 : 0.20)
    function heat(value) {
        return value < 0.02 ? "transparent" : Qt.rgba(0.27, 0.55, 0.82, 0.07 + value * 0.33);
    }

    // the colour that is seen where one lies on another
    function over(top, under) {
        return Qt.rgba(top.r * top.a + under.r * (1 - top.a), top.g * top.a + under.g * (1 - top.a), top.b * top.a + under.b * (1 - top.a), 1);
    }
    function readable(tint, ground, least) {
        let light = tint.hslLightness;
        let found = Qt.rgba(tint.r, tint.g, tint.b, 1);
        while (contrast(found, ground) < least && light > 0.02 && light < 0.98) {
            light += dark ? 0.02 : -0.02;
            found = Qt.hsla(Math.max(0, tint.hslHue), tint.hslSaturation, light, 1);
        }
        return found;
    }
    function channel(value) {
        return value <= 0.03928 ? value / 12.92 : Math.pow((value + 0.055) / 1.055, 2.4);
    }
    function contrast(a, b) {
        const x = 0.2126 * channel(a.r) + 0.7152 * channel(a.g) + 0.0722 * channel(a.b);
        const y = 0.2126 * channel(b.r) + 0.7152 * channel(b.g) + 0.0722 * channel(b.b);
        return (Math.max(x, y) + 0.05) / (Math.min(x, y) + 0.05);
    }
}
