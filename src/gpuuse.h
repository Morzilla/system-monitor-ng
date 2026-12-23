/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// How much of the graphics card each process uses, from what the kernel's drivers write in /proc/PID/fdinfo for every
// open graphics device. libksysguard has this too, but looks through all the open files of all the processes every
// time, which was a third of all this program cost: here only the few that hold such a device are read, and the
// others are looked through now and then.
#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QHash>
#include <QList>

#include <optional>

/** one opening of the device, as its fdinfo tells it */
struct GpuClient {
    QByteArray id; // the device and the number of the client on it: several files may be the same one
    struct Engine {
        double busy = 0; // nanoseconds, or cycles
        double total = 0; // cycles gone by; 0 when busy is in nanoseconds
    };
    QHash<QByteArray, Engine> engines;
};

class GpuUse
{
public:
    /** empty when the driver does not tell */
    static std::optional<GpuClient> parse(const QByteArray &fdinfo);
    /** how busy it kept each engine between two readings @p nanoseconds apart, in percent, by device and engine */
    static QHash<QByteArray, double> shares(const QHash<QByteArray, GpuClient> &before, const QHash<QByteArray, GpuClient> &now, double nanoseconds);

    /** a new round: the time of the readings that follow */
    void begin();
    /** the use since the round before; @p search whether to look for devices it may have opened since */
    QHash<QByteArray, double> read(qint64 pid, qint64 startTime, bool search);
    void end();

    /** the driver has told of someone, at least once */
    bool known() const
    {
        return m_known;
    }

private:
    struct Holder {
        qint64 startTime = 0;
        QList<QByteArray> files; // of fdinfo
        QHash<QByteArray, GpuClient> clients;
        double at = 0;
        bool seen = false;
    };
    QHash<qint64, Holder> m_holders;
    QElapsedTimer m_clock;
    bool m_known = false;
};
