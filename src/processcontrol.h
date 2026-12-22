/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// The only place that acts on processes: ask to end, end at once, slow down and back. Each process is checked again
// right before, from /proc and not from the list on screen: it must still be the same one (same start time: PIDs are
// reused) and must not be a piece of the system. The page has no such buttons for the system either, but a mistake
// there must not be able to end the session.
#pragma once

#include "grouping.h"

#include <QDBusConnection>
#include <QHash>
#include <QList>
#include <QObject>
#include <QSet>

#include <functional>

struct ProcessId {
    qint64 pid = 0;
    qint64 startTime = 0;
    bool operator==(const ProcessId &) const = default;
};
inline size_t qHash(const ProcessId &process, size_t seed = 0)
{
    return qHashMulti(seed, process.pid, process.startTime);
}

class ProcessControl
{
public:
    enum class Outcome {
        Done,
        Nothing, // there was nothing to change
        Gone, // it ended by itself, or its PID is somebody else's now
        Protected,
        Refused, // the system said no
    };
    struct ThreadNice {
        qint64 thread = 0;
        int nice = 0;
    };
    struct Slowed {
        Outcome outcome = Outcome::Nothing;
        bool byShare = false; // the other apps go first
        bool byNice = false; // only the programs of the same unit do
        /** threads whose nice level could not be put back without the administrator's password, and the level */
        QList<ThreadNice> needPassword{};
    };

    explicit ProcessControl(const QDBusConnection &bus = QDBusConnection::sessionBus());

    /** whether something may be done to a process: Done, Gone or Protected */
    static Outcome check(const ProcessId &process);

    /** SIGTERM or SIGKILL, and nothing else */
    Outcome signal(const ProcessId &process, int signal) const;

    /**
     * Ends processes at once, and with them the ones they have started since they were @p asked about: a script does
     * not stop starting programs while it is being read. New are the ones below them, in their jobs, or in the
     * @p units (paths) that are only theirs, except the @p spared.
     * @returns Gone if none of them was left: then nothing else is touched either
     */
    Outcome end(const QList<ProcessId> &asked, const QStringList &units, const std::function<bool(const ProcessId &)> &spared, QList<ProcessId> *ended) const;

    /**
     * How the processes of one app are slowed: those in one of the @p units by the unit's share of the processor (it
     * holds for every thread, also the ones to come, and can be undone), the others by their nice level.
     * @p units to slow, the ones that are only this app's; to go back, all the ones it has processes in
     * @p done is called once, perhaps at once
     */
    void setSlow(const QList<ProcessId> &processes, const QList<Unit> &units, bool slow, const std::function<void(const Slowed &)> &done);

    /**
     * Leaves only these CPUs (the kernel's numbers) to every thread of the processes; what they start later inherits
     * them. All or nothing if one is a piece of the system. No password is needed to go back.
     */
    static Outcome setCpus(const QList<ProcessId> &processes, const QList<int> &cpus);
    /** the CPUs that at least one of them may use */
    static QSet<int> cpus(const QList<ProcessId> &processes);

    /** slowed from here: programs that run at a low priority by themselves are not */
    bool isSlow(const QList<ProcessId> &processes, const QList<Unit> &units) const;
    /** whether a unit has its own share of the processor */
    static bool hasShare(const Unit &unit);
    /** a nice level can be lowered by anyone, and raised again only by some */
    static bool niceNeedsPassword();

private:
    struct Niced {
        ProcessId process{};
        int usual = 0; // of its first thread
        QHash<qint64, int> threads{}; // the level each one had
        qint64 since = 0; // in ticks, as the start times
    };
    static bool isNiced(const Niced &niced);
    bool niceDown(const ProcessId &process, Slowed &result);
    void niceBack(const ProcessId &process, Slowed &result);
    void setShare(const Unit &unit, quint64 share, const std::function<void(bool)> &done);

    QDBusConnection m_bus;
    QList<Niced> m_niced;
    QHash<QString, int> m_shares; // of the units slowed from here, the share they had
    QObject m_context; // (the answers that come after its end reach nobody)
};
