/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "processcontrol.h"

#include <QDBusArgument>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusVariant>
#include <QFile>
#include <QThread>

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <limits>
#include <memory>

#include <sched.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace
{
constexpr int SlowNice = 10;
constexpr quint64 SlowShare = 20; // (100 is everyone's)
constexpr quint64 UsualShare = std::numeric_limits<quint64>::max(); // "not set", in systemd's words
constexpr int UsualShareRead = 100; // the same, as the kernel's file has it
constexpr int NoSuchSignal = 0;
constexpr int PatienceMs = 10000;

int niceOf(qint64 thread)
{
    errno = 0;
    return getpriority(PRIO_PROCESS, id_t(thread));
}

int shareOf(const Unit &unit)
{
    QFile file(u"/sys/fs/cgroup"_s + unit.path + u"/cpu.weight"_s);
    return !unit.path.isEmpty() && file.open(QIODevice::ReadOnly) ? file.readAll().trimmed().toInt() : 0;
}

// (the kernel's own set has room for 1024 CPUs and refuses a smaller one than it uses: this one is as large as needed)
class CpuSet
{
public:
    static constexpr int Most = 8192;
    CpuSet(int count, const QList<int> &cpus)
        : m_count(std::max(count, int(CPU_SETSIZE)))
        , m_set(CPU_ALLOC(size_t(m_count)))
    {
        CPU_ZERO_S(size(), m_set);
        for (const int cpu : cpus) {
            CPU_SET_S(size_t(cpu), size(), m_set);
        }
    }
    ~CpuSet()
    {
        CPU_FREE(m_set);
    }
    Q_DISABLE_COPY_MOVE(CpuSet)
    size_t size() const
    {
        return CPU_ALLOC_SIZE(size_t(m_count));
    }
    cpu_set_t *get() const
    {
        return m_set;
    }
    bool has(int cpu) const
    {
        return CPU_ISSET_S(size_t(cpu), size(), m_set);
    }

private:
    int m_count;
    cpu_set_t *m_set;
};

class Descriptor
{
public:
    explicit Descriptor(int fd)
        : m_fd(fd)
    {
    }
    ~Descriptor()
    {
        if (m_fd >= 0) {
            close(m_fd);
        }
    }
    Q_DISABLE_COPY_MOVE(Descriptor)
    int get() const
    {
        return m_fd;
    }

private:
    int m_fd;
};
}

// one property of a unit, as systemd's SetUnitProperties takes it: (sv)
struct UnitProperty {
    QString name;
    QDBusVariant value;
};
Q_DECLARE_METATYPE(UnitProperty)

QDBusArgument &operator<<(QDBusArgument &argument, const UnitProperty &property)
{
    argument.beginStructure();
    argument << property.name << property.value;
    argument.endStructure();
    return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, UnitProperty &property)
{
    argument.beginStructure();
    argument >> property.name >> property.value;
    argument.endStructure();
    return argument;
}

ProcessControl::ProcessControl(const QDBusConnection &bus)
    : m_bus(bus)
{
    qDBusRegisterMetaType<UnitProperty>();
    qDBusRegisterMetaType<QList<UnitProperty>>();
}

ProcessControl::Outcome ProcessControl::check(const ProcessId &process)
{
    // (0 and negative numbers mean whole groups of processes to the system calls below)
    if (process.pid <= 1 || process.startTime <= 0) {
        return Outcome::Protected;
    }
    const auto now = Proc::read(process.pid);
    if (!now || now->startTime != process.startTime) {
        return Outcome::Gone;
    }
    return Grouping::isProtected(*now, getuid()) ? Outcome::Protected : Outcome::Done;
}

ProcessControl::Outcome ProcessControl::signal(const ProcessId &process, int signal) const
{
    if (signal != SIGTERM && signal != SIGKILL) {
        return Outcome::Refused;
    }
    if (process.pid <= 1) {
        return Outcome::Protected;
    }
    // The descriptor is taken first and the process checked after: from then on it means that process alone, so the
    // PID cannot pass to another one between the check and the signal.
    const Descriptor descriptor(int(syscall(SYS_pidfd_open, pid_t(process.pid), 0)));
    if (descriptor.get() < 0) {
        return errno == ESRCH ? Outcome::Gone : Outcome::Refused;
    }
    if (const Outcome outcome = check(process); outcome != Outcome::Done) {
        return outcome;
    }
    if (syscall(SYS_pidfd_send_signal, descriptor.get(), signal, nullptr, NoSuchSignal) != 0) {
        return errno == ESRCH ? Outcome::Gone : Outcome::Refused;
    }
    return Outcome::Done;
}

ProcessControl::Outcome ProcessControl::end(const QList<ProcessId> &asked, const QStringList &units, const std::function<bool(const ProcessId &)> &spared, QList<ProcessId> *ended) const
{
    constexpr int MostRounds = 12;
    QHash<qint64, qint64> family; // PID -> start time
    bool refused = false;
    const auto stop = [&](const ProcessId &process) {
        const Outcome outcome = signal(process, SIGKILL);
        if (outcome == Outcome::Gone) {
            return;
        }
        refused = refused || outcome != Outcome::Done;
        if (outcome == Outcome::Done) {
            ended->append(process);
        }
    };
    QList<ProcessId> next = asked;
    for (const ProcessId &process : asked) {
        family.insert(process.pid, process.startTime);
    }
    if (std::none_of(asked.cbegin(), asked.cend(), [](const ProcessId &process) {
            return check(process) != Outcome::Gone;
        })) {
        return Outcome::Gone;
    }
    // Each time a look first and then the end of what is in it, until there is no one new: once a process has ended,
    // the ones it started can only be told by their unit or their job.
    for (int round = 0; round < MostRounds; ++round) {
        QHash<qint64, ProcessStat> now;
        const auto pids = Proc::all();
        for (const qint64 pid : pids) {
            if (const auto stat = Proc::stat(pid)) {
                now.insert(pid, *stat);
            }
        }
        // (a PID in the family may be somebody else's by now)
        const auto isFamily = [&](qint64 pid) {
            const auto member = family.constFind(pid);
            const auto it = now.constFind(pid);
            return member != family.constEnd() && (it == now.constEnd() || it->startTime == *member);
        };
        QList<ProcessId> born;
        for (bool more = true; more;) {
            more = false;
            for (auto it = now.cbegin(); it != now.cend(); ++it) {
                const ProcessId process{it.key(), it->startTime};
                if (family.value(process.pid, -1) == process.startTime || spared(process)) {
                    continue;
                }
                const bool theirs = isFamily(it->ppid) || isFamily(it->group) || (!units.isEmpty() && [&] {
                                        const QString cgroup = Proc::cgroup(process.pid);
                                        return std::any_of(units.cbegin(), units.cend(), [&cgroup](const QString &unit) {
                                            return cgroup == unit || cgroup.startsWith(unit + u'/');
                                        });
                                    }());
                if (theirs) {
                    family.insert(process.pid, process.startTime);
                    born.append(process);
                    more = true;
                }
            }
        }
        next.append(born);
        if (next.isEmpty()) {
            break;
        }
        for (const ProcessId &process : std::as_const(next)) {
            stop(process);
        }
        next.clear();
        QThread::msleep(2);
    }
    return refused ? Outcome::Refused : Outcome::Done;
}

ProcessControl::Outcome ProcessControl::setCpus(const QList<ProcessId> &processes, const QList<int> &cpus)
{
    const auto &cores = Proc::cores();
    int most = 0;
    for (const Core &core : cores) {
        most = std::max(most, core.cpus.constLast() + 1);
    }
    for (const int cpu : cpus) {
        if (cpu < 0 || cpu >= most) {
            return Outcome::Refused;
        }
    }
    if (cpus.isEmpty()) {
        return Outcome::Refused;
    }
    QList<ProcessId> mine;
    for (const ProcessId &process : processes) {
        const Outcome outcome = check(process);
        if (outcome == Outcome::Protected) {
            return outcome;
        }
        if (outcome == Outcome::Done) {
            mine.append(process);
        }
    }
    if (mine.isEmpty()) {
        return Outcome::Gone;
    }
    const CpuSet wanted(most, cpus);
    bool done = false;
    bool refused = false;
    for (const ProcessId &process : std::as_const(mine)) {
        // (a thread started meanwhile by one that had not been told yet: a second look finds it)
        QSet<qint64> told;
        for (int look = 0; look < 4; ++look) {
            if (Proc::startTime(process.pid) != process.startTime) {
                break;
            }
            bool more = false;
            const auto threads = Proc::threads(process.pid);
            for (const qint64 thread : threads) {
                if (told.contains(thread)) {
                    continue;
                }
                told.insert(thread);
                more = true;
                if (sched_setaffinity(pid_t(thread), wanted.size(), wanted.get()) == 0) {
                    done = true;
                } else if (errno != ESRCH) {
                    refused = true;
                }
            }
            if (!more) {
                break;
            }
        }
    }
    return refused ? Outcome::Refused : done ? Outcome::Done : Outcome::Gone;
}

QSet<int> ProcessControl::cpus(const QList<ProcessId> &processes)
{
    QSet<int> all;
    CpuSet now(CpuSet::Most, {});
    for (const ProcessId &process : processes) {
        if (sched_getaffinity(pid_t(process.pid), now.size(), now.get()) == 0) {
            for (const Core &core : Proc::cores()) {
                for (const int cpu : core.cpus) {
                    if (now.has(cpu)) {
                        all.insert(cpu);
                    }
                }
            }
        }
    }
    return all;
}

bool ProcessControl::hasShare(const Unit &unit)
{
    return unit.app && !unit.login && shareOf(unit) > 0;
}

bool ProcessControl::niceNeedsPassword()
{
    rlimit limit{};
    return getrlimit(RLIMIT_NICE, &limit) != 0 || limit.rlim_cur < 20;
}

bool ProcessControl::isNiced(const Niced &niced)
{
    return Proc::startTime(niced.process.pid) == niced.process.startTime
        && std::any_of(niced.threads.keyBegin(), niced.threads.keyEnd(), [](qint64 thread) {
               return niceOf(thread) == SlowNice;
           });
}

bool ProcessControl::isSlow(const QList<ProcessId> &processes, const QList<Unit> &units) const
{
    // (the share stays with the unit, and this one is only given from here: it also tells after a new start)
    return std::any_of(units.cbegin(), units.cend(), [](const Unit &unit) {
               return unit.app && !unit.login && shareOf(unit) == int(SlowShare);
           })
        || std::any_of(m_niced.cbegin(), m_niced.cend(), [&processes](const Niced &niced) {
               return processes.contains(niced.process) && isNiced(niced);
           });
}

bool ProcessControl::niceDown(const ProcessId &process, Slowed &result)
{
    Niced niced{.process = process, .usual = niceOf(process.pid), .since = Proc::ticksNow()};
    // (on Linux the nice level belongs to each thread)
    const auto threads = Proc::threads(process.pid);
    bool refused = false;
    for (const qint64 thread : threads) {
        const int now = niceOf(thread);
        if (now >= SlowNice) {
            continue;
        }
        if (setpriority(PRIO_PROCESS, id_t(thread), SlowNice) == 0) {
            niced.threads.insert(thread, now);
        } else if (errno != ESRCH) {
            refused = true;
        }
    }
    if (!niced.threads.isEmpty()) {
        result.byNice = true;
        if (const auto known = std::find_if(m_niced.begin(), m_niced.end(), [&process](const Niced &one) {
                return one.process == process;
            }); known != m_niced.end()) {
            known->threads.insert(niced.threads);
        } else {
            m_niced.append(niced);
        }
    }
    return !refused;
}

void ProcessControl::niceBack(const ProcessId &process, Slowed &result)
{
    const auto own = std::find_if(m_niced.cbegin(), m_niced.cend(), [&process](const Niced &niced) {
        return niced.process == process;
    });
    const Niced *niced = own != m_niced.cend() ? &*own : nullptr;
    if (!niced) {
        // (one started by a slowed one is born slow)
        const auto stat = Proc::stat(process.pid);
        const auto parent = std::find_if(m_niced.cbegin(), m_niced.cend(), [&](const Niced &one) {
            return stat && process.startTime >= one.since && (stat->ppid == one.process.pid || stat->group == one.process.pid);
        });
        if (parent == m_niced.cend()) {
            return;
        }
        niced = &*parent;
    }
    const auto threads = Proc::threads(process.pid);
    for (const qint64 thread : threads) {
        if (niceOf(thread) != SlowNice) {
            continue; // (somebody has given it another one since)
        }
        const int before = niced->threads.value(thread, niced->usual);
        if (before >= SlowNice) {
            continue;
        }
        if (setpriority(PRIO_PROCESS, id_t(thread), before) == 0) {
            result.byNice = true;
        } else if (errno == EACCES || errno == EPERM) {
            result.needPassword.append({thread, before});
        }
    }
}

void ProcessControl::setShare(const Unit &unit, quint64 share, const std::function<void(bool)> &done)
{
    QDBusMessage call = QDBusMessage::createMethodCall(u"org.freedesktop.systemd1"_s, u"/org/freedesktop/systemd1"_s, u"org.freedesktop.systemd1.Manager"_s, u"SetUnitProperties"_s);
    const QList<UnitProperty> properties{{u"CPUWeight"_s, QDBusVariant(QVariant::fromValue(share))}};
    // (true: until the unit ends, nothing is written to disk)
    call << unit.name << true << QVariant::fromValue(properties);
    auto *watcher = new QDBusPendingCallWatcher(m_bus.asyncCall(call, PatienceMs), &m_context);
    QObject::connect(watcher, &QDBusPendingCallWatcher::finished, &m_context, [watcher, unit, share, done] {
        watcher->deleteLater();
        // (no answer in time is not a no: the unit itself tells what became of it)
        done(!watcher->isError() || shareOf(unit) == (share == UsualShare ? UsualShareRead : int(share)));
    });
}

void ProcessControl::setSlow(const QList<ProcessId> &processes, const QList<Unit> &units, bool slow, const std::function<void(const Slowed &)> &done)
{
    m_niced.removeIf([](const Niced &niced) {
        return Proc::startTime(niced.process.pid) != niced.process.startTime;
    });

    Slowed result;
    QList<ProcessId> mine;
    for (const ProcessId &process : processes) {
        switch (check(process)) {
        case Outcome::Done:
            mine.append(process);
            break;
        case Outcome::Protected:
            result.outcome = Outcome::Protected;
            done(result);
            return;
        default:
            break;
        }
    }
    if (mine.isEmpty()) {
        result.outcome = Outcome::Gone;
        done(result);
        return;
    }

    // Where the processor is shared out by unit, as Plasma does, a nice level only counts among the processes of the
    // same unit: it would not make room for the other apps.
    QList<Unit> inUse;
    bool refused = false;
    for (const ProcessId &process : std::as_const(mine)) {
        const QString path = Grouping::parseUnit(Proc::cgroup(process.pid)).path;
        const auto unit = std::find_if(units.cbegin(), units.cend(), [&path](const Unit &one) {
            return one.path == path && hasShare(one);
        });
        if (unit != units.cend() && std::none_of(inUse.cbegin(), inUse.cend(), [&path](const Unit &one) {
                return one.path == path;
            })) {
            inUse.append(*unit);
        }
        if (!slow) {
            niceBack(process, result);
        } else if (unit == units.cend()) {
            refused = !niceDown(process, result) || refused;
        }
    }
    inUse.removeIf([slow](const Unit &unit) {
        return (shareOf(unit) == int(SlowShare)) == slow;
    });

    struct Waiting {
        Slowed result;
        bool refused = false;
        qsizetype left = 0;
        std::function<void(const Slowed &)> done;
        void finish()
        {
            result.outcome = refused ? Outcome::Refused : result.byShare || result.byNice || !result.needPassword.isEmpty() ? Outcome::Done : Outcome::Nothing;
            done(result);
        }
    };
    const auto waiting = std::make_shared<Waiting>(Waiting{.result = result, .refused = refused, .left = inUse.size(), .done = done});
    if (inUse.isEmpty()) {
        waiting->finish();
        return;
    }
    for (const Unit &unit : std::as_const(inUse)) {
        quint64 share = SlowShare;
        if (slow) {
            m_shares.insert(unit.path, shareOf(unit));
        } else {
            const int before = m_shares.take(unit.path);
            share = before > 0 && before != UsualShareRead ? quint64(before) : UsualShare;
        }
        setShare(unit, share, [waiting](bool ok) {
            waiting->refused = waiting->refused || !ok;
            waiting->result.byShare = waiting->result.byShare || ok;
            if (--waiting->left == 0) {
                waiting->finish();
            }
        });
    }
}
