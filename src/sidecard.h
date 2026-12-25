/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// The card under the side bar as Breeze NG paints it under every side bar (flat, raised or veiled, against the
// window's edges or not, at the opacity that was chosen): asked of the style itself, which leaves itself on the
// application. With another style there is none, and the page paints its own.
#pragma once

#include <QQuickPaintedItem>
#include <QTimer>
#include <qqmlintegration.h>

class SideCard : public QQuickPaintedItem
{
    Q_OBJECT
    QML_ELEMENT
    /** the style paints the card */
    Q_PROPERTY(bool styled READ styled NOTIFY styledChanged)

public:
    explicit SideCard(QQuickItem *parent = nullptr);

    bool styled() const;
    void paint(QPainter *painter) override;
    bool eventFilter(QObject *object, QEvent *event) override;

Q_SIGNALS:
    void styledChanged();

private Q_SLOTS:
    void look();

private:
    QTimer m_later;
    bool m_styled = false;
};
