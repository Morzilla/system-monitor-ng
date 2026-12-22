/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// Which processes have a window open, as KWin tells it (only to a program whose desktop file asks for it), and
// asking a window to close, as its own close button does.
#pragma once

#include "processcontrol.h"

#include <QHash>
#include <QObject>

namespace KWayland::Client
{
class EventQueue;
class PlasmaWindowManagement;
class Registry;
}

class Windows : public QObject
{
    Q_OBJECT
public:
    explicit Windows(QObject *parent = nullptr);

    /** false when nobody tells: then nothing can be said about any window */
    bool known() const;
    /** the processes with a window in the task bar, and the window's app id */
    QHash<qint64, QString> processes() const;
    /** each process is checked again right before, as for a signal. @returns how many windows were asked */
    int askToClose(const QList<ProcessId> &processes);

Q_SIGNALS:
    void changed();

private:
    KWayland::Client::Registry *m_registry = nullptr;
    KWayland::Client::PlasmaWindowManagement *m_management = nullptr;
};
