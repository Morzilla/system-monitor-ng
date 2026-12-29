/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "procinfo.h"

#include <QDir>
#include <QFile>
#include <QMap>
#include <QSet>

#include <algorithm>

#include <ctime>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace
{
QByteArray readFile(qint64 pid, const char *name)
{
    QFile file(u"/proc/%1/%2"_s.arg(pid).arg(QLatin1StringView(name)));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// the fields of /proc/PID/stat after the name, which may itself hold spaces and brackets: [0] is the state
QList<QByteArray> statFields(const QByteArray &stat)
{
    const auto end = stat.lastIndexOf(')');
    return end < 0 ? QList<QByteArray>() : stat.mid(end + 2).split(' ');
}
constexpr int PpidField = 1;
constexpr int GroupField = 2;
constexpr int StartTimeField = 19;
}

QList<qint64> Proc::all()
{
    QList<qint64> ids;
    const auto names = QDir(u"/proc"_s).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Unsorted);
    for (const QString &name : names) {
        bool ok = false;
        const qint64 pid = name.toLongLong(&ok);
        if (ok) {
            ids.append(pid);
        }
    }
    return ids;
}

std::optional<ProcessStat> Proc::stat(qint64 pid)
{
    const auto fields = statFields(readFile(pid, "stat"));
    if (fields.size() <= StartTimeField) {
        return std::nullopt;
    }
    return ProcessStat{.state = fields[0].isEmpty() ? char(0) : fields[0][0],
                       .ppid = fields[PpidField].toLongLong(),
                       .group = fields[GroupField].toLongLong(),
                       .startTime = fields[StartTimeField].toLongLong()};
}

std::optional<ProcessFacts> Proc::read(qint64 pid)
{
    const QByteArray stat = readFile(pid, "stat");
    const auto fields = statFields(stat);
    if (fields.size() <= StartTimeField) {
        return std::nullopt;
    }
    ProcessFacts facts;
    facts.pid = pid;
    facts.ppid = fields[PpidField].toLongLong();
    facts.startTime = fields[StartTimeField].toLongLong();
    const auto open = stat.indexOf('(');
    facts.name = QString::fromUtf8(stat.mid(open + 1, stat.lastIndexOf(')') - open - 1));

    const auto status = readFile(pid, "status").split('\n');
    for (const QByteArray &line : status) {
        if (line.startsWith("Uid:")) {
            const auto ids = line.mid(4).simplified().split(' ');
            if (ids.size() >= 2) {
                facts.realUid = ids[0].toLongLong();
                facts.uid = ids[1].toLongLong();
            }
            break;
        }
    }
    facts.command = QString::fromUtf8(readFile(pid, "cmdline").replace('\0', ' ')).trimmed();
    facts.exe = exe(pid);
    facts.cgroup = cgroup(pid);
    return facts;
}

qint64 Proc::startTime(qint64 pid)
{
    const auto now = stat(pid);
    return now ? now->startTime : 0;
}

QString Proc::name(qint64 pid)
{
    return QString::fromUtf8(readFile(pid, "comm").trimmed());
}

QString Proc::cgroup(qint64 pid)
{
    // ("0::/user.slice/…": the only line there is with cgroups v2)
    const auto lines = readFile(pid, "cgroup").split('\n');
    for (const QByteArray &line : lines) {
        if (line.startsWith("0::")) {
            return QString::fromUtf8(line.mid(3));
        }
    }
    return {};
}

QString Proc::exe(qint64 pid)
{
    QString path = QFile::symLinkTarget(u"/proc/%1/exe"_s.arg(pid));
    // (a program updated while it runs)
    if (path.endsWith(" (deleted)"_L1)) {
        path.chop(10);
    }
    return path;
}

qint64 Proc::pss(qint64 pid)
{
    const auto lines = readFile(pid, "smaps_rollup").split('\n');
    for (const QByteArray &line : lines) {
        if (line.startsWith("Pss:")) {
            return line.mid(4).simplified().split(' ').constFirst().toLongLong() * 1024;
        }
    }
    return -1;
}

bool Proc::canReadIo(qint64 pid)
{
    return !readFile(pid, "io").isEmpty();
}

QList<qint64> Proc::threads(qint64 pid)
{
    QList<qint64> ids;
    const auto names = QDir(u"/proc/%1/task"_s.arg(pid)).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &name : names) {
        ids.append(name.toLongLong());
    }
    return ids;
}

double Proc::uptime()
{
    QFile file(u"/proc/uptime"_s);
    return file.open(QIODevice::ReadOnly) ? file.readAll().split(' ').constFirst().toDouble() : 0;
}

double Proc::ticksPerSecond()
{
    static const double ticks = double(sysconf(_SC_CLK_TCK));
    return ticks;
}

qint64 Proc::ticksNow()
{
    return qint64(uptime() * ticksPerSecond());
}

double Proc::suspended()
{
    timespec all{};
    timespec awake{};
    clock_gettime(CLOCK_MONOTONIC, &awake);
    clock_gettime(CLOCK_BOOTTIME, &all);
    return double(all.tv_sec - awake.tv_sec) + double(all.tv_nsec - awake.tv_nsec) / 1e9;
}

namespace
{
QByteArray line(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().trimmed() : QByteArray();
}

// "0-3,8": the kernel's way to write a list
QList<int> numbers(const QByteArray &text)
{
    QList<int> list;
    const auto parts = text.split(',');
    for (const QByteArray &part : parts) {
        bool ok = false;
        const int first = part.left(part.contains('-') ? part.indexOf('-') : part.size()).toInt(&ok);
        const int last = part.contains('-') ? part.mid(part.indexOf('-') + 1).toInt() : first;
        for (int number = first; ok && number <= last; ++number) {
            list.append(number);
        }
    }
    return list;
}
}

namespace
{
QString &devices()
{
    static QString folder = QStringLiteral("/sys/devices");
    return folder;
}
}

void Proc::setDevicesFolder(const QString &folder)
{
    devices() = folder;
}

QList<Core> Proc::cores()
{
    // (some computers switch cores off and on while they work)
    static QByteArray before;
    static QList<Core> all;
    const QString folder = devices() + QStringLiteral("/system/cpu/");
    const QByteArray now = line(folder + QStringLiteral("online"));
    const QByteArray state = folder.toUtf8() + now;
    if (state == before) {
        return all;
    }
    // Intel's processors with two kinds of cores, since the 12th generation: each kind counts its events by itself.
    // (The ones that save most of all, on the side, are of a third kind on some.)
    QList<int> saving = numbers(line(devices() + QStringLiteral("/cpu_atom/cpus")));
    saving += numbers(line(devices() + QStringLiteral("/cpu_lowpower/cpus")));
    QMap<int, Core> byFirst; // (by its first thread, that is also the order people see everywhere)
    const auto online = numbers(now);
    for (const int cpu : online) {
        const auto together = numbers(line(folder + QStringLiteral("cpu%1/topology/thread_siblings_list").arg(cpu)));
        Core &core = byFirst[together.isEmpty() ? cpu : together.constFirst()];
        core.cpus.append(cpu);
        core.saving = saving.contains(cpu);
    }
    before = state;
    all = byFirst.values();
    std::stable_partition(all.begin(), all.end(), [](const Core &core) {
        return !core.saving;
    });
    const auto fast = std::count_if(all.cbegin(), all.cend(), [](const Core &core) {
        return !core.saving;
    });
    const bool kinds = fast > 0 && fast < all.size();
    for (int i = 0; i < all.size(); ++i) {
        all[i].name = kinds ? (i < fast ? QStringLiteral("P%1").arg(i + 1) : QStringLiteral("E%1").arg(i + 1 - fast)) : QString::number(i + 1);
    }
    return all;
}

QStringList Proc::mountPoints(const QByteArray &mountinfo)
{
    // "36 35 98:0 /root /mount/point rw,noatime master:1 - ext4 /dev/sda2 rw": spaces and the like as \040
    const auto plain = [](const QByteArray &text) {
        QByteArray result;
        for (qsizetype i = 0; i < text.size(); ++i) {
            bool octal = false;
            const int code = text[i] == '\\' ? text.mid(i + 1, 3).toInt(&octal, 8) : 0;
            result += octal ? char(code) : text[i];
            i += octal ? 3 : 0;
        }
        return result;
    };
    QStringList points;
    QSet<QByteArray> devices;
    const auto lines = mountinfo.split('\n');
    for (const QByteArray &line : lines) {
        const auto split = line.indexOf(" - ");
        const auto before = line.left(split).split(' ');
        const auto after = line.mid(split + 3).split(' ');
        if (split < 0 || before.size() < 5 || after.size() < 2) {
            continue;
        }
        const QByteArray &type = after[0];
        // (ZFS has no device of its own: the pool's name is before the first bar)
        const QByteArray device = type == "zfs" ? "zfs:" + after[1].split('/').constFirst() : after[1];
        if ((!device.startsWith("/dev/") && type != "zfs") || device.startsWith("/dev/loop") || device == "/dev/fuse" || type == "squashfs" || type == "erofs" || type == "iso9660"
            || type == "udf" || devices.contains(device)) {
            continue;
        }
        devices.insert(device);
        points.append(QFile::decodeName(plain(before[4])));
    }
    return points;
}

QList<int> Proc::possibleCpus()
{
    static const QList<int> all = numbers(line(QStringLiteral("/sys/devices/system/cpu/possible")));
    return all;
}
