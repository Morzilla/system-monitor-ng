/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// The card under the side bar as Breeze NG paints it under every side bar (flat, raised or veiled, against the
// window's edges or not, at the opacity that was chosen): asked of the style itself, which leaves itself on the
// application. With another style there is none, and the page paints its own.
#pragma once

#include <QColor>
#include <QQuickPaintedItem>
#include <QTimer>
#include <qqmlintegration.h>

class SideCard : public QQuickPaintedItem
{
    Q_OBJECT
    QML_ELEMENT
    /** the style paints the card */
    Q_PROPERTY(bool styled READ styled NOTIFY styledChanged)
    /** the entry one is on: from the accent to the second colour across it, as in every side bar of Breeze NG and in
        Dolphin NG's places (only where the style paints the card) */
    Q_PROPERTY(QColor chosen READ chosen NOTIFY coloursChanged)
    Q_PROPERTY(QColor chosenEnd READ chosenEnd NOTIFY coloursChanged)
    Q_PROPERTY(QColor chosenText READ chosenText NOTIFY coloursChanged)

public:
    explicit SideCard(QQuickItem *parent = nullptr);

    bool styled() const;
    QColor chosen() const;
    QColor chosenEnd() const;
    QColor chosenText() const;
    void paint(QPainter *painter) override;
    bool eventFilter(QObject *object, QEvent *event) override;

Q_SIGNALS:
    void styledChanged();
    void coloursChanged();

private Q_SLOTS:
    void look();

private:
    void readColours();

    QTimer m_later;
    QColor m_chosen, m_chosenEnd, m_chosenText;
    bool m_styled = false;
};
