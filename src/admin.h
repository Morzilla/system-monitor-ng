/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// The helper that acts on the pieces of the system (see helper.cpp): started with the administrator's password, and
// ended when it is not wanted any more or the window closes.
#pragma once

#include "processcontrol.h"

#include <QObject>
#include <QProcess>
#include <QSet>

#include <functional>
#include <memory>

class Admin : public QObject
{
    Q_OBJECT
public:
    enum class State {
        Off,
        Asking, // for the password
        On,
    };
    using Done = std::function<void(ProcessControl::Outcome)>;

    /** @p command is what starts the helper: pkexec and its path */
    explicit Admin(const QStringList &command = usualCommand(), QObject *parent = nullptr);
    ~Admin() override;

    /** empty if the helper is not installed so that only root could have changed it */
    static QStringList usualCommand();
    /** for the tests: another way to start it, for every Admin from here on */
    static void setUsualCommand(const QStringList &command);
    bool available() const;
    State state() const;
    void start();
    void stop();

    // on all of the processes; the answer is the worst one, and Gone only if none was left
    void signal(const QList<ProcessId> &processes, int signal, const Done &done);
    void setSlow(const QList<ProcessId> &processes, bool slow, const Done &done);
    void setCpus(const QList<ProcessId> &processes, const QList<int> &cpus, const Done &done);
    /** slowed by the helper: when it ends they go back to their usual speed */
    bool isSlow(const QList<ProcessId> &processes) const;

Q_SIGNALS:
    void stateChanged();
    /** it did not start: @p refused if the password was not given */
    void failed(bool refused);

private:
    struct Batch {
        int left = 0;
        bool done = false;
        bool refused = false;
        bool isProtected = false;
        Done tell;
    };
    void ask(const QString &command, const QList<ProcessId> &processes, const QString &more, const Done &done);
    void read();
    void ended();

    QStringList m_command;
    QProcess m_process;
    State m_state = State::Off;
    QHash<quint64, std::shared_ptr<Batch>> m_asked; // by the number of the request
    QSet<ProcessId> m_slowed;
    quint64 m_last = 0;
};
