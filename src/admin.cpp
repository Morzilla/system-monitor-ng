/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "admin.h"

#include <QFileInfo>
#include <QStandardPaths>

#include <csignal>

#include <sys/prctl.h>

using namespace Qt::StringLiterals;

namespace
{
QStringList &testCommand()
{
    static QStringList command;
    return command;
}

// The helper does what it is told through a pipe. Any other program of the same user could open this end of it through
// /proc/PID/fd, and command the administrator's helper without the password: while it runs, nobody may look in here.
void closeToOthers(bool closed)
{
    prctl(PR_SET_DUMPABLE, closed ? 0 : 1);
}
}

void Admin::setUsualCommand(const QStringList &command)
{
    testCommand() = command;
}

QStringList Admin::usualCommand()
{
    if (!testCommand().isEmpty()) {
        return testCommand();
    }
    const QString pkexec = QStandardPaths::findExecutable(u"pkexec"_s, {u"/usr/bin"_s, u"/bin"_s});
    const QString helper = QStringLiteral(SYSMON_HELPER);
    // Asking for the password for a program that others can change would hand them the computer: also its folders.
    if (pkexec.isEmpty() || !QFileInfo(helper).isExecutable()) {
        return {};
    }
    for (QFileInfo at(helper);; at = QFileInfo(at.path())) {
        if (at.isSymLink() || at.ownerId() != 0 || at.permission(QFile::WriteOther) || (at.permission(QFile::WriteGroup) && at.groupId() != 0)) {
            return {};
        }
        if (at.isRoot()) {
            break;
        }
    }
    return {pkexec, helper};
}

Admin::Admin(const QStringList &command, QObject *parent)
    : QObject(parent)
    , m_command(command)
{
    connect(&m_process, &QProcess::readyReadStandardOutput, this, &Admin::read);
    connect(&m_process, &QProcess::finished, this, &Admin::ended);
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            ended();
        }
    });
}

Admin::~Admin()
{
    m_process.disconnect(this);
    // (it ends by itself when nobody is at the other end; it cannot be killed from here, being root's)
    m_process.closeWriteChannel();
    m_process.waitForFinished(1000);
}

bool Admin::available() const
{
    return !m_command.isEmpty();
}

Admin::State Admin::state() const
{
    return m_state;
}

void Admin::start()
{
    if (!available() || m_state != State::Off || m_process.state() != QProcess::NotRunning) {
        return;
    }
    m_state = State::Asking;
    closeToOthers(true);
    m_process.start(m_command.constFirst(), m_command.mid(1));
    Q_EMIT stateChanged();
}

void Admin::stop()
{
    if (m_state == State::On) {
        m_process.closeWriteChannel();
    }
}

void Admin::read()
{
    while (m_process.canReadLine()) {
        const QByteArray line = m_process.readLine().trimmed();
        if (m_state == State::Asking) {
            if (line == "ready") {
                m_state = State::On;
                Q_EMIT stateChanged();
            }
            continue;
        }
        const auto batch = m_asked.take(line.left(line.indexOf(' ')).toULongLong());
        if (!batch) {
            continue;
        }
        const QByteArray answer = line.mid(line.indexOf(' ') + 1);
        batch->done = batch->done || answer == "done";
        batch->refused = batch->refused || answer == "refused";
        batch->isProtected = batch->isProtected || answer == "protected";
        if (--batch->left == 0) {
            using Outcome = ProcessControl::Outcome;
            batch->tell(batch->refused ? Outcome::Refused : batch->isProtected ? Outcome::Protected : batch->done ? Outcome::Done : Outcome::Gone);
        }
    }
}

void Admin::ended()
{
    const bool started = m_state == State::On;
    closeToOthers(false);
    // (pkexec: 126 the question was closed, 127 the password was wrong or could not be asked)
    const bool refused = m_process.exitStatus() == QProcess::NormalExit && m_process.exitCode() == 126;
    m_state = State::Off;
    m_slowed.clear();
    const auto asked = std::exchange(m_asked, {});
    QSet<Batch *> told;
    for (const auto &batch : asked) {
        if (!told.contains(batch.get())) {
            told.insert(batch.get());
            batch->tell(ProcessControl::Outcome::Refused);
        }
    }
    Q_EMIT stateChanged();
    if (!started) {
        Q_EMIT failed(refused);
    }
}

void Admin::ask(const QString &command, const QList<ProcessId> &processes, const QString &more, const Done &done)
{
    if (m_state != State::On || processes.isEmpty()) {
        done(ProcessControl::Outcome::Refused);
        return;
    }
    const auto batch = std::make_shared<Batch>();
    batch->left = int(processes.size());
    batch->tell = done;
    QByteArray text;
    for (const ProcessId &process : processes) {
        m_asked.insert(++m_last, batch);
        text += u"%1 %2 %3 %4 %5"_s.arg(command).arg(m_last).arg(process.pid).arg(process.startTime).arg(more).trimmed().toLatin1() + '\n';
    }
    m_process.write(text);
}

void Admin::signal(const QList<ProcessId> &processes, int signal, const Done &done)
{
    ask(u"signal"_s, processes, signal == SIGKILL ? u"kill"_s : u"term"_s, done);
}

void Admin::setSlow(const QList<ProcessId> &processes, bool slow, const Done &done)
{
    ask(slow ? u"slow"_s : u"usual"_s, processes, {}, [this, processes, slow, done](ProcessControl::Outcome outcome) {
        // (refused for some threads: the others are slowed, and "back to normal" must be there for them)
        for (const ProcessId &process : processes) {
            if (slow && m_state == State::On && (outcome == ProcessControl::Outcome::Done || outcome == ProcessControl::Outcome::Refused)) {
                m_slowed.insert(process);
            } else {
                m_slowed.remove(process);
            }
        }
        done(outcome);
    });
}

void Admin::setCpus(const QList<ProcessId> &processes, const QList<int> &cpus, const Done &done)
{
    QStringList list;
    for (const int cpu : cpus) {
        list.append(QString::number(cpu));
    }
    ask(u"cpus"_s, processes, list.join(u','), done);
}

bool Admin::isSlow(const QList<ProcessId> &processes) const
{
    return std::any_of(processes.cbegin(), processes.cend(), [this](const ProcessId &process) {
        return m_slowed.contains(process);
    });
}
