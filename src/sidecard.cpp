/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "sidecard.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QEvent>
#include <QGuiApplication>
#include <QMetaObject>
#include <QPainter>
#include <QPalette>
#include <QQuickWindow>

#include <utility>

using namespace Qt::StringLiterals;

namespace
{
QObject *style()
{
    auto *found = qApp->property("_breeze_ng_style").value<QObject *>();
    return found && found->metaObject()->indexOfMethod("ngPaintSideCardEdges(QPainter*,QRectF,QPalette,int)") >= 0 ? found : nullptr;
}
}

SideCard::SideCard(QQuickItem *parent)
    : QQuickPaintedItem(parent)
    , m_styled(style())
{
    setAntialiasing(true);
    // (the style reads its settings anew at the same signal: a moment later it has them)
    m_later.setSingleShot(true);
    m_later.setInterval(150);
    connect(&m_later, &QTimer::timeout, this, &SideCard::look);
    QDBusConnection::sessionBus().connect(QString(), u"/BreezeStyle"_s, u"org.kde.Breeze.Style"_s, u"reparseConfiguration"_s, &m_later, SLOT(start()));
    qApp->installEventFilter(this);
}

bool SideCard::styled() const
{
    return m_styled;
}

bool SideCard::eventFilter(QObject *object, QEvent *event)
{
    if (object == qApp && (event->type() == QEvent::ApplicationPaletteChange || event->type() == QEvent::StyleChange)) {
        m_later.start();
    }
    return QQuickPaintedItem::eventFilter(object, event);
}

void SideCard::look()
{
    if (std::exchange(m_styled, style() != nullptr) != m_styled) {
        Q_EMIT styledChanged();
    }
    update();
}

void SideCard::paint(QPainter *painter)
{
    QObject *painted = style();
    if (!painted || !window()) {
        return;
    }
    const QRectF own(0, 0, width(), height());
    const QRectF at = mapRectToScene(own);
    int edges = 0;
    edges |= at.left() <= 8 ? int(Qt::LeftEdge) : 0;
    edges |= at.right() >= window()->width() - 8 ? int(Qt::RightEdge) : 0;
    edges |= at.bottom() >= window()->height() - 8 ? int(Qt::BottomEdge) : 0;
    QMetaObject::invokeMethod(painted, "ngPaintSideCardEdges", Qt::DirectConnection, Q_ARG(QPainter *, painter), Q_ARG(QRectF, own), Q_ARG(QPalette, QGuiApplication::palette()), Q_ARG(int, edges));
}
