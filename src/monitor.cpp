/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "monitor.h"

#include "export.h"
#include "format.h"

#include <KUser>

#include <processcore/process_controller.h>

#include <QBuffer>
#include <QClipboard>
#include <QCollator>
#include <QCoreApplication>
#include <QDBusPendingCall>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QEvent>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <QThread>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <csignal>
#include <numeric>
#include <tuple>

#include <unistd.h>

using namespace Qt::StringLiterals;
using KSysGuard::ProcessDataModel;

namespace
{
// libksysguard's figures, in the order of the source's columns
enum Column {
    PidColumn,
    ParentColumn,
    UidColumn,
    RealUidColumn,
    NameColumn,
    CommandColumn,
    StartColumn,
    UserTimeColumn,
    SystemTimeColumn,
    OwnMemoryColumn,
    ReadColumn,
    WriteColumn,
    ReceivedColumn,
    SentColumn,
    GpuColumn,
    GpuMemoryColumn,
};
const QStringList wantedAttributes{
    u"pid"_s,
    u"parentPid"_s,
    u"euid"_s,
    u"uid"_s,
    u"name"_s,
    u"command"_s,
    u"startTime"_s,
    u"userTime"_s,
    u"sysTime"_s,
    u"vmURSS"_s,
    u"ioCharactersActuallyReadRate"_s,
    u"ioCharactersActuallyWrittenRate"_s,
    u"netInbound"_s,
    u"netOutbound"_s,
    u"gpu_usage"_s,
    u"gpu_memory"_s,
};

// the figure at which a cell is as coloured as it gets
constexpr std::array<double, FigureCount> fullHeat{30, 2500 * Format::MiB, 15 * Format::MiB, 10 * Format::MiB, 30};

// something is heavy from a quarter of the whole processor on, for a few updates running, and until it is well below
constexpr double Heavy = 25;
constexpr double NoLongerHeavy = 18;
constexpr int HeavyUpdates = 4; // (about seven seconds)
constexpr int LightUpdates = 2;
constexpr double MemoryFull = 0.90;
constexpr qint64 PatienceMs = 8000;
constexpr int GoneMs = 8000; // that a row of something ended keeps its place while the list is held
constexpr qint64 ForcedPatienceMs = 3000;
// what no app answers for is spoken of when it is at least this much, and this part of the whole
constexpr std::array<double, FigureCount> fullRest{3, 0, 0.5 * Format::MiB, 0.1 * Format::MiB, 3};
constexpr double RestPart = 0.15;
constexpr int RestUpdates = 4;
const QString shortKey = u"rest:cpu"_s; // the row of the short commands

// "a third of the processor"
QString partOf(double percent)
{
    if (percent >= 90) {
        return t("almost all of the", "quasi tutto il");
    }
    if (percent >= 70) {
        return t("three quarters of the", "tre quarti del");
    }
    if (percent >= 58) {
        return t("two thirds of the", "due terzi del");
    }
    if (percent >= 42) {
        return t("half of the", "metà del");
    }
    if (percent >= 29) {
        return t("a third of the", "un terzo del");
    }
    return t("a quarter of the", "un quarto del");
}

// the figure of a part of the performance page
int partIndex(const QString &id)
{
    static const QStringList ids{u"cpu"_s, u"memory"_s, u"disk"_s, u"network"_s, u"gpu"_s};
    return int(ids.indexOf(id.section(u':', 0, 0))); // (a second graphics card is "gpu:1")
}

QString processKey(const ProcessFacts &facts)
{
    return u"pid:%1:%2"_s.arg(facts.pid).arg(facts.startTime);
}
}

void Monitor::Figures::add(const Figures &other)
{
    for (int i = 0; i < FigureCount; ++i) {
        if (other.known[i]) {
            value[i] += other.value[i];
            known[i] = true;
        }
        partial[i] = partial[i] || other.partial[i] || !other.known[i];
    }
    for (auto it = other.engines.cbegin(); it != other.engines.cend(); ++it) {
        engines[it.key()] += *it;
    }
    if (!engines.isEmpty()) {
        value[Gpu] = *std::max_element(engines.cbegin(), engines.cend());
    }
}

Monitor::Monitor(QObject *parent)
    : QObject(parent)
    , m_me(getuid())
{
    m_uptime.start();
    m_clock.start();
    m_source.setFlatList(true);
    QStringList attributes = wantedAttributes;
    if (!QFile::exists(u"/dev/nvidiactl"_s)) {
        // (the kernel's own drivers are read by GpuUse, at a tenth of the cost)
        attributes.removeAll(u"gpu_usage"_s);
        attributes.removeAll(u"gpu_memory"_s);
    }
    m_source.setEnabledAttributes(attributes);
    m_attributes = m_source.enabledAttributes();

    // The source has a clock of its own, and tells by its changes when it has read the processes again: look right
    // after, once they are all in. Its clock runs a little fast at times, and then the source finds that it is too
    // early and leaves one update out: started again a moment after each update it never does. Without any news, the
    // timer looks for the rest (what has a window, the sensors).
    m_refresh.setSingleShot(true);
    connect(&m_refresh, &QTimer::timeout, this, &Monitor::refresh);
    m_restart.setSingleShot(true);
    m_restart.setInterval(150);
    connect(&m_restart, &QTimer::timeout, this, [this] {
        m_source.setEnabled(false);
        m_source.setEnabled(true);
    });
    connect(&m_source, &QAbstractItemModel::dataChanged, this, [this] {
        if (!m_news) {
            m_news = true;
            m_refresh.start(0);
        }
    });
    connect(&m_machine, &Machine::chosenChanged, this, &Monitor::topChanged);
    connect(&m_sessions, &Sessions::changed, this, &Monitor::updatePeople);
    connect(&m_admin, &Admin::stateChanged, this, [this] {
        // (a question about a piece of the system has nobody left to do what it asks)
        if (m_admin.state() == Admin::State::Off) {
            if (m_asked.system) {
                forgetForceClose();
            }
            if (m_coresAsked.system) {
                forgetCores();
            }
        }
        Q_EMIT adminChanged();
        Q_EMIT chosenChanged();
    });
    connect(&m_admin, &Admin::failed, this, [this](bool refused) {
        say(refused ? t("Without the password the pieces of the system stay as they are.", "Senza la password, i processi di sistema restano come sono.")
                    : t("The administrator's password was not accepted, or it could not be asked for.", "La password di amministratore non è stata accettata, oppure non è stato possibile chiederla."));
    });
    m_reader.setMaxThreadCount(1);
    refresh();
}

Monitor::~Monitor()
{
    *m_over = true;
    m_reader.waitForDone();
}

QWindow *Monitor::window() const
{
    return m_window;
}

void Monitor::setWindow(QWindow *window)
{
    if (m_window == window) {
        return;
    }
    if (m_window) {
        m_window->removeEventFilter(this);
    }
    m_window = window;
    if (m_window) {
        m_window->installEventFilter(this);
    }
    Q_EMIT windowChanged();
    Q_EMIT pixelsChanged();
}

double Monitor::pixels() const
{
    return m_window ? m_window->devicePixelRatio() : 1;
}

bool Monitor::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_window && event->type() == QEvent::Expose) {
        // (the window sees the event only after this)
        QTimer::singleShot(0, this, &Monitor::restUnseen);
    } else if (watched == m_window && event->type() == QEvent::DevicePixelRatioChange) {
        QTimer::singleShot(0, this, &Monitor::pixelsChanged);
    }
    return QObject::eventFilter(watched, event);
}

void Monitor::restUnseen()
{
    // (what was asked to close is followed to its end)
    setResting(m_window && !m_window->isExposed() && m_closing.isEmpty());
}

// Minimised, or wholly out of sight: nobody reads the figures, and reading them costs.
void Monitor::setResting(bool resting)
{
    if (m_resting == resting) {
        return;
    }
    m_resting = resting;
    m_machine.setResting(resting);
    m_sessions.setResting(resting);
    if (resting) {
        m_restingSince = m_uptime.elapsed();
        m_refresh.stop();
        m_restart.stop();
        m_source.setEnabled(false);
        return;
    }
    if (m_uptime.elapsed() - m_restingSince > 6000) {
        startAgain();
    }
    // (the next look is at the source's next reading: the one it still holds is from before)
    m_news = false;
    m_source.setEnabled(true);
    m_refresh.start(3000 * History::Interval);
}

void Monitor::startAgain()
{
    m_updates = 0;
    for (Process &p : m_processes) {
        p.ticks = -1;
        p.cpu = p.memory = History();
    }
    for (App &app : m_apps) {
        app.cpu = app.memory = History();
        app.heavyFor = app.lightFor = 0;
    }
    m_gaps = {};
    m_rest = {};
}

double Monitor::least(int figure)
{
    return figure == Memory ? 0 : figure == Cpu || figure == Gpu ? Format::Least : Format::Least * Format::MiB;
}

RowModel *Monitor::rows()
{
    return &m_rows;
}

Machine *Monitor::machine()
{
    return &m_machine;
}

// (a share of the processor needs two looks)
bool Monitor::ready() const
{
    return m_updates > 1;
}

bool Monitor::columnKnown(int figure) const
{
    return figure == Network ? m_networkKnown : figure == Gpu ? m_gpuKnown : true;
}

void Monitor::refresh()
{
    // (this program's clocks stand still with the computer: what comes before a suspension is not of the last minute)
    if (const double suspended = Proc::suspended(); suspended - m_suspended > 1) {
        m_suspended = suspended;
        startAgain();
    }
    // (the shares of the processor are over the time between two readings of the source, not between two looks)
    double elapsed = 0;
    if (m_news || m_updates == 0) {
        elapsed = double(m_clock.nsecsElapsed()) / 1e9;
        m_clock.restart();
        m_restart.start();
    }
    m_news = false;
    ++m_updates;
    readProcesses(elapsed);
    measureMemory();
    makeApps();
    m_machine.tick(int(m_processes.size()));
    updateRest();
    updateNotice();
    if (m_day != QDate::currentDate()) {
        updatePeople(); // (today is yesterday now)
    }
    if (!m_closing.isEmpty()) {
        watchClosing();
        if (m_closing.isEmpty()) {
            // (it was only kept awake by this)
            QTimer::singleShot(0, this, &Monitor::restUnseen);
        }
    }
    watchAsked();
    followCores();
    buildRows();
    m_refresh.start(3000 * History::Interval);
    Q_EMIT updated();
    Q_EMIT topChanged();
    Q_EMIT chosenChanged();
}

void Monitor::readProcesses(double elapsed)
{
    std::array<int, 16> column{};
    for (int i = 0; i < int(column.size()); ++i) {
        column[i] = int(m_attributes.indexOf(wantedAttributes[i]));
    }
    const auto read = [this, &column](int row, Column which) {
        return column[which] < 0 ? QVariant() : m_source.data(m_source.index(row, column[which]), ProcessDataModel::Value);
    };
    const double whole = elapsed * Proc::ticksPerSecond() * std::max(1L, sysconf(_SC_NPROCESSORS_ONLN)) / 100; // (not the ones this program may use)
    const qint64 self = QCoreApplication::applicationPid();
    const double uptime = Proc::uptime();

    QSet<qint64> present;
    bool helper = false;
    bool gpuSeen = false;
    m_gpuUse.begin();
    const int count = m_source.rowCount();
    for (int row = 0; row < count; ++row) {
        const qint64 pid = read(row, PidColumn).toLongLong();
        const qint64 startTime = read(row, StartColumn).toLongLong();
        if (pid <= 0) {
            continue;
        }
        present.insert(pid);
        Process &p = m_processes[pid];
        if (p.facts.pid == 0 || p.facts.startTime != startTime) {
            p = Process();
            p.facts.pid = pid;
            p.facts.startTime = startTime;
            p.facts.uid = read(row, UidColumn).toLongLong();
            p.facts.realUid = read(row, RealUidColumn).toLongLong();
            p.key = processKey(p.facts);
        }
        ProcessFacts &facts = p.facts;
        facts.ppid = read(row, ParentColumn).toLongLong();
        const bool look = p.age < 5 || (p.age + pid) % 30 == 0;
        const bool kernel = facts.ppid == 2 || pid == 2;
        QString cgroup;
        if (look && !kernel) {
            // (the source still has the ones that have just ended: with no unit any more they would look like
            // commands of a session)
            cgroup = Proc::cgroup(pid);
            const auto now = Proc::stat(pid);
            if (!now || now->state == 'Z' || now->startTime != startTime) {
                present.remove(pid);
                continue;
            }
        }
        // What a process is can still change in its first moments (it starts as a copy of its parent, runs another
        // program, is moved to its unit), and hardly ever after.
        if (look) {
            facts.uid = read(row, UidColumn).toLongLong();
            facts.realUid = read(row, RealUidColumn).toLongLong();
            facts.name = Names::withoutArguments(read(row, NameColumn).toString());
            facts.command = read(row, CommandColumn).toString();
            if (!kernel) {
                facts.cgroup = cgroup;
                facts.exe = facts.uid == m_me ? Proc::exe(pid) : QString();
                p.readable = facts.uid == m_me && Proc::canReadIo(pid);
                // (libksysguard keeps the first name it saw, which is the shell's when that became another program)
                if (const QString now = Proc::name(pid); !now.isEmpty() && !facts.name.startsWith(now) && !now.startsWith(facts.name)) {
                    facts.name = now;
                }
            }
            p.name = Names::process(facts.name, facts.command);
        }
        ++p.age;

        const qint64 ticks = read(row, UserTimeColumn).toLongLong() + read(row, SystemTimeColumn).toLongLong();
        if (elapsed > 0) {
            double used = 0;
            if (p.ticks >= 0) {
                used = double(ticks - p.ticks);
            } else if (m_updates > 1 && uptime - double(startTime) / Proc::ticksPerSecond() < elapsed * 1.5) {
                used = double(ticks); // (born since the last look)
            }
            p.ticks = ticks;
            p.figures.value[Cpu] = std::clamp(used / whole, 0.0, 100.0);
        }
        p.figures.known[Cpu] = true;

        p.ownMemory = read(row, OwnMemoryColumn).toLongLong() * 1024;

        // (the network's helper cannot be read because of its permission, but it is this program's own, and only listens)
        p.told = p.readable;
        if (facts.ppid == self && facts.name.startsWith("ksgrd_network"_L1)) {
            helper = p.told = true;
        }
        // The disk, network and GPU figures of what is not one's own cannot be read: unknown, not zero.
        p.figures.value[Disk] = read(row, ReadColumn).toDouble() + read(row, WriteColumn).toDouble();
        p.figures.known[Disk] = p.told;
        p.figures.value[Network] = read(row, ReceivedColumn).toDouble() + read(row, SentColumn).toDouble();
        // (a program opens the graphics card when it starts, or hardly ever)
        const bool search = p.age < 4 || (p.age + pid) % 12 == 0;
        p.figures.engines = p.readable ? m_gpuUse.read(pid, startTime, search) : QHash<QByteArray, double>();
        if (const double told = read(row, GpuColumn).toDouble(); told > 0) {
            p.figures.engines.insert("nvidia", told);
        }
        p.figures.value[Gpu] = p.figures.engines.isEmpty() ? 0 : *std::max_element(p.figures.engines.cbegin(), p.figures.engines.cend());
        gpuSeen = gpuSeen || p.figures.value[Gpu] > 0 || read(row, GpuMemoryColumn).toDouble() > 0;
    }
    m_processes.removeIf([&present](const auto &item) {
        return !present.contains(item.key());
    });

    // The network is measured by a small helper that needs a special permission: where it does not run, nobody knows.
    m_networkKnown = helper;
    // The driver of the graphics card may not tell who uses it.
    m_gpuUse.end();
    m_gpuKnown = m_gpuKnown || gpuSeen || m_gpuUse.known();
    for (Process &p : m_processes) {
        p.figures.known[Network] = m_networkKnown && p.told;
        p.figures.known[Gpu] = m_gpuKnown && p.told;
    }
}

// Memory: the PSS, where what several processes share is split among them, so that an app with twenty processes is
// not counted twenty times over and the sum makes sense. Reading it costs the kernel a walk through all the memory of
// the process, so it is read again only now and then or when the process has changed; in between it follows the
// memory the process has to itself, which costs nothing. Of other users' processes only the latter can be read.
// It is read in a thread of its own: of all the processes it takes the best part of a second.
void Monitor::measureMemory()
{
    constexpr int AtOnce = 20;
    constexpr int OldAfter = 30;
    for (Process &p : m_processes) {
        ++p.pssAge;
    }
    if (m_readingMemory) {
        addMemory();
        return;
    }
    QList<Process *> due;
    for (Process &p : m_processes) {
        const qint64 change = std::abs(p.ownMemory - p.ownAtPss);
        if (p.readable && (p.pss < 0 || p.pssAge > OldAfter || change > std::max<qint64>(p.pss / 10, qint64(8 * Format::MiB)))) {
            due.append(&p);
        }
    }
    // (never read first, then the longest ago; the first time all of them, or the figures would crawl up)
    std::sort(due.begin(), due.end(), [](const Process *a, const Process *b) {
        return (a->pss < 0) != (b->pss < 0) ? a->pss < 0 : a->pssAge > b->pssAge;
    });
    if (m_memoryKnown && due.size() > AtOnce) {
        due.resize(AtOnce);
    }
    struct Reading {
        ProcessId process;
        qint64 own = 0;
        qint64 pss = -1;
    };
    QList<Reading> readings;
    for (Process *p : std::as_const(due)) {
        readings.append({{p->facts.pid, p->facts.startTime}, p->ownMemory});
        p->pssAge = 0;
    }
    if (!readings.isEmpty()) {
        m_readingMemory = true;
        m_reader.start([this, over = m_over, readings]() mutable {
            for (Reading &reading : readings) {
                if (*over) {
                    return;
                }
                reading.pss = Proc::pss(reading.process.pid);
            }
            // (the destructor waits for this thread, and what is queued for a dead object is dropped)
            QMetaObject::invokeMethod(this, [this, readings] {
                for (const Reading &reading : readings) {
                    const auto p = m_processes.find(reading.process.pid);
                    if (p != m_processes.end() && p->facts.startTime == reading.process.startTime) {
                        p->pss = reading.pss;
                        p->ownAtPss = reading.own;
                    }
                }
                m_readingMemory = false;
                if (!m_memoryKnown) {
                    // the first time they are waited for
                    m_memoryKnown = true;
                    if (!m_resting) {
                        m_refresh.start(0);
                    }
                }
            }, Qt::QueuedConnection);
        });
    }
    addMemory();
}

void Monitor::addMemory()
{
    for (Process &p : m_processes) {
        p.figures.value[Memory] = double(p.pss >= 0 ? std::max<qint64>(0, p.pss + p.ownMemory - p.ownAtPss) : std::max<qint64>(0, p.ownMemory));
        p.figures.known[Memory] = true;
        if (ready()) {
            p.cpu.add(p.figures.value[Cpu]);
        }
        if (m_memoryKnown) {
            p.memory.add(p.figures.value[Memory]);
        }
    }
}

void Monitor::makeApps()
{
    QList<ProcessFacts> facts;
    facts.reserve(m_processes.size());
    for (const Process &p : std::as_const(m_processes)) {
        facts.append(p.facts);
    }
    // (in the order they were started: the first one of an app names it)
    std::sort(facts.begin(), facts.end(), [](const ProcessFacts &a, const ProcessFacts &b) {
        // (one with no start time could not be read whole: it leads nothing)
        const bool known = a.startTime > 0;
        return known != (b.startTime > 0) ? known : a.startTime != b.startTime ? a.startTime < b.startTime : a.pid < b.pid;
    });
    const auto placed = Grouping::place(facts, m_me, m_windows.processes(), m_windows.known(), [this](const QString &id) {
        return m_names.desktopId(id);
    });

    QHash<QString, App> apps;
    QHash<QString, QString> unitOwner; // unit -> the only app in it, or empty
    for (const ProcessFacts &f : std::as_const(facts)) {
        Process &p = m_processes[f.pid];
        const Placement place = placed.value(f.pid);
        p.app = place.key;
        App &app = apps[place.key];
        if (app.key.isEmpty()) {
            if (const auto before = m_apps.constFind(place.key); before != m_apps.constEnd()) {
                app = *before;
                app.pids.clear();
                app.units.clear();
                app.ownUnits.clear();
                app.apart.clear();
                app.figures = Figures();
                app.compilers = 0;
                // (it may have been seen while it was still its launcher)
                if (app.leader == f.pid && p.age < 5) {
                    app.info = m_names.describe(place.key, p.name);
                }
            } else {
                app.key = place.key;
                app.info = m_names.describe(place.key, p.name);
            }
            app.group = place.group;
            app.startTime = f.startTime;
            app.leader = f.pid;
        }
        if (place.unit.app && !place.unit.login && std::none_of(app.units.cbegin(), app.units.cend(), [&place](const Unit &unit) {
                return unit.path == place.unit.path;
            })) {
            app.units.append(place.unit);
        }
        if (const auto it = unitOwner.constFind(place.unit.path); it == unitOwner.constEnd()) {
            unitOwner.insert(place.unit.path, place.key);
        } else if (*it != place.key) {
            unitOwner.insert(place.unit.path, QString());
        }
        app.pids.append(f.pid);
        app.figures.add(p.figures);
        if (Names::isCompiler(f.name)) {
            app.compilers += p.figures.value[Cpu];
        }
    }
    QHash<QString, int> sameName;
    for (const App &app : std::as_const(apps)) {
        ++sameName[app.info.name + u'\n' + app.info.what];
    }
    for (App &app : apps) {
        std::copy_if(app.units.cbegin(), app.units.cend(), std::back_inserter(app.ownUnits), [&](const Unit &unit) {
            return unitOwner.value(unit.path) == app.key;
        });
        if (sameName.value(app.info.name + u'\n' + app.info.what) > 1) {
            const QString id = app.key.section(u':', 1);
            app.apart = app.key.startsWith("unit:"_L1) ? t("service %1", "servizio %1").arg(id) : id;
        }
        if (ready()) {
            app.cpu.add(app.figures.value[Cpu]);
        }
        if (m_memoryKnown) {
            app.memory.add(app.figures.value[Memory]);
        }
    }
    m_apps = apps;
    if (m_updates % 200 == 0) {
        m_order.removeIf([this](const auto &item) {
            return item.key().contains(u':') && !item.key().startsWith("group:"_L1) && !m_apps.contains(item.key());
        });
    }

    // (which windows are open is told a moment after the first figures: it is waited for, but not for ever)
    const bool anyOpen = std::any_of(m_apps.cbegin(), m_apps.cend(), [](const App &app) {
        return app.group == Group::App;
    });
    if (m_chosen.isEmpty() && ready() && (anyOpen || ++m_waitedForOpen > 3)) {
        // the heaviest open app, or if none is open the heaviest of all; when they all rest, the one with most memory
        const App *best = nullptr;
        const auto weight = [](const App &app) {
            return std::tuple(app.group == Group::App, app.figures.value[Cpu], app.figures.value[Memory]);
        };
        for (const App &app : std::as_const(m_apps)) {
            if (app.group != Group::System && (!best || weight(app) > weight(*best))) {
                best = &app;
            }
        }
        if (best) {
            m_chosen = best->key;
            m_picked = false;
        }
    }
}

// The machine's figures are more than the sum of the apps': the short commands that began and ended between two looks,
// and the processes whose figures cannot be read. The mean of a few updates, since the two are not measured at the
// same instant.
void Monitor::updateRest()
{
    if (!ready()) {
        return;
    }
    Figures all;
    for (const App &app : std::as_const(m_apps)) {
        all.add(app.figures);
    }
    const auto &sum = all.value;
    const std::array<std::optional<double>, FigureCount> whole{m_machine.cpu(), std::nullopt, m_machine.disk(), m_machine.network(), m_machine.gpu()};
    for (int i = 0; i < FigureCount; ++i) {
        QList<double> &gaps = m_gaps[i];
        if (!whole[i] || !columnKnown(i)) {
            gaps.clear();
            m_rest[i] = 0;
            continue;
        }
        gaps.append(*whole[i] - sum[i]);
        if (gaps.size() > RestUpdates) {
            gaps.removeFirst();
        }
        const double mean = std::accumulate(gaps.cbegin(), gaps.cend(), 0.0) / double(gaps.size());
        // (once there it stays until it is well below, or it would come and go)
        const double enough = std::max(fullRest[i], *whole[i] * RestPart) * (m_rest[i] > 0 ? 0.6 : 1);
        m_rest[i] = gaps.size() >= RestUpdates - 1 && mean >= enough ? std::min(mean, *whole[i]) : 0;
    }
}

void Monitor::updateNotice()
{
    const App *heaviest = nullptr;
    const App *largest = nullptr;
    for (App &app : m_apps) {
        const double cpu = app.figures.value[Cpu];
        if (cpu >= Heavy) {
            if (++app.heavyFor == 1) {
                // (the look that finds it heavy is at the end of the time it speaks of)
                app.heavySince = m_uptime.elapsed() - 1000 * History::Interval;
                app.heavyBefore = m_updates <= 3;
            }
            app.lightFor = 0;
        } else if (app.heavyFor > 0) {
            // (a pause between two bursts does not end it)
            const bool still = app.heavyFor >= HeavyUpdates && (cpu >= NoLongerHeavy || ++app.lightFor < LightUpdates);
            app.heavyFor = still ? app.heavyFor + 1 : 0;
        }
        if (app.heavyFor >= HeavyUpdates && (!heaviest || cpu > heaviest->figures.value[Cpu])) {
            heaviest = &app;
        }
        if (!largest || app.figures.value[Memory] > largest->figures.value[Memory]) {
            largest = &app;
        }
    }

    m_notice.clear();
    if (heaviest) {
        const double cpu = heaviest->cpu.values().isEmpty() ? 0 : [heaviest] {
            // (the mean of the last ones, or the words would change with every update)
            const auto &values = heaviest->cpu.values();
            const auto last = values.last(std::min<qsizetype>(HeavyUpdates, values.size()));
            return std::accumulate(last.cbegin(), last.cend(), 0.0) / double(last.size());
        }();
        QString why;
        // Only what is known: compilers are told by their name. For the rest, how long it has been going on.
        if (heaviest->compilers > heaviest->figures.value[Cpu] * 0.6) {
            why = t("It is compiling a program: when it is done, everything goes back to normal.", "È una compilazione in corso: quando finisce torna tutto normale.");
        } else {
            const auto seconds = int((m_uptime.elapsed() - heaviest->heavySince) / 1000);
            const QString time = seconds < 60 ? t("%1 seconds", "%1 secondi").arg(seconds) : Format::duration(seconds);
            why = heaviest->heavyBefore ? t("It has been going on for at least %1: it had already begun.", "Va avanti da almeno %1: era già cominciato.").arg(time)
                                        : t("It has been going on for %1.", "Va avanti da %1.").arg(time);
        }
        m_notice = {{u"key"_s, heaviest->key},
                    {u"title"_s, t("%1 is using %2 processor.", "%1 sta usando %2 processore.").arg(heaviest->info.name, partOf(cpu))},
                    {u"text"_s, why}};
    } else if (const auto used = m_machine.memoryUsed(); used && *used >= MemoryFull && largest && m_machine.memoryTotal() > 0) {
        const double share = largest->figures.value[Memory] / m_machine.memoryTotal() * 100;
        m_notice = {{u"key"_s, largest->key},
                    {u"title"_s, t("The memory is almost full.", "La memoria è quasi piena.")},
                    {u"text"_s, t("%1 uses the most: %2, %3% of it.", "%1 è l'app che ne usa di più: %2, il %3%.").arg(largest->info.name, Format::size(largest->figures.value[Memory]), Format::number(share, 0))}};
    }
}

QString Monitor::figureText(int figure, const Figures &figures) const
{
    if ((figure == Cpu && !ready()) || (figure == Memory && !m_memoryKnown)) {
        return u"…"_s;
    }
    if (!columnKnown(figure) || !figures.known[figure]) {
        // (the helpers that measure the network and the graphics start together with this program)
        return !ready() ? u"…"_s : Format::unknown();
    }
    const double value = figures.value[figure];
    if (figures.partial[figure] && value < least(figure)) {
        // (what is known of it is nothing: that is not to say that it uses nothing)
        return Format::unknown();
    }
    const QString more = figures.partial[figure] ? u"≥ "_s : QString();
    switch (figure) {
    case Cpu:
    case Gpu:
        return more + Format::percent(value);
    case Memory:
        return Format::size(value);
    default:
        return more + Format::rate(value);
    }
}

void Monitor::fill(Row &row, const Figures &figures) const
{
    for (int i = 0; i < FigureCount; ++i) {
        row.text[i] = figureText(i, figures);
        const bool known = columnKnown(i) && figures.known[i] && (i != Cpu || ready()) && (i != Memory || m_memoryKnown)
            && !(figures.partial[i] && figures.value[i] < least(i));
        double most = 1;
        if (const auto whole = i == Network ? m_machine.network() : std::nullopt; whole && figures.value[i] > *whole * 1.3) {
            most = 0.6; // (it is traffic inside the computer: nothing to be alarmed at)
        }
        // (in hundredths: a cell is not painted again for a shade nobody can see)
        row.heat[i] = known ? std::round(std::min(most, figures.value[i] / fullHeat[i]) * 100) / 100 : -1;
    }
}

QStringList Monitor::arrange(const QString &scope, QList<Item> items, bool still, const QSet<QString> &alive)
{
    static const QCollator collator = [] {
        QCollator c;
        c.setCaseSensitivity(Qt::CaseInsensitive);
        c.setNumericMode(true);
        return c;
    }();
    const int column = m_sortColumn;
    const bool ascending = m_sortAscending;
    std::sort(items.begin(), items.end(), [column, ascending](const Item &a, const Item &b) {
        if (column >= 0) {
            // As it is shown: what reads as a dash, or as unknown, does not decide the order.
            const auto value = [column](const Item &item) {
                const bool little = item.figures.value[column] < least(column);
                return !item.figures.known[column] || (little && item.figures.partial[column]) ? -1.0 : little ? 0.0 : item.figures.value[column];
            };
            const double x = value(a);
            const double y = value(b);
            if (x != y) {
                return ascending ? x < y : x > y;
            }
        }
        const int names = collator.compare(a.name, b.name);
        if (names != 0) {
            return column < 0 && !ascending ? names > 0 : names < 0;
        }
        return a.key < b.key;
    });
    QStringList order;
    order.reserve(items.size());
    for (const Item &item : std::as_const(items)) {
        order.append(item.key);
    }
    QStringList &before = m_order[scope];
    if (still && m_held && !before.isEmpty()) {
        // Everything stays where it was, also what has ended. What is new takes the place of what ended a while ago, or
        // else goes to the end: with the pointer left there while something is compiled, it would never stop growing.
        const QSet<QString> now(order.cbegin(), order.cend());
        const QSet<QString> old(before.cbegin(), before.cend());
        QStringList fresh;
        std::copy_if(order.cbegin(), order.cend(), std::back_inserter(fresh), [&old](const QString &key) {
            return !old.contains(key);
        });
        QStringList same;
        QSet<QString> kept;
        for (const QString &key : std::as_const(before)) {
            if (now.contains(key)) {
                same.append(key);
                kept.insert(key);
            } else if (!alive.contains(key) && m_lastRows.contains(key)) {
                const auto since = m_goneSince.tryEmplace(key, m_uptime.elapsed()).iterator;
                if (!fresh.isEmpty() && m_uptime.elapsed() - *since > GoneMs) {
                    m_goneSince.erase(since);
                    same.append(fresh.takeFirst());
                    kept.insert(same.constLast());
                } else {
                    same.append(key);
                }
            }
        }
        for (const QString &key : std::as_const(order)) {
            if (!kept.contains(key)) {
                same.append(key);
            }
        }
        order = same;
    }
    before = order;
    return order;
}

bool Monitor::found(const Process &p, const QString &query) const
{
    bool isNumber = false;
    query.toLongLong(&isNumber);
    if (isNumber) {
        return QString::number(p.facts.pid).startsWith(query);
    }
    const auto matches = [&query](const QString &text) {
        return text.contains(query, Qt::CaseInsensitive);
    };
    return matches(p.facts.name) || matches(p.name) || matches(m_apps.value(p.app).info.name);
}

void Monitor::buildRows(bool still)
{
    QList<Row> rows;
    const QString query = m_query.trimmed();
    bool isNumber = false;
    query.toLongLong(&isNumber);
    const auto matches = [&query](const QString &text) {
        return text.contains(query, Qt::CaseInsensitive);
    };
    const auto processMatches = [&](const Process &p) {
        return isNumber ? QString::number(p.facts.pid).startsWith(query) : matches(p.facts.name) || matches(p.name);
    };
    // puts back the row of something that has ended, dimmed
    const auto ended = [this](const QString &key) {
        Row row = m_lastRows.value(key);
        row.gone = true;
        row.expandable = false;
        row.expanded = false;
        row.note = key == shortKey ? t("over", "finiti") : row.kind == Row::AppRow ? t("closed", "chiusa") : t("ended", "terminato");
        row.text.fill(QString());
        row.heat.fill(0);
        return row;
    };

    if (m_detailed) {
        QList<Item> items;
        QHash<QString, const Process *> byKey;
        QSet<QString> alive;
        for (const Process &p : std::as_const(m_processes)) {
            alive.insert(p.key);
            if (query.isEmpty() || found(p, query)) {
                items.append({p.key, p.facts.name, p.figures});
                byKey.insert(p.key, &p);
            }
        }
        const QStringList order = arrange(u"all"_s, items, still, alive);
        for (const QString &key : order) {
            const Process *p = byKey.value(key);
            if (!p) {
                rows.append(ended(key));
                continue;
            }
            const App &app = m_apps[p->app];
            Row row;
            row.key = row.owner = key;
            row.kind = Row::ProcessRow;
            row.name = p->facts.name;
            row.pid = QString::number(p->facts.pid);
            row.note = app.info.name == p->facts.name ? QString() : app.info.name;
            row.icon = app.info.icon;
            fill(row, p->figures);
            rows.append(row);
        }
    } else {
        struct Section {
            Group group;
            QString key;
            QString name;
        };
        const Section sections[] = {
            {Group::App, u"group:apps"_s, t("Open apps", "App aperte")},
            {Group::Background, u"group:background"_s, t("In the background", "In background")},
            {Group::System, u"group:system"_s, t("System", "Sistema")},
        };
        QSet<QString> alive;
        for (const App &app : std::as_const(m_apps)) {
            alive.insert(app.key);
        }
        for (const Section &section : sections) {
            QList<Item> items;
            Figures sum;
            for (const App &app : std::as_const(m_apps)) {
                if (app.group != section.group) {
                    continue;
                }
                const bool found = query.isEmpty() || (!isNumber && (matches(app.info.name) || matches(app.info.what) || matches(app.key.section(u':', 1))))
                    || std::any_of(app.pids.cbegin(), app.pids.cend(), [&](qint64 pid) {
                                       return processMatches(m_processes[pid]);
                                   });
                if (found) {
                    items.append({app.key, app.info.name, app.figures});
                    sum.add(app.figures);
                }
            }
            const int count = int(items.size());
            if (section.group == Group::Background && query.isEmpty() && m_rest[Cpu] > 0) {
                Figures figures;
                figures.value[Cpu] = m_rest[Cpu];
                figures.known.fill(true);
                items.append({shortKey, t("Short commands", "Comandi brevi"), figures});
                alive.insert(shortKey);
                sum.add(figures);
            }
            const QStringList order = arrange(section.key, items, still, alive);
            if (order.isEmpty()) {
                continue;
            }
            // (kept in m_open when it is not as at the start: the system's closed, the others open)
            const bool isOpen = !query.isEmpty() || (m_open.contains(section.key) != (section.group != Group::System));
            Row head;
            head.key = section.key;
            head.kind = Row::GroupRow;
            head.name = section.name;
            head.note = QString::number(count);
            head.expandable = true;
            head.expanded = isOpen;
            if (!isOpen) {
                fill(head, sum);
            }
            rows.append(head);
            if (!isOpen) {
                continue;
            }
            for (const QString &key : order) {
                if (key == shortKey && alive.contains(key)) {
                    Row row;
                    row.key = key;
                    row.name = t("Short commands", "Comandi brevi");
                    row.note = t("over before they could be looked at one by one", "già finiti prima di poterli guardare uno a uno");
                    row.icon = u"utilities-terminal"_s;
                    row.text.fill(QString());
                    row.text[Cpu] = Format::percent(m_rest[Cpu]);
                    row.heat[Cpu] = std::min(0.6, m_rest[Cpu] / fullHeat[Cpu]);
                    rows.append(row);
                    continue;
                }
                const auto it = m_apps.constFind(key);
                if (it == m_apps.constEnd()) {
                    rows.append(ended(key));
                    continue;
                }
                const App &app = *it;
                // the processes, the ones of one kind together: "C++ compiler, 4 processes"
                struct Kind {
                    Item item;
                    QString program;
                    QList<qint64> pids;
                    bool wanted = false;
                };
                QHash<QString, Kind> kinds;
                bool foundInside = false;
                for (const qint64 pid : app.pids) {
                    const Process &p = m_processes[pid];
                    const bool wanted = !query.isEmpty() && processMatches(p);
                    foundInside = foundInside || wanted;
                    const QString name = isNumber && wanted ? u"%1 %2"_s.arg(p.name).arg(pid) : p.name;
                    Kind &kind = kinds[name];
                    kind.item.key = key + u'/' + name;
                    kind.item.name = p.name;
                    kind.item.figures.add(p.figures);
                    kind.program = p.facts.name;
                    kind.pids.append(pid);
                    kind.wanted = kind.wanted || wanted;
                }
                Row row;
                row.key = row.owner = key;
                row.name = app.info.name;
                row.note = app.apart.isEmpty() ? app.info.what : app.apart;
                row.icon = app.info.icon;
                row.expandable = app.pids.size() > 1;
                const bool byName = !query.isEmpty() && !isNumber && matches(app.info.name);
                row.expanded = row.expandable && (m_open.contains(key) || (foundInside && !byName));
                fill(row, app.figures);
                rows.append(row);
                if (!row.expanded) {
                    continue;
                }
                QList<Item> children;
                QHash<QString, const Kind *> byKey;
                QSet<QString> living;
                for (const Kind &kind : std::as_const(kinds)) {
                    // searched by a process: only the ones looked for, not all its companions
                    if (foundInside && !byName && !kind.wanted) {
                        continue;
                    }
                    children.append(kind.item);
                    byKey.insert(kind.item.key, &kind);
                    living.insert(kind.item.key);
                }
                const QStringList inside = arrange(key, children, still, living);
                for (const QString &childKey : inside) {
                    const Kind *kind = byKey.value(childKey);
                    if (!kind) {
                        Row child = ended(childKey);
                        child.owner = key;
                        rows.append(child);
                        continue;
                    }
                    Row child;
                    child.key = childKey;
                    child.owner = key;
                    child.kind = Row::ProcessRow;
                    child.indented = true;
                    child.name = kind->item.name;
                    const QString many = kind->pids.size() == 1 ? u"PID %1"_s.arg(kind->pids.constFirst()) : t("%1 processes", "%1 processi").arg(kind->pids.size());
                    child.note = kind->item.name == kind->program ? many : kind->program + u" · "_s + many;
                    fill(child, kind->item.figures);
                    rows.append(child);
                }
            }
        }
    }

    m_lastRows.clear();
    for (const Row &row : std::as_const(rows)) {
        m_lastRows.insert(row.key, row);
    }
    m_rows.setRows(rows);
}

bool Monitor::detailed() const
{
    return m_detailed;
}

void Monitor::setDetailed(bool detailed)
{
    if (m_detailed == detailed) {
        return;
    }
    m_detailed = detailed;
    // the chosen one follows: from an app to its first process, and back
    if (detailed) {
        if (const auto app = m_apps.constFind(m_chosen); app != m_apps.constEnd()) {
            m_chosen = m_processes.value(app->leader).key;
        } else if (const auto part = kindPids(m_chosen); !part.isEmpty()) {
            m_chosen = m_processes.value(part.constFirst()).key;
        }
    } else {
        const auto process = m_processes.constFind(m_chosen.section(u':', 1, 1).toLongLong());
        m_chosen = process != m_processes.constEnd() && process->key == m_chosen ? process->app : QString();
    }
    say({});
    buildRows(false);
    Q_EMIT viewChanged();
    Q_EMIT chosenChanged();
}

QString Monitor::query() const
{
    return m_query;
}

void Monitor::setQuery(const QString &query)
{
    if (m_query != query) {
        m_query = query;
        buildRows(false);
        Q_EMIT viewChanged();
    }
}

int Monitor::sortColumn() const
{
    return m_sortColumn;
}

bool Monitor::sortAscending() const
{
    return m_sortAscending;
}

void Monitor::sortBy(int column)
{
    if (column < -1 || column >= FigureCount) {
        return;
    }
    // (figures from the largest, names from A)
    m_sortAscending = m_sortColumn == column ? !m_sortAscending : column < 0;
    m_sortColumn = column;
    buildRows(false);
    Q_EMIT viewChanged();
}

bool Monitor::held() const
{
    return m_held;
}

void Monitor::setHeld(bool held)
{
    if (m_held == held) {
        return;
    }
    m_held = held;
    m_goneSince.clear();
    if (!held) {
        buildRows();
    }
    Q_EMIT viewChanged();
}

void Monitor::toggle(const QString &key)
{
    if (!m_open.remove(key)) {
        m_open.insert(key);
    }
    buildRows();
}

void Monitor::openGroup(Group group)
{
    if (group == Group::System) {
        m_open.insert(u"group:system"_s);
    } else {
        m_open.remove(group == Group::App ? u"group:apps"_s : u"group:background"_s);
    }
}

void Monitor::showApp()
{
    if (const auto app = m_apps.constFind(m_processes.value(m_chosen.section(u':', 1, 1).toLongLong()).app); app != m_apps.constEnd()) {
        openGroup(app->group);
    }
    setDetailed(false);
    Q_EMIT reveal(m_chosen);
}

void Monitor::showNotice(const QString &key)
{
    const auto app = m_apps.constFind(key);
    if (app == m_apps.constEnd()) {
        return;
    }
    m_query.clear();
    m_detailed = false;
    m_chosen = key;
    m_picked = true;
    m_open.insert(key);
    openGroup(app->group);
    buildRows(false);
    Q_EMIT viewChanged();
    Q_EMIT chosenChanged();
    Q_EMIT reveal(key);
}

QString Monitor::chosen() const
{
    return m_chosen;
}

bool Monitor::picked() const
{
    return m_picked;
}

void Monitor::setChosen(const QString &key)
{
    m_picked = !key.isEmpty();
    if (m_chosen != key) {
        m_chosen = key;
        say({});
        Q_EMIT chosenChanged();
    }
}

Monitor::Chosen Monitor::target() const
{
    return targetOf(m_chosen);
}

QList<qint64> Monitor::kindPids(const QString &key) const
{
    QList<qint64> pids;
    for (const App &app : m_apps) {
        // (the keys of buildRows; an app's own key can have a slash in it)
        if (!key.startsWith(app.key + u'/')) {
            continue;
        }
        const QStringView name = QStringView(key).mid(app.key.size() + 1);
        for (const qint64 pid : app.pids) {
            const QString own = m_processes.value(pid).name;
            if (name == own || name == u"%1 %2"_s.arg(own).arg(pid)) {
                pids.append(pid);
            }
        }
        if (!pids.isEmpty()) {
            break;
        }
    }
    std::sort(pids.begin(), pids.end(), [this](qint64 a, qint64 b) {
        return std::pair(m_processes.value(a).facts.startTime, a) < std::pair(m_processes.value(b).facts.startTime, b);
    });
    return pids;
}

Monitor::Chosen Monitor::targetOf(const QString &key) const
{
    Chosen chosen;
    chosen.key = key;
    if (const auto app = m_apps.constFind(key); app != m_apps.constEnd()) {
        chosen.present = true;
        chosen.system = app->group == Group::System;
        chosen.mixed = app->key == "unit:terminal"_L1;
        chosen.units = app->units;
        chosen.ownUnits = app->ownUnits;
        for (const qint64 pid : app->pids) {
            chosen.processes.append({pid, m_processes.value(pid).facts.startTime});
        }
    } else if (const auto part = kindPids(key); !part.isEmpty()) {
        chosen.present = true;
        const App whole = m_apps.value(m_processes.value(part.constFirst()).app);
        chosen.mixed = whole.key == "unit:terminal"_L1 && part.size() > 1;
        for (const qint64 pid : part) {
            const Process p = m_processes.value(pid);
            chosen.system = chosen.system || Grouping::isProtected(p.facts, m_me);
            chosen.processes.append({pid, p.facts.startTime});
        }
        if (part.size() == whole.pids.size()) {
            chosen.units = whole.units;
            chosen.ownUnits = whole.ownUnits;
        }
    } else if (const auto p = m_processes.constFind(key.section(u':', 1, 1).toLongLong()); p != m_processes.constEnd() && p->key == key) {
        chosen.present = true;
        chosen.system = Grouping::isProtected(p->facts, m_me);
        chosen.processes.append({p->facts.pid, p->facts.startTime});
        // (a process alone has no share of its own, unless it is the whole app)
        if (const auto app = m_apps.constFind(p->app); app != m_apps.constEnd() && app->pids.size() == 1) {
            chosen.units = app->units;
            chosen.ownUnits = app->ownUnits;
        }
    }
    // The administrator chooses among the pieces of the system one at a time: all the services together, as one of the
    // rows has them, are the computer. The kernel's own threads and the first process are never touched.
    chosen.byAdmin = chosen.system && m_admin.state() == Admin::State::On && (chosen.processes.size() == 1 || !m_apps.contains(key))
        && std::none_of(chosen.processes.cbegin(), chosen.processes.cend(), [this](const ProcessId &process) {
               return process.pid <= 1 || process.startTime <= 0 || m_processes.value(process.pid).app == "sys:kernel"_L1;
           });
    return chosen;
}

QVariantMap Monitor::details() const
{
    const Chosen chosen = target();
    if (!chosen.present) {
        return {{u"present"_s, false}};
    }
    QVariantMap map{{u"present"_s, true},
                    {u"system"_s, chosen.system},
                    {u"mixed"_s, chosen.mixed},
                    {u"allowed"_s, chosen.allowed()},
                    // (with the administrator's password: one of them can be chosen)
                    {u"several"_s, chosen.system && !chosen.byAdmin && chosen.processes.size() > 1 && m_apps.contains(m_chosen) && m_chosen != "sys:kernel"_L1}};
    const Figures *figures = nullptr;
    const History *cpu = nullptr;
    const History *memory = nullptr;
    const Process *main = nullptr;
    qint64 start = 0;
    Figures sum; // of a part of an app
    History cpuSum;
    History memorySum;
    if (const auto app = m_apps.constFind(m_chosen); app != m_apps.constEnd()) {
        main = &*m_processes.constFind(app->leader);
        figures = &app->figures;
        cpu = &app->cpu;
        memory = &app->memory;
        start = app->startTime;
        map[u"name"_s] = app->info.name;
        map[u"what"_s] = app->apart.isEmpty() ? app->info.what : app->apart;
        map[u"icon"_s] = app->info.icon;
        map[u"count"_s] = QString::number(app->pids.size());
        map[u"open"_s] = app->group == Group::App;
    } else if (chosen.processes.size() > 1 || m_chosen != m_processes.value(chosen.processes.constFirst().pid).key) {
        main = &*m_processes.constFind(chosen.processes.constFirst().pid);
        const App owner = m_apps.value(main->app);
        for (const ProcessId &process : chosen.processes) {
            sum.add(m_processes.value(process.pid).figures);
        }
        const auto together = [&](History Process::*which, History &into) {
            QList<QList<double>> all;
            qsizetype longest = 0;
            for (const ProcessId &process : chosen.processes) {
                all.append((m_processes.value(process.pid).*which).values());
                longest = std::max(longest, all.constLast().size());
            }
            for (qsizetype back = longest; back > 0; --back) { // (they end together, now)
                double value = 0;
                for (const auto &one : std::as_const(all)) {
                    value += back <= one.size() ? one[one.size() - back] : 0;
                }
                into.add(value);
            }
        };
        together(&Process::cpu, cpuSum);
        together(&Process::memory, memorySum);
        figures = &sum;
        cpu = &cpuSum;
        memory = &memorySum;
        start = main->facts.startTime;
        map[u"name"_s] = main->name;
        map[u"what"_s] = owner.info.name;
        map[u"icon"_s] = owner.info.icon;
        if (chosen.processes.size() == 1) {
            map[u"pid"_s] = QString::number(main->facts.pid);
        } else {
            map[u"count"_s] = QString::number(chosen.processes.size());
        }
        const auto windows = m_windows.processes();
        map[u"open"_s] = std::any_of(chosen.processes.cbegin(), chosen.processes.cend(), [&windows](const ProcessId &process) {
            return windows.contains(process.pid);
        });
    } else {
        main = &*m_processes.constFind(chosen.processes.constFirst().pid);
        const App owner = m_apps.value(main->app);
        figures = &main->figures;
        cpu = &main->cpu;
        memory = &main->memory;
        start = main->facts.startTime;
        map[u"name"_s] = main->facts.name;
        map[u"what"_s] = owner.info.name;
        map[u"icon"_s] = owner.info.icon;
        map[u"pid"_s] = QString::number(main->facts.pid);
        map[u"open"_s] = m_windows.processes().contains(main->facts.pid);
    }
    map[u"cpu"_s] = figureText(Cpu, *figures);
    map[u"memory"_s] = figureText(Memory, *figures);
    map[u"disk"_s] = figureText(Disk, *figures);
    map[u"network"_s] = figureText(Network, *figures);
    map[u"gpu"_s] = figureText(Gpu, *figures);
    const auto highest = [](const History &history) {
        const auto &values = history.values();
        return values.isEmpty() ? 0.0 : *std::max_element(values.cbegin(), values.cend());
    };
    map[u"cpuValues"_s] = QVariant::fromValue(cpu->values());
    map[u"cpuTop"_s] = std::min(100.0, std::max(10.0, highest(*cpu) * 1.15));
    map[u"memoryValues"_s] = QVariant::fromValue(memory->values());
    map[u"memoryTop"_s] = std::max(Format::MiB, highest(*memory) * 1.4);
    map[u"since"_s] = Format::duration(Proc::uptime() - double(start) / Proc::ticksPerSecond());
    QString file = main->facts.exe;
    // (many programs are started by a script: the program is what the script has started, not the shell)
    if (const auto app = m_apps.constFind(m_chosen); app != m_apps.constEnd() && Grouping::isInterpreter(file.section(u'/', -1))) {
        qint64 most = -1;
        for (const qint64 pid : app->pids) {
            const Process p = m_processes.value(pid);
            if (!p.facts.exe.isEmpty() && p.ownMemory > most && !Grouping::isInterpreter(p.facts.exe.section(u'/', -1))) {
                most = p.ownMemory;
                file = p.facts.exe;
            }
        }
    }
    map[u"program"_s] = file.isEmpty() ? main->facts.name : file;
    // (inside a Flatpak it is a place that does not exist outside)
    map[u"programShown"_s] = file.startsWith(u'/') && QFile::exists(file);
    if (const auto &cores = Proc::cores(); cores.size() > 1) {
        const auto cpus = ProcessControl::cpus(chosen.processes);
        const auto used = std::count_if(cores.cbegin(), cores.cend(), [&cpus](const Core &core) {
            return std::any_of(core.cpus.cbegin(), core.cpus.cend(), [&cpus](int cpu) {
                return cpus.contains(cpu);
            });
        });
        map[u"canChooseCores"_s] = true;
        if (used > 0 && used < cores.size()) {
            map[u"cores"_s] = t("%1 of %2", "%1 di %2").arg(used).arg(cores.size());
        }
    }
    if (chosen.allowed()) {
        map[u"slow"_s] = chosen.system ? m_admin.isSlow(chosen.processes) : m_control.isSlow(chosen.processes, chosen.units);
        map[u"slowing"_s] = m_slowing;
    }
    if (chosen.allowed() && !chosen.system) {
        // Some of it shares its unit with other programs, or all of it: slowing that down does less, and may be for good.
        const bool weak = std::any_of(chosen.processes.cbegin(), chosen.processes.cend(), [&](const ProcessId &process) {
            const QString path = Grouping::parseUnit(m_processes.value(process.pid).facts.cgroup).path;
            return std::none_of(chosen.ownUnits.cbegin(), chosen.ownUnits.cend(), [&path](const Unit &unit) {
                return unit.path == path && ProcessControl::hasShare(unit);
            });
        });
        map[u"slowWeak"_s] = weak;
        map[u"slowPassword"_s] = weak && ProcessControl::niceNeedsPassword();
        // whether closing goes through a window, that can still ask whether to save
        const auto windows = m_windows.processes();
        map[u"asks"_s] = std::any_of(chosen.processes.cbegin(), chosen.processes.cend(), [&windows](const ProcessId &process) {
            return windows.contains(process.pid);
        });
        map[u"windowsKnown"_s] = m_windows.known();
    }
    return map;
}

QStringList Monitor::totals() const
{
    // The machine's own, which also hold what no process answers for: of the processor, the short commands, that have
    // a row when they are many. The sum of the rows only where there is no sensor.
    double cpu = m_machine.cpu().value_or(-1);
    if (cpu < 0) {
        cpu = 0;
        for (const App &app : std::as_const(m_apps)) {
            cpu += app.figures.value[Cpu];
        }
    }
    const auto memory = m_machine.memoryUsed();
    const auto disk = m_machine.disk();
    const auto network = m_machine.network();
    const auto gpu = m_machine.gpu();
    const QString none = m_updates > 3 ? Format::unknown() : u"…"_s;
    return {
        ready() ? Format::number(std::min(cpu, 100.0), 0) + u'%' : u"…"_s,
        memory ? Format::number(*memory * 100, 0) + u'%' : none,
        disk ? Format::rate(*disk) : none,
        network ? Format::rate(*network) : none,
        gpu ? Format::number(*gpu, 0) + u'%' : none,
    };
}

QVariantList Monitor::available() const
{
    QVariantList list;
    for (int i = 0; i < FigureCount; ++i) {
        list.append(!ready() || columnKnown(i));
    }
    return list;
}

QVariantMap Monitor::notice() const
{
    return m_notice;
}

QVariantList Monitor::top() const
{
    const int figure = partIndex(m_machine.chosen());
    if (figure < 0 || !columnKnown(figure) || !ready()) {
        return {};
    }
    if (figure == Memory && !m_memoryKnown) {
        return {};
    }
    QList<const App *> apps;
    for (const App &app : m_apps) {
        if (app.figures.known[figure] && app.figures.value[figure] > least(figure)) {
            apps.append(&app);
        }
    }
    std::sort(apps.begin(), apps.end(), [figure](const App *a, const App *b) {
        return a->figures.value[figure] > b->figures.value[figure];
    });
    QVariantList list;
    const double most = std::max(m_rest[figure], apps.isEmpty() ? 0 : apps.constFirst()->figures.value[figure]);
    // (the rest takes the place of the last one)
    for (const App *app : apps.first(std::min<qsizetype>(m_rest[figure] > 0 ? 3 : 4, apps.size()))) {
        list.append(QVariantMap{{u"key"_s, app->key},
                                {u"name"_s, app->info.name},
                                {u"icon"_s, app->info.icon},
                                {u"text"_s, figureText(figure, app->figures)},
                                {u"share"_s, app->figures.value[figure] / most}});
    }
    return list;
}

void Monitor::updatePeople()
{
    const QDateTime now = QDateTime::currentDateTime();
    m_day = now.date();
    QVariantList list;
    int others = m_sessions.known() ? 0 : -1;
    const auto people = m_sessions.known() ? m_sessions.people() : QList<Person>();
    for (const Person &person : people) {
        others += person.me ? 0 : 1;
        list.append(QVariantMap{{u"name"_s, person.name},
                                {u"login"_s, person.login},
                                {u"me"_s, person.me},
                                {u"where"_s, person.places.join(u" · "_s)},
                                {u"since"_s, Sessions::since(person.since, now)},
                                {u"picture"_s, person.picture.isEmpty() ? QUrl() : QUrl::fromLocalFile(person.picture)}});
    }
    // (alone, and only in one place: there is nothing to say about that)
    if (others == 0 && list.size() == 1 && people.constFirst().places.size() < 2) {
        list.clear();
    }
    if (list != m_people || others != m_others) {
        m_people = list;
        m_others = others;
        Q_EMIT peopleChanged();
    }
}

QVariantList Monitor::people() const
{
    return m_people;
}

int Monitor::others() const
{
    return m_others;
}

QVariantMap Monitor::rest() const
{
    const int figure = partIndex(m_machine.chosen());
    if (figure < 0 || !ready()) {
        return {};
    }
    double most = m_rest[figure];
    for (const App &app : m_apps) {
        if (app.figures.known[figure]) {
            most = std::max(most, app.figures.value[figure]);
        }
    }
    if (const auto whole = m_machine.network(); figure == Network && whole && most > *whole * 1.3 && most > fullRest[Network]) {
        return {{u"why"_s, t("With it the traffic between programs, that never leaves the computer.", "Compreso il traffico fra i programmi, che non esce dal computer.")}};
    }
    if (m_rest[figure] <= 0) {
        return {};
    }
    QString why;
    switch (figure) {
    case Cpu:
        why = t("Short commands, already over, and the system's own work.", "Comandi brevi già finiti e lavoro interno del sistema.");
        break;
    case Disk:
        why = t("The system's, which does not say whose it is, or what was asked for a little earlier.", "È del sistema, che non dice di chi, o di cose chieste poco prima.");
        break;
    case Network:
        why = t("Of programs that do not say how much they use.", "Di programmi che non dicono quanta ne usano.");
        break;
    default:
        why = t("Of programs that do not say, such as the window manager.", "Di chi non lo dice, come la gestione delle finestre.");
    }
    return {{u"text"_s, figure == Cpu || figure == Gpu ? Format::percent(m_rest[figure]) : Format::rate(m_rest[figure])}, {u"share"_s, m_rest[figure] / most}, {u"why"_s, why}};
}

QString Monitor::shortCommands() const
{
    return m_rest[Cpu] > 0 ? Format::number(m_rest[Cpu], 0) + u'%' : QString();
}

QString Monitor::message() const
{
    return m_message;
}

void Monitor::say(const QString &message)
{
    if (m_message != message) {
        m_message = message;
        Q_EMIT messageChanged();
    }
}

void Monitor::close()
{
    const Chosen chosen = target();
    if (!chosen.allowed()) {
        return;
    }
    if (chosen.system) {
        askSystem(chosen, true);
        return;
    }
    const QString name = details().value(u"name"_s).toString();
    QSet<qint64> pids;
    for (const ProcessId &process : chosen.processes) {
        pids.insert(process.pid);
    }
    // Something with a window is asked through the window, as by its close button: it can still ask whether to save,
    // which it does not do on a signal. The rest is asked with the signal made for it.
    m_closingWindow = m_windows.askToClose(chosen.processes) > 0;
    if (!m_closingWindow) {
        // (the first ones: they close the ones they started. A process whose parent is outside is a first one.)
        bool refused = false;
        for (const ProcessId &process : chosen.processes) {
            if (!pids.contains(m_processes.value(process.pid).facts.ppid)) {
                const auto outcome = m_control.signal(process, SIGTERM);
                refused = refused || outcome == ProcessControl::Outcome::Refused || outcome == ProcessControl::Outcome::Protected;
            }
        }
        if (refused) {
            say(t("The system does not let you close it.", "Il sistema non permette di chiuderla."));
            return;
        }
    }
    m_closing = chosen.processes;
    m_closingName = name;
    m_closingForced = false;
    m_closingSince = m_uptime.elapsed();
    say(t("Asked to close…", "Le ho chiesto di chiudersi…"));
}

QVariantMap Monitor::asked() const
{
    if (m_asked.processes.isEmpty()) {
        return {};
    }
    return {{u"name"_s, m_asked.name}, {u"count"_s, m_asked.processes.size()}, {u"system"_s, m_asked.system}, {u"gentle"_s, m_asked.gentle}};
}

void Monitor::askSystem(const Chosen &chosen, bool gentle)
{
    m_asked = {.key = chosen.key, .name = details().value(u"name"_s).toString(), .processes = chosen.processes, .system = true, .gentle = gentle};
    Q_EMIT askedChanged();
}

void Monitor::endSystem()
{
    const Asked asked = m_asked;
    m_asked = {};
    Q_EMIT askedChanged();
    m_admin.signal(asked.processes, asked.gentle ? SIGTERM : SIGKILL, [this, asked](ProcessControl::Outcome outcome) {
        switch (outcome) {
        case ProcessControl::Outcome::Done:
            m_closing = asked.processes;
            m_closingName = asked.name;
            m_closingWindow = false;
            m_closingForced = !asked.gentle;
            m_closingUnits.clear();
            m_closingSince = m_uptime.elapsed();
            say(asked.gentle ? t("Asked to close…", "Le ho chiesto di chiudersi…") : QString());
            break;
        case ProcessControl::Outcome::Gone:
            say(t("%1 had already closed.", "%1: si era già chiusa.").arg(asked.name));
            break;
        default:
            say(t("The system does not let you close it.", "Il sistema non permette di chiuderla."));
        }
    });
}

void Monitor::askForceClose()
{
    const Chosen chosen = target();
    if (!chosen.allowed()) {
        return;
    }
    if (chosen.system) {
        askSystem(chosen, false);
        return;
    }
    m_asked = {.key = chosen.key, .name = details().value(u"name"_s).toString(), .processes = chosen.processes};
    if (m_apps.contains(chosen.key)) {
        for (const Unit &unit : chosen.ownUnits) {
            m_asked.units.append(unit.path);
        }
    }
    for (const Process &p : std::as_const(m_processes)) {
        const ProcessId process{p.facts.pid, p.facts.startTime};
        if (!chosen.processes.contains(process)) {
            m_asked.others.insert(process);
        }
    }
    Q_EMIT askedChanged();
}

void Monitor::forgetForceClose()
{
    if (!m_asked.processes.isEmpty()) {
        m_asked = {};
        Q_EMIT askedChanged();
    }
}

// The app may end by itself while the question is on the screen: there is nothing left to be answered then. Opened
// again meanwhile it is another one, that nobody asked about.
void Monitor::watchAsked()
{
    if (!m_coresAsked.processes.isEmpty() && std::none_of(m_coresAsked.processes.cbegin(), m_coresAsked.processes.cend(), [this](const ProcessId &process) {
            const auto it = m_processes.constFind(process.pid);
            return it != m_processes.constEnd() && it->facts.startTime == process.startTime;
        })) {
        say(t("%1 had already closed.", "%1: si era già chiusa.").arg(m_coresAsked.name));
        forgetCores();
    }
    if (m_asked.processes.isEmpty() || std::any_of(m_asked.processes.cbegin(), m_asked.processes.cend(), [this](const ProcessId &process) {
            const auto it = m_processes.constFind(process.pid);
            return it != m_processes.constEnd() && it->facts.startTime == process.startTime;
        })) {
        return;
    }
    say(t("%1 had already closed.", "%1: si era già chiusa.").arg(m_asked.name));
    forgetForceClose();
}

void Monitor::forceClose()
{
    if (m_asked.processes.isEmpty()) {
        return;
    }
    if (m_asked.system) {
        endSystem();
        return;
    }
    const Asked asked = m_asked;
    const bool whole = m_apps.contains(asked.key);
    const auto spared = [this, &asked, whole](const ProcessId &process) {
        if (asked.others.contains(process)) {
            return true;
        }
        // (one born since that has become an app of its own)
        const auto it = m_processes.constFind(process.pid);
        return whole && it != m_processes.constEnd() && it->facts.startTime == process.startTime && it->app != asked.key;
    };
    QList<ProcessId> ended;
    const auto outcome = m_control.end(asked.processes, asked.units, spared, &ended);
    m_asked = {};
    Q_EMIT askedChanged();
    if (outcome == ProcessControl::Outcome::Gone) {
        say(t("%1 had already closed.", "%1: si era già chiusa.").arg(asked.name));
        return;
    }
    if (outcome != ProcessControl::Outcome::Done) {
        say(t("The system does not let you close all of it.", "Il sistema non permette di chiuderla del tutto."));
        return;
    }
    m_closing = ended;
    m_closingName = asked.name;
    m_closingWindow = false;
    m_closingForced = true;
    m_closingUnits = asked.units;
    m_closingSince = m_uptime.elapsed();
    say({});
}

void Monitor::watchClosing()
{
    if (m_closing.isEmpty()) {
        return;
    }
    // (one that has ended and is only waiting for its parent to take note is no longer there)
    const auto runs = [](const ProcessId &process) {
        const auto now = Proc::stat(process.pid);
        return now && now->startTime == process.startTime && now->state != 'Z';
    };
    const bool alive = std::any_of(m_closing.cbegin(), m_closing.cend(), runs)
        || (m_closingForced && !m_closingUnits.isEmpty() && std::any_of(m_processes.cbegin(), m_processes.cend(), [&](const Process &p) {
               return m_closingUnits.contains(Grouping::parseUnit(p.facts.cgroup).path) && runs({p.facts.pid, p.facts.startTime});
           }));
    if (!alive) {
        m_closing.clear();
        say(t("%1 is closed.", "%1: chiusa.").arg(m_closingName));
        return;
    }
    if (m_uptime.elapsed() - m_closingSince < (m_closingForced ? ForcedPatienceMs : PatienceMs)) {
        return;
    }
    if (m_closingForced) {
        m_closing.clear();
        say(t("Something of it is still running: press Force close again.", "Qualcosa è ancora in esecuzione: premi di nuovo Forza chiusura."));
        return;
    }
    const auto windows = m_windows.processes();
    const bool hasWindow = std::any_of(m_closing.cbegin(), m_closing.cend(), [&windows](const ProcessId &process) {
        return windows.contains(process.pid);
    });
    m_closing.clear();
    if (m_closingWindow && !hasWindow) {
        say(t("Its window is closed, but it is still at work in the background. Press Close again to stop it.",
              "Ha chiuso la finestra, ma lavora ancora in background. Premi di nuovo Chiudi per fermarla."));
    } else if (hasWindow) {
        say(t("Still open: perhaps it is asking you something, for example whether to save.", "È ancora aperta: forse ti sta chiedendo qualcosa, per esempio se salvare."));
    } else {
        say(t("It has not closed yet. If it is stuck, use Force close.", "Non si è ancora chiusa. Se è bloccata, usa Forza chiusura."));
    }
}

void Monitor::setSlow(bool slow)
{
    const Chosen chosen = target();
    if (!chosen.allowed() || m_slowing) {
        return;
    }
    m_slowing = true;
    const QString key = chosen.key;
    if (chosen.system) {
        m_admin.setSlow(chosen.processes, slow, [this, slow, key](ProcessControl::Outcome outcome) {
            m_slowing = false;
            if (m_chosen == key) {
                say(outcome == ProcessControl::Outcome::Done ? (slow ? t("Slowed down, for as long as you are the administrator here.", "Rallentata, finché qui resti amministratore.")
                                                                     : t("Back to its usual speed.", "È tornata alla velocità di sempre."))
                        : outcome == ProcessControl::Outcome::Gone ? t("It had already closed.", "Si era già chiusa.")
                                                                   : t("The system does not let you do it.", "Il sistema non lo permette."));
            }
            Q_EMIT chosenChanged();
        });
        Q_EMIT chosenChanged();
        return;
    }
    m_control.setSlow(chosen.processes, slow ? chosen.ownUnits : chosen.units, slow, [this, slow, key](const ProcessControl::Slowed &result) {
        m_slowing = false;
        // (the answer is about the app it was asked for, which may not be the one on the screen any more)
        const auto tell = [this, &key](const QString &message) {
            if (m_chosen == key) {
                say(message);
            }
            Q_EMIT chosenChanged();
        };
        if (!result.needPassword.isEmpty() && !raise(result.needPassword)) {
            tell(t("Back to normal needs the administrator's password. Closing it and opening it again also works.",
                   "Per tornare normale serve la password di amministratore. Va bene anche chiuderla e riaprirla."));
            return;
        }
        switch (result.outcome) {
        case ProcessControl::Outcome::Done:
            if (!slow) {
                tell(t("Back to its usual speed.", "È tornata alla velocità di sempre."));
            } else if (!result.byNice) {
                tell(t("Slowed down: the other apps go first.", "Rallentata: le altre app passano avanti."));
            } else {
                tell(result.byShare ? t("Slowed down, but for a part of it only the programs started with it go first.", "Rallentata, ma per una sua parte passano avanti solo i programmi avviati insieme a lei.")
                                    : t("Slowed down, but only the programs started with it go first, not all the apps.", "Rallentata, ma passano avanti solo i programmi avviati insieme a lei, non tutte le app."));
            }
            break;
        case ProcessControl::Outcome::Nothing:
            tell(slow ? t("It already gives way by itself: nothing was changed.", "Lascia già passare gli altri da sola: non ho cambiato nulla.")
                      : t("It was already at its usual speed: nothing was changed.", "Era già alla sua velocità: non ho cambiato nulla."));
            break;
        case ProcessControl::Outcome::Gone:
            tell(t("It had already closed.", "Si era già chiusa."));
            break;
        default:
            tell(t("The system does not let you do it.", "Il sistema non lo permette."));
        }
        // (systemd answers a moment before the unit has its new share)
        QTimer::singleShot(400, this, &Monitor::chosenChanged);
    });
    Q_EMIT chosenChanged();
}

QVariantMap Monitor::coresAsked() const
{
    if (m_coresAsked.processes.isEmpty()) {
        return {};
    }
    const auto now = ProcessControl::cpus(m_coresAsked.processes);
    QVariantList list;
    const auto &cores = Proc::cores();
    for (int i = 0; i < cores.size(); ++i) {
        const auto used = std::count_if(cores[i].cpus.cbegin(), cores[i].cpus.cend(), [&now](int cpu) {
            return now.contains(cpu);
        });
        list.append(QVariantMap{{u"name"_s, u"Core %1"_s.arg(cores[i].name)},
                                {u"saving"_s, cores[i].saving},
                                {u"cpus"_s, QVariant::fromValue(cores[i].cpus)},
                                {u"state"_s, used == 0 ? 0 : used < cores[i].cpus.size() ? 1 : 2}});
    }
    return {{u"name"_s, m_coresAsked.name}, {u"now"_s, QVariant::fromValue(QList<int>(now.cbegin(), now.cend()))}, {u"cores"_s, list}};
}

void Monitor::askCores()
{
    const Chosen chosen = target();
    if (!chosen.allowed() || Proc::cores().size() < 2) {
        return;
    }
    m_coresAsked = {.key = chosen.key, .name = details().value(u"name"_s).toString(), .processes = chosen.processes, .system = chosen.system};
    Q_EMIT coresAskedChanged();
}

void Monitor::forgetCores()
{
    if (!m_coresAsked.processes.isEmpty()) {
        m_coresAsked = {};
        Q_EMIT coresAskedChanged();
    }
}

void Monitor::setCores(const QList<int> &chosen)
{
    if (m_coresAsked.processes.isEmpty()) {
        return;
    }
    const Asked asked = m_coresAsked;
    forgetCores();
    // The ones it has started while the question was open are meant too; an app of the same name opened anew is not.
    QList<ProcessId> processes = asked.processes;
    const Chosen now = targetOf(asked.key);
    if (now.allowed() && now.system == asked.system && std::any_of(now.processes.cbegin(), now.processes.cend(), [&asked](const ProcessId &process) {
            return asked.processes.contains(process);
        })) {
        for (const ProcessId &process : now.processes) {
            if (!processes.contains(process)) {
                processes.append(process);
            }
        }
    }
    Asked all = asked;
    all.processes = processes;
    // (all of them: also the ones that are switched off now and may come back)
    const auto shown = Proc::cores();
    const bool every = std::all_of(shown.cbegin(), shown.cend(), [&chosen](const Core &core) {
        return std::all_of(core.cpus.cbegin(), core.cpus.cend(), [&chosen](int cpu) {
            return chosen.contains(cpu);
        });
    });
    const QList<int> cpus = every ? Proc::possibleCpus() : chosen;
    m_limited = {all, cpus, 2};
    if (asked.system) {
        m_admin.setCpus(processes, cpus, [this, asked = all, cpus](ProcessControl::Outcome outcome) {
            toldCores(asked, cpus, outcome);
        });
        return;
    }
    toldCores(all, cpus, ProcessControl::setCpus(processes, cpus));
}

void Monitor::followCores()
{
    if (m_limited.looks <= 0) {
        return;
    }
    --m_limited.looks;
    const Chosen now = targetOf(m_limited.asked.key);
    auto &known = m_limited.asked.processes;
    if (!now.allowed() || now.system != m_limited.asked.system || std::none_of(now.processes.cbegin(), now.processes.cend(), [&known](const ProcessId &process) {
            return known.contains(process);
        })) {
        m_limited = {};
        return;
    }
    QList<ProcessId> born;
    for (const ProcessId &process : now.processes) {
        if (!known.contains(process)) {
            born.append(process);
        }
    }
    if (born.isEmpty()) {
        return;
    }
    known.append(born);
    if (now.system) {
        m_admin.setCpus(born, m_limited.cpus, [](ProcessControl::Outcome) {});
    } else {
        ProcessControl::setCpus(born, m_limited.cpus);
    }
}

void Monitor::toldCores(const Asked &asked, const QList<int> &cpus, ProcessControl::Outcome outcome)
{
    const auto cores = Proc::cores();
    const auto count = [&cores](const auto &some) {
        return std::count_if(cores.cbegin(), cores.cend(), [&some](const Core &core) {
            return std::any_of(core.cpus.cbegin(), core.cpus.cend(), [&some](int cpu) {
                return some.contains(cpu);
            });
        });
    };
    // (the system may give fewer than asked, where some are kept for something else, and says nothing)
    const auto used = count(ProcessControl::cpus(asked.processes));
    if (outcome != ProcessControl::Outcome::Done) {
        m_limited = {};
    }
    switch (outcome) {
    case ProcessControl::Outcome::Done:
        say(used < count(cpus) ? t("%1: the system lets it use only %2 cores of %3.", "%1: il sistema le lascia usare solo %2 core su %3.").arg(asked.name).arg(used).arg(cores.size())
                : used == cores.size() ? t("%1 can use every core again.", "%1: può usare di nuovo tutti i core.").arg(asked.name)
                                 : t("%1 now uses %2 cores of %3, until it is closed.", "%1: ora usa %2 core su %3, finché non si chiude.").arg(asked.name).arg(used).arg(cores.size()));
        break;
    case ProcessControl::Outcome::Gone:
        say(t("%1 had already closed.", "%1: si era già chiusa.").arg(asked.name));
        break;
    default:
        say(t("The system does not let you do it for all of it.", "Il sistema non lo permette per tutti i suoi processi."));
    }
    Q_EMIT chosenChanged();
}

QString Monitor::admin() const
{
    if (!m_admin.available()) {
        return {};
    }
    return m_admin.state() == Admin::State::On ? u"on"_s : m_admin.state() == Admin::State::Asking ? u"asking"_s : u"off"_s;
}

void Monitor::startAdmin()
{
    say({});
    m_admin.start();
}

void Monitor::stopAdmin()
{
    m_admin.stop();
}

void Monitor::copyPids() const
{
    QStringList pids;
    const auto processes = target().processes;
    for (const ProcessId &process : processes) {
        pids.append(QString::number(process.pid));
    }
    if (pids.isEmpty()) {
        return;
    }
    QGuiApplication::clipboard()->setText(pids.join(u' '));
}

void Monitor::showProgram() const
{
    const QVariantMap about = details();
    if (about.value(u"programShown"_s).toBool()) {
        showInFolder(QUrl::fromLocalFile(about.value(u"program"_s).toString()));
    }
}

void Monitor::showInFolder(const QUrl &file) const
{
    QDBusMessage call = QDBusMessage::createMethodCall(u"org.freedesktop.FileManager1"_s, u"/org/freedesktop/FileManager1"_s, u"org.freedesktop.FileManager1"_s, u"ShowItems"_s);
    call << QStringList{file.toString(QUrl::FullyEncoded)} << QString();
    QDBusConnection::sessionBus().asyncCall(call);
}

void Monitor::takeList()
{
    const QString query = m_query.trimmed();
    QList<Item> items;
    QHash<QString, const Process *> byKey;
    for (const Process &p : std::as_const(m_processes)) {
        if (query.isEmpty() || found(p, query)) {
            items.append({p.key, p.facts.name, p.figures});
            byKey.insert(p.key, &p);
        }
    }
    const QString scope = u"saved"_s;
    const QStringList order = arrange(scope, items, false, {});
    m_order.remove(scope);

    QList<QStringList> lines{{t("App", "App"), t("Process", "Processo"), u"PID"_s, t("User", "Utente"), u"CPU %"_s, t("Memory MB", "Memoria MB"), t("Disk MB/s", "Disco MB/s"), t("Network MB/s", "Rete MB/s"), u"GPU %"_s, t("Program", "Programma")}};
    QHash<qint64, QString> users;
    for (const QString &key : order) {
        const Process &p = *byKey.value(key);
        // (not its command line: there may be a password in it)
        QStringList line{m_apps.value(p.app).info.name, p.facts.name, QString::number(p.facts.pid)};
        if (!users.contains(p.facts.uid)) {
            const QString name = KUser(K_UID(p.facts.uid)).loginName();
            users.insert(p.facts.uid, name.isEmpty() ? QString::number(p.facts.uid) : name);
        }
        line.append(users.value(p.facts.uid));
        for (int i = 0; i < FigureCount; ++i) {
            const bool known = columnKnown(i) && p.figures.known[i] && (i == Memory ? m_memoryKnown : ready());
            const double value = p.figures.value[i];
            line.append(known ? Format::number(i == Cpu || i == Gpu ? value : value / Format::MiB, i == Disk || i == Network ? 2 : 1) : QString());
        }
        line.append(p.facts.exe);
        lines.append(line);
    }
    m_taken = Export::table(lines, QLocale());
}

void Monitor::takePicture(const QVariant &image, const QColor &ground)
{
    m_taken.clear();
    const auto page = image.value<QImage>();
    if (page.isNull()) {
        return;
    }
    QImage whole(page.size(), QImage::Format_RGB32);
    whole.fill(ground);
    QPainter painter(&whole);
    painter.drawImage(QRect({}, page.size()), page);
    painter.end();
    QBuffer buffer(&m_taken);
    buffer.open(QIODevice::WriteOnly);
    whole.save(&buffer, "PNG");
}

QString Monitor::save(const QUrl &file)
{
    if (!file.isLocalFile()) {
        return t("Choose a folder of this computer.", "Scegli una cartella di questo computer.");
    }
    if (m_taken.isEmpty()) {
        return t("There is nothing to save.", "Non c'è niente da salvare.");
    }
    return Export::write(file.toLocalFile(), std::exchange(m_taken, {}));
}

// Linux lets anyone lower a priority, but raise it again only with the administrator's password: Plasma's helper asks
// for it.
bool Monitor::raise(const QList<ProcessControl::ThreadNice> &threads)
{
    QMap<int, QList<long long>> levels;
    for (const auto &one : threads) {
        levels[one.nice].append(one.thread);
    }
    KSysGuard::ProcessController controller;
    controller.setWindow(m_window);
    return std::all_of(levels.keyValueBegin(), levels.keyValueEnd(), [&controller](const auto &level) {
        return controller.setPriority(level.second, level.first) == KSysGuard::ProcessController::Result::Success;
    });
}
