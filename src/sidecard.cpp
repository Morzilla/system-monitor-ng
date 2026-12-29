/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "sidecard.h"

#include <KConfigGroup>
#include <KSharedConfig>

#include <QCoreApplication>
#include <QDBusConnection>
#include <QEvent>
#include <QGuiApplication>
#include <QMetaObject>
#include <QPainter>
#include <QPalette>
#include <QQuickWindow>

#include <algorithm>
#include <cmath>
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
    readColours();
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

QColor SideCard::chosen() const
{
    return m_chosen;
}

QColor SideCard::chosenEnd() const
{
    return m_chosenEnd;
}

QColor SideCard::chosenText() const
{
    return m_chosenText;
}

// (as the style's own: Helper::auroraAccent, auroraSelection, auroraSecondOf and auroraSelectionText in breezehelper.cpp)
void SideCard::readColours()
{
    const auto config = KSharedConfig::openConfig(u"breezengrc"_s);
    config->reparseConfiguration();
    const KConfigGroup common = config->group(u"Common"_s);
    const bool full = common.readEntry("AuroraFullSelection", false);
    const QColor second(common.readEntry("AuroraSecondAccent", QString()));

    const QPalette palette = QGuiApplication::palette();
    const QColor highlight = palette.color(QPalette::Active, QPalette::Highlight);
    const QColor text = palette.color(QPalette::Active, QPalette::WindowText);
    const bool dark = text.lightnessF() > palette.color(QPalette::Active, QPalette::Window).lightnessF();
    const float hue = highlight.hslHueF() < 0 ? 0.58f : highlight.hslHueF();
    const float saturation = highlight.hslSaturationF() < 0.15f ? highlight.hslSaturationF() : std::clamp(highlight.hslSaturationF() * 1.3f, 0.55f, 0.90f);
    const QColor accent = QColor::fromHslF(hue, saturation, dark ? 0.66f : 0.52f);

    QColor first = accent;
    if (full) {
        first = QColor::fromHslF(hue, saturation, dark ? 0.54f : 0.52f);
    } else if (dark) {
        first.setAlphaF(0.34f);
    } else { // a sheet of the accent on frost, as one colour
        const float a = 0.22f, white = 0.55f * (1 - a), alpha = white + a;
        first = QColor::fromRgbF((white + accent.redF() * a) / alpha, (white + accent.greenF() * a) / alpha, (white + accent.blueF() * a) / alpha, alpha);
    }
    float hueEnd = std::fmod(hue + 0.17f, 1.0f);
    if (second.isValid() && second.hslHueF() >= 0) {
        const float apart = std::abs(second.hslHueF() - hue);
        if (std::min(apart, 1 - apart) > 0.05f) { // (one too close to the accent would show no gradient)
            hueEnd = second.hslHueF();
        }
    }
    QColor end = QColor::fromHslF(hueEnd, first.hslSaturationF(), first.lightnessF());
    end.setAlphaF(first.alphaF());

    m_chosen = first;
    m_chosenEnd = end;
    m_chosenText = full ? QColor(Qt::white) : dark ? text : QColor::fromHslF(hue, saturation, 0.38f);
    Q_EMIT coloursChanged();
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
    readColours();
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
