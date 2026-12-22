/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "windowplace.h"

#include <KConfig>
#include <KConfigGroup>

#include <QGuiApplication>
#include <QLockFile>
#include <QStandardPaths>
#include <QTimer>
#include <QWindow>

#include <algorithm>

#if WITH_WINDOW_SESSION
#include <QtGui/qpa/qplatformwindow_p.h>
#endif

using namespace Qt::StringLiterals;

namespace
{
KConfigGroup session(KConfig &state)
{
    return state.group(u"WindowSession"_s);
}
}

WindowPlace::WindowPlace(const QString &program, int &argc, char **&argv)
    : m_state(program + u"windowrc"_s)
{
#if WITH_WINDOW_SESSION
    // Started again, a program with one window only wakes the first instance: if it took the name for itself, the
    // compositor would no longer look after the window that is open.
    m_lock = std::make_unique<QLockFile>(QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + u'/' + program + u".window.lock"_s);
    m_lock->setStaleLockTime(0);
    m_mine = m_lock->tryLock(0);
    if (!m_mine) {
        return;
    }
    m_arguments = QList<char *>(argv, argv + argc);
    const bool given = std::any_of(m_arguments.cbegin(), m_arguments.cend(), [](const char *argument) {
        return qstrcmp(argument, "-session") == 0;
    });
    KConfig state(m_state, KConfig::SimpleConfig, QStandardPaths::GenericStateLocation);
    m_session = session(state).readEntry("Id", QString()).toUtf8();
    if (given || m_session.isEmpty()) {
        return;
    }
    static char option[] = "-session";
    m_arguments.insert(1, option);
    m_arguments.insert(2, m_session.data());
    argc = int(m_arguments.size());
    m_arguments.append(nullptr);
    argv = m_arguments.data();
#else
    Q_UNUSED(argc)
    Q_UNUSED(argv)
#endif
}

WindowPlace::~WindowPlace() = default;

void WindowPlace::restore(QWindow *window)
{
#if WITH_WINDOW_SESSION
    if (!m_mine || !window || !QGuiApplication::platformName().startsWith("wayland"_L1)) {
        return;
    }
    const QString id = qGuiApp->sessionId();
    auto *native = window->nativeInterface<QNativeInterface::Private::QWaylandWindow>();
    if (id.isEmpty() || !native) {
        return; // (a compositor without the protocol)
    }
    native->setSessionRestoreId(u"main"_s);
    // (with the same name as before, or else it is all new to the compositor)
    m_kept = id.toUtf8() == m_session;
    if (!m_kept) {
        KConfig state(m_state, KConfig::SimpleConfig, QStandardPaths::GenericStateLocation);
        session(state).writeEntry("Id", id);
    }
    followSize(window);
#else
    Q_UNUSED(window)
#endif
}

// KWin brings a maximized window back maximized, but not the size it had before: made smaller, it would stay as large
// as the screen.
void WindowPlace::followSize(QWindow *window)
{
    KConfig state(m_state, KConfig::SimpleConfig, QStandardPaths::GenericStateLocation);
    m_normal = session(state).readEntry("Size", QSize());
    m_wasLarge = m_kept && window->windowState() == Qt::WindowMaximized; // (a KMainWindow asks for it itself)
    auto *later = new QTimer(window);
    later->setSingleShot(true);
    later->setInterval(300);
    QObject::connect(later, &QTimer::timeout, window, [this, window] {
        if (window->windowState() == Qt::WindowNoState && !m_wasLarge && window->size() != m_normal) {
            m_normal = window->size();
            KConfig state(m_state, KConfig::SimpleConfig, QStandardPaths::GenericStateLocation);
            session(state).writeEntry("Size", m_normal);
        }
    });
    const auto start = [later] {
        later->start();
    };
    QObject::connect(window, &QWindow::widthChanged, later, start);
    QObject::connect(window, &QWindow::heightChanged, later, start);
    QObject::connect(window, &QWindow::windowStateChanged, window, [this, window, first = !m_wasLarge](Qt::WindowState now) mutable {
        if (first && now == Qt::WindowMaximized) {
            m_wasLarge = m_kept;
        } else if (m_wasLarge && now == Qt::WindowNoState) {
            m_wasLarge = false;
            if (m_normal.isValid()) {
                QTimer::singleShot(0, window, [this, window] {
                    window->resize(m_normal);
                });
            }
        }
        first = false;
    });
}

bool WindowPlace::kept() const
{
    return m_kept;
}
