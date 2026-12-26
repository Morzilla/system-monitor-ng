/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// The computer as a whole: processor, memory, disk, network and graphics over the last minute, from the sensors of
// Plasma (ksystemstats). Only what a sensor really gives is shown: a card or a detail without one is left out.
#pragma once

#include "hardware.h"
#include "history.h"
#include "procinfo.h"
#include "software.h"

#include <QElapsedTimer>
#include <QList>
#include <QObject>
#include <QTimer>
#include <QVariant>
#include <qqmlintegration.h>

#include <array>
#include <map>
#include <memory>
#include <optional>

namespace KSysGuard
{
class Sensor;
class SensorQuery;
}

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
    Q_PROPERTY(QString twoThreads READ twoThreads NOTIFY updated)
    /** there are big cores and saving ones */
    Q_PROPERTY(bool twoKinds READ twoKinds NOTIFY updated)
    /** the chosen part's graph has a line for each way (reading and writing, receiving and sending), or one for both */
    Q_PROPERTY(bool separate READ separate WRITE setSeparate NOTIFY updated)
    /** milliseconds between two values of the graphs, one of Paces. The list of the processes has its own clock */
    Q_PROPERTY(int pace READ pace WRITE setPace NOTIFY updated)
    /** the graphs flow without a pause between two values: at the fastest pace only */
    Q_PROPERTY(bool flowing READ flowing WRITE setFlowing NOTIFY updated)
    /** how far apart the values of the graphs in sight are, as a part of their height: what is flat all along looks the
        same when it moves. 1 until there is a whole minute of them */
    Q_PROPERTY(double span READ span NOTIFY updated)
    /** how many values a graph has in a minute */
    Q_PROPERTY(int length READ length NOTIFY updated)
    /** what the computer is called, or empty */
    Q_PROPERTY(QString name READ name CONSTANT)
    /** the distribution: {value, tip} */
    Q_PROPERTY(QVariantMap system READ system CONSTANT)
    /** what it is made of and what runs on it, only what is known: {name, value, tip} */
    Q_PROPERTY(QVariantList about READ about NOTIFY aboutChanged)

public:
    static constexpr std::array Paces{500, 1000, 2000}; // (the service itself measures twice a second)
    /** the mean over the time between two looks of the list, or between two values of the graphs */
    enum class Over { List, Graph };

    explicit Machine(QObject *parent = nullptr);
    ~Machine() override;

    /** once every History::Interval, with the list: its shares and the machine's are over the same time */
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
    int pace() const;
    void setPace(int pace);
    bool flowing() const;
    void setFlowing(bool flowing);
    double span() const;
    int length() const;
    QString name() const;
    QVariantMap system() const;
    QVariantList about() const;

    /** called() after so many milliseconds. (A Timer of QML's has the window painted again each time it is started.) */
    Q_INVOKABLE void callIn(int ms);

    /** nobody is looking: the graphs go on for a while, unseen, and then the sensors are let go */
    void setResting(bool resting);

    /** nothing when there is no sensor for it */
    std::optional<double> cpu(Over over = Over::List) const; // percent
    std::optional<double> memoryUsed(Over over = Over::List) const; // 0…1
    /** the files kept in memory, that make room as soon as a program needs it; bytes */
    std::optional<double> memoryCache(Over over = Over::List) const;
    double memoryTotal(Over over = Over::List) const;
    std::optional<double> disk(Over over = Over::List) const; // bytes a second
    std::optional<double> network(Over over = Over::List) const;
    std::optional<double> gpu(Over over = Over::List) const; // percent

Q_SIGNALS:
    void updated();
    void chosenChanged();
    void aboutChanged();
    /** the graphs have a new value each */
    void drawn();
    void called();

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
        QString device{}; // of a graphics card: "gpu/gpu0"
        QString folder{}; // and the same in /sys
        double share = 1; // see Hardware::graphicsShare
        double fastest = 0; // MHz, or 0 when it is not known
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

    Q_SLOT void sensorGone(const QString &id); // (by its name, from the bus)
    void look();
    void sensorsFound(const QStringList &ids);
    /** the sensors there always are */
    void wantUsual();
    void makeCores();
    void findCards(const QSet<QString> &all, QStringList devices);
    /** the service with the sensors has gone, or come (again): all of them are asked for anew */
    void askAgain();
    QString deviceSignature() const;
    /** it has been measured long enough since it was last asked for */
    bool fresh(const QString &id) const;
    std::optional<double> value(const QString &id, Over over = Over::Graph) const;
    std::optional<double> sum(const QStringList &ids, Over over = Over::Graph) const;
    std::optional<double> warm(const QString &id) const;
    QString text(const QString &id) const;
    void want(const QString &id, bool onlyDetailed = false);
    Card *card(const QString &id);
    void letGo();
    std::optional<double> busy(const Card &graphics, Over over) const;
    /** in MHz: from the kernel where it says it, or else from the sensor */
    std::optional<double> speed(const Card &graphics) const;
    double topOf(const Card &one) const;
    void updateStorage();
    void draw();
    void updateCards();
    void startAgain();
    void updateAbout();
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
    QString m_gpu; // "gpu/gpu0", the first one
    QString m_signature;
    QString m_chosen;
    QString m_cpuModel;
    const QString m_name = Software::computer();
    const Software::Name m_system = Software::distribution();
    const Software::Name m_kernel = Software::kernel();
    const QString m_plasma = Software::plasma();
    QVariantList m_about;
    struct Storage {
        double total = 0;
        double used = 0;
        double free = 0;
    } m_storage;
    QElapsedTimer m_storageRead;
    QList<Core> m_known; // the cores the graphs are of
    QTimer m_draw;
    QTimer m_askAgain;
    QTimer m_lookSoon;
    QTimer m_letGo;
    QTimer m_call;
    int m_pace = 500;
    bool m_flowing = false;
    int m_cores = 0;
    int m_threads = 0;
    int m_processes = 0;
    int m_ticks = 0;
    int m_lookAgain = 0;
    bool m_detailed = false;
    bool m_resting = false;
    bool m_startAgain = false; // the last minute has a hole in it
    double m_suspended = Proc::suspended();
};
