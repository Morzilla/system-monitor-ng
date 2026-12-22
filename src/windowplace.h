/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// The window comes back where it was, also under Wayland. There a program may not know where its window is, nor put it
// anywhere: the compositor keeps the place (xdg-session-management), for who comes back with the name it gave. Qt has
// the protocol, and takes that name from its option "-session".
#pragma once

#include <QByteArray>
#include <QList>
#include <QSize>
#include <QString>

#include <memory>

class QLockFile;
class QWindow;

class WindowPlace
{
public:
    /** before the application is made: @p program names the files, @p argc and @p argv are changed */
    WindowPlace(const QString &program, int &argc, char **&argv);
    ~WindowPlace();

    /** when the window has been made and is not shown yet */
    void restore(QWindow *window);
    /** whether the compositor looks after it: then nobody else is to move or resize it at the start */
    bool kept() const;

private:
    void followSize(QWindow *window);

    QString m_state;
    QByteArray m_session;
    QList<char *> m_arguments;
    std::unique_ptr<QLockFile> m_lock; // held by the one instance whose window this is
    bool m_mine = false;
    bool m_kept = false;
    QSize m_normal; // when it is not maximized
    bool m_wasLarge = false; // maximized since the start
};
