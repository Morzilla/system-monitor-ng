/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// Which app a process belongs to, which of the three groups the app goes in, and which processes are pieces of the
// system, that must never be closed from here. Plain functions over facts, so that the tests can check them.
#pragma once

#include "procinfo.h"

#include <QHash>
#include <QList>

#include <functional>

enum class Group {
    App, // has a window open
    Background,
    System,
};

struct Unit {
    QString name; // systemd's name of it, e.g. "app-org.kde.konsole-1234.scope"
    QString path; // its cgroup, e.g. "/user.slice/…/app.slice/app-org.kde.konsole-1234.scope"
    QString id; // the app's, or the service's own name
    bool app = false; // started as an app
    bool autostart = false;
    bool login = false; // a login session: a text console, a remote connection
};

struct Placement {
    QString key; // "app:ID" (an app with a desktop file), "unit:ID", "program:FILE", "scope:NAME", "sys:…"
    Group group = Group::Background;
    Unit unit;
};

namespace Grouping
{
Unit parseUnit(const QString &cgroup);

/** a program that runs other programs, by its file's name: it says nothing about the app */
bool isInterpreter(const QString &file);

/**
 * A piece of the system: Linux itself, other users' processes, the session and what holds it up. No signal is ever
 * sent to one of these.
 */
bool isProtected(const ProcessFacts &facts, qint64 me);

/**
 * @p processes in the order they were started: the first one of a unit is the one it was made for
 * @p windows the processes with a window open, with the window's app id
 * @p windowsKnown whether that is known at all (if not, what was started as an app counts as open)
 * @p desktopId turns an app id, a program's file name or its whole path into the name of a desktop file; empty if there is none
 */
QHash<qint64, Placement> place(const QList<ProcessFacts> &processes,
                               qint64 me,
                               const QHash<qint64, QString> &windows,
                               bool windowsKnown,
                               const std::function<QString(const QString &)> &desktopId);
}
