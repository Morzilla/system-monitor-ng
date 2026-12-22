/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "windows.h"

#include <KWayland/Client/connection_thread.h>
#include <KWayland/Client/plasmawindowmanagement.h>
#include <KWayland/Client/registry.h>
#include <KWindowSystem>

#include <algorithm>

using namespace KWayland::Client;

Windows::Windows(QObject *parent)
    : QObject(parent)
{
    if (!KWindowSystem::isPlatformWayland()) {
        return;
    }
    auto *connection = ConnectionThread::fromApplication(this);
    if (!connection) {
        return;
    }
    m_registry = new Registry(this);
    m_registry->create(connection);
    connect(m_registry, &Registry::plasmaWindowManagementAnnounced, this, [this](quint32 name, quint32 version) {
        m_management = m_registry->createPlasmaWindowManagement(name, version, this);
        connect(m_management, &PlasmaWindowManagement::windowCreated, this, [this](PlasmaWindow *window) {
            // (its process and its app id come a moment later)
            connect(window, &PlasmaWindow::appIdChanged, this, &Windows::changed);
            connect(window, &PlasmaWindow::skipTaskbarChanged, this, &Windows::changed);
            connect(window, &PlasmaWindow::unmapped, this, &Windows::changed);
        });
    });
    connect(m_registry, &Registry::plasmaWindowManagementRemoved, this, [this] {
        delete m_management;
        m_management = nullptr;
    });
    m_registry->setup();
}

bool Windows::known() const
{
    return m_management && m_management->isValid();
}

QHash<qint64, QString> Windows::processes() const
{
    QHash<qint64, QString> found;
    if (known()) {
        const auto windows = m_management->windows();
        for (const PlasmaWindow *window : windows) {
            if (window->pid() > 0 && !window->skipTaskbar()) {
                found.insert(window->pid(), window->appId());
            }
        }
    }
    return found;
}

int Windows::askToClose(const QList<ProcessId> &processes)
{
    int asked = 0;
    if (known()) {
        const auto windows = m_management->windows();
        for (PlasmaWindow *window : windows) {
            const auto process = std::find_if(processes.cbegin(), processes.cend(), [window](const ProcessId &one) {
                return one.pid == qint64(window->pid());
            });
            if (process != processes.cend() && !window->skipTaskbar() && window->isCloseable() && ProcessControl::check(*process) == ProcessControl::Outcome::Done) {
                window->requestClose();
                ++asked;
            }
        }
    }
    return asked;
}
