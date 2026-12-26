/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// What a process is, read from /proc at the moment of asking. The list's figures come from libksysguard; this is for
// what it does not give (the cgroup, the program's file, the shared memory split) and for checking a process again
// right before a signal is sent to it.
#pragma once

#include <QList>
#include <QString>

#include <optional>

struct ProcessFacts {
    qint64 pid = 0;
    qint64 ppid = 0;
    qint64 startTime = 0; // in ticks since the computer was started: with the PID, it names one process and no other
    qint64 uid = -1; // the effective one: what the process may do is what counts
    qint64 realUid = -1;
    QString name;
    QString command;
    QString exe; // empty when it cannot be read
    QString cgroup;
};

/** what one line of the kernel's says of a process: cheap enough to be read of all of them */
struct ProcessStat {
    char state = 0; // 'Z': it has ended, and its parent has not taken note yet
    qint64 ppid = 0;
    qint64 group = 0; // the process group (a job of a shell, say): the PID of its first one
    qint64 startTime = 0;
};

/** one of the processor's cores, as the kernel numbers its threads ("CPUs") */
struct Core {
    QList<int> cpus;
    bool saving = false; // one of the small ones, of a processor that has two kinds
    QString name{}; // "1", or "P1" and "E1" where there are two kinds, as Intel calls them
    bool operator==(const Core &other) const = default;
};

namespace Proc
{
/** the cores that are on, in order; always the same ones after the first time */
QList<Core> cores();
/** for the tests: another computer's /sys/devices */
void setDevicesFolder(const QString &folder);
/** where the disks and partitions are, each once, from the text of /proc/self/mountinfo: not what is only an image or a
    piece of memory */
QStringList mountPoints(const QByteArray &mountinfo);
/** also the ones that are switched off now */
QList<int> possibleCpus();
/** every process there is */
QList<qint64> all();
std::optional<ProcessStat> stat(qint64 pid);
std::optional<ProcessFacts> read(qint64 pid);
/** 0 when there is no such process */
qint64 startTime(qint64 pid);
/** at most 15 letters of it: the kernel keeps no more */
QString name(qint64 pid);
QString cgroup(qint64 pid);
QString exe(qint64 pid);
/** PSS in bytes, -1 when it cannot be read (a process of someone else) */
qint64 pss(qint64 pid);
/** whether its disk figures can be read (only for one's own processes) */
bool canReadIo(qint64 pid);
/** the threads of a process */
QList<qint64> threads(qint64 pid);
/** seconds since the computer was started */
double uptime();
/** the same in ticks, as the start times are */
qint64 ticksNow();
double ticksPerSecond();
/** seconds the computer has been suspended, in all: the other clocks stand still meanwhile */
double suspended();
}
