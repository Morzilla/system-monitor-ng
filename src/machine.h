/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// The computer as a whole: processor, memory, disk, network and graphics over the last minute, from the sensors of
// Plasma (ksystemstats). Only what a sensor really gives is shown: a card or a detail without one is left out.
#pragma once

#include "hardware.h"

#include <QList>
#include <QObject>
#include <QVariant>
#include <qqmlintegration.h>

#include <map>
#include <memory>
#include <optional>

namespace KSysGuard
{
class Sensor;
class SensorQuery;
}

/** the last minute of a figure, one value every update */
class History
{
public:
    static constexpr int Interval = 2; // seconds, a little over: 2.2 with the work and the pause in between
    static constexpr int Length = 28;

    void add(double value);
    const QList<double> &values() const
    {
        return m_values;
    }

private:
    QList<double> m_values;
};

class Machine : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("the monitor has one")
    Q_PROPERTY(QVariantList cards READ cards NOTIFY updated)
    Q_PROPERTY(QVariantMap current READ current NOTIFY updated)
    Q_PROPERTY(QString chosen READ chosen WRITE setChosen NOTIFY updated)
    /** the page with the details is open: only then the sensors for them are asked for */
    Q_PROPERTY(bool detailed READ detailed WRITE setDetailed NOTIFY updated)
    /** the service with the sensors does not answer */
    Q_PROPERTY(bool silent READ silent NOTIFY updated)
    /** the processor's graph, one for each of its cores instead of one for all */
    Q_PROPERTY(bool byCore READ byCore WRITE setByCore NOTIFY updated)
    /** and there a graph for each thread, instead of a core's two in one */
    Q_PROPERTY(bool byThread READ byThread WRITE setByThread NOTIFY updated)
    /** each graph: {name, saving, thread, threads: [{now, value, values}]}; the big cores first, where there are two
        kinds. "thread" is 1 or 2 where a core's threads have a graph each, or else 0 */
    Q_PROPERTY(QVariantList cores READ cores NOTIFY updated)
    /** what the makers call a core doing two things at a time: "Hyper-Threading", "SMT", or empty if it does not */
    Q_PROPERTY(QString twoThreads READ twoThreads CONSTANT)
    /** there are big cores and saving ones */
    Q_PROPERTY(bool twoKinds READ twoKinds CONSTANT)
    /** the chosen part's graph has a line for each way (reading and writing, receiving and sending), or one for both */
    Q_PROPERTY(bool separate READ separate WRITE setSeparate NOTIFY updated)
    Q_PROPERTY(QString summary READ summary NOTIFY updated)

public:
    explicit Machine(QObject *parent = nullptr);
    ~Machine() override;

    /** once every History::Interval, by the list's own clock, so that there is only one */
    void tick(int processCount);

    QVariantList cards() const;
    QVariantMap current() const;
    QString chosen() const;
    void setChosen(const QString &id);
    bool detailed() const;
    void setDetailed(bool detailed);
    bool silent() const;
    bool byCore() const;
    void setByCore(bool byCore);
    bool byThread() const;
    void setByThread(bool byThread);
    QVariantList cores() const;
    QString twoThreads() const;
    bool twoKinds() const;
    bool separate() const;
    void setSeparate(bool separate);
    QString summary() const;

    /** nobody is looking: the sensors are let go */
    void setResting(bool resting);

    /** nothing when there is no sensor for it */
    std::optional<double> cpu() const; // percent
    std::optional<double> memoryUsed() const; // 0…1
    /** the files kept in memory, that make room as soon as a program needs it; bytes */
    std::optional<double> memoryCache() const;
    double memoryTotal() const;
    std::optional<double> disk() const; // bytes a second
    std::optional<double> network() const;
    std::optional<double> gpu() const; // percent

Q_SIGNALS:
    void updated();

private:
    struct Metric;
    struct Card {
        QString id{};
        QString name{};
        QString title{};
        QString model{};
        Hardware::Name hardware{};
        QString color{};
        QString now{};
        QString sub{};
        double top = 100; // the value at the upper edge of the graph
        QString topText{};
        bool ready = false;
        History history{};
        // what it is made of, where the graph can show it: two lines in one
        struct Part {
            QString name{};
            QString now{};
            History history{};
        };
        QList<Part> parts{};
        bool separate = true;
    };

    struct Thread {
        QString sensor{};
        QString now{};
        double value = 0;
        bool ready = false;
        History history{};
    };

    struct CoreUse {
        QString name{};
        bool saving = false;
        QList<int> threads{}; // in m_cpuThreads
    };

    void look();
    void sensorsFound(const QStringList &ids);
    QString networkSignature() const;
    std::optional<double> value(const QString &id) const;
    std::optional<double> sum(const QStringList &ids) const;
    std::optional<double> warm(const QString &id) const;
    QString text(const QString &id) const;
    void want(const QString &id, bool onlyDetailed = false);
    Card *card(const QString &id);
    void updateCards();
    QVariantList facts(const QString &id) const;

    std::map<QString, std::unique_ptr<Metric>> m_metrics;
    std::unique_ptr<KSysGuard::SensorQuery> m_query;
    QList<Card> m_cards;
    QList<Thread> m_cpuThreads;
    QList<CoreUse> m_coreUse;
    bool m_intel = false;
    bool m_byCore = false;
    bool m_byThread = false;
    Hardware::Name m_networkCard;
    QStringList m_diskReads, m_diskWrites, m_downloads, m_uploads, m_received, m_sent;
    QString m_wifi; // the wireless device's sensors, if there is one
    QString m_diskHeat;
    QString m_gpu; // "gpu/gpu0"
    QString m_signature;
    QString m_chosen;
    QString m_cpuModel;
    int m_cores = 0;
    int m_threads = 0;
    int m_processes = 0;
    int m_ticks = 0;
    int m_lookAgain = 0;
    bool m_detailed = false;
    bool m_resting = false;
    bool m_startAgain = false; // the last minute has a hole in it
};
