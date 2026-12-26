/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "machine.h"

#include "format.h"
#include "names.h"
#include "procinfo.h"

#include <sensors/Sensor.h>
#include <sensors/SensorQuery.h>

#include <KConfigGroup>
#include <KSharedConfig>

#include <QDBusConnection>
#include <QDBusServiceWatcher>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QRegularExpression>
#include <QSet>
#include <QStorageInfo>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <optional>

using namespace Qt::StringLiterals;
using KSysGuard::Sensor;
using KSysGuard::SensorQuery;

// A sensor. For what goes up and down all the time, the mean of what it said since the last look: the service
// measures twice a second, and one value in four would miss the short bursts and catch others whole. The list and the
// graphs look each at its own pace, and have each its own mean.
struct Machine::Metric {
    explicit Metric(const QString &id)
        : sensor(id)
        , mean(id.endsWith("/usage"_L1) || id.endsWith("/read"_L1) || id.endsWith("/write"_L1) || id.endsWith("/download"_L1) || id.endsWith("/upload"_L1))
    {
        since.start();
        QObject::connect(&sensor, &Sensor::valueChanged, &sensor, [this] {
            bool ok = false;
            const double value = sensor.value().toDouble(&ok);
            if (ok && fresh()) {
                for (Mean &one : means) {
                    one.total += value;
                    ++one.count;
                }
            }
        });
    }
    // Asked for again after a pause it first says nothing, and then one mean over all the pause: neither is of now.
    void enable(bool enabled)
    {
        if (on == enabled) {
            return;
        }
        on = enabled;
        if (enabled) {
            since.start();
            for (Mean &one : means) {
                one.total = 0;
                one.count = 0;
            }
        }
        sensor.setEnabled(enabled);
    }
    void forget(Over over)
    {
        means[size_t(over)].total = 0;
        means[size_t(over)].count = 0;
    }
    bool fresh() const
    {
        return on && since.hasExpired(mean ? 1250 : 700);
    }
    void settle(Over over)
    {
        if (!fresh() || !answers()) {
            return;
        }
        // (it only speaks when the value changes: silence means the last one still holds)
        Mean &one = means[size_t(over)];
        one.figure = mean && one.count > 0 ? one.total / one.count : sensor.value().toDouble();
        one.known = true;
        one.total = 0;
        one.count = 0;
    }
    bool answers() const
    {
        return sensor.status() == Sensor::Status::Ready && sensor.value().isValid();
    }
    // (after a pause the last figure holds until there is a new one)
    bool ready(Over over) const
    {
        return means[size_t(over)].known && answers();
    }
    struct Mean {
        double total = 0;
        int count = 0;
        double figure = 0;
        bool known = false;
    };
    Sensor sensor;
    const bool mean;
    std::array<Mean, 2> means{};
    bool onlyDetailed = false;
    bool on = true; // (as a Sensor is made)
    QElapsedTimer since;
};

namespace
{
// the next round number: 1, 2, 5, 10, 20, 50…
double roundUp(double value)
{
    const double power = std::pow(10, std::floor(std::log10(value)));
    for (const double step : {1.0, 2.0, 5.0}) {
        if (value <= step * power) {
            return step * power;
        }
    }
    return 10 * power;
}

// Rates have no natural top: the next round number over the highest of the last minute, 1 MB/s at least.
double rateTop(double highest)
{
    return roundUp(std::max(1.0, highest / Format::MiB)) * Format::MiB;
}

// with the decimals it needs: 50, 37,5, 0,25
QString rateText(double rate)
{
    const double figure = rate / Format::MiB;
    int decimals = 0;
    while (decimals < 2 && std::abs(figure * std::pow(10, decimals) - std::round(figure * std::pow(10, decimals))) > 0.001) {
        ++decimals;
    }
    return Format::number(figure, decimals) + u" MB/s"_s;
}

QString shortCpu(QString name)
{
    static const QRegularExpression extra(u"\\((R|TM|tm)\\)|\\bCPU\\b|\\b\\d+-Core Processor\\b|\\bProcessor\\b|@.*$| with .*$"_s);
    return name.remove(extra).simplified();
}

// without what the rest of it says already
QString briefCpu(QString name)
{
    static const QRegularExpression extra(u"\\b(AMD|Intel)\\b|\\b\\d+th Gen\\b"_s);
    return name.remove(extra).simplified();
}

QString shortGpu(const QString &name)
{
    // "Renoir [Radeon Vega Series / Radeon Vega Mobile Series]": the name it is sold with, the first of them
    const auto open = name.indexOf(u'[');
    const auto close = name.lastIndexOf(u']');
    return open < 0 || close < open ? name : name.mid(open + 1, close - open - 1).section(u" / "_s, 0, 0).trimmed();
}

QVariantMap fact(const char *en, const char *it, const QString &value)
{
    return {{u"name"_s, t(en, it)}, {u"value"_s, value}};
}
}

Machine::Machine(QObject *parent)
    : QObject(parent)
{
    QFile info(u"/proc/cpuinfo"_s);
    if (info.open(QIODevice::ReadOnly)) {
        QSet<QByteArray> cores;
        QByteArray package;
        const auto lines = info.readAll().split('\n');
        for (const QByteArray &line : lines) {
            const QByteArray key = line.left(line.indexOf(':')).trimmed();
            const QByteArray value = line.mid(line.indexOf(':') + 1).trimmed();
            if (key == "processor") {
                ++m_threads;
            } else if (key == "model name" && m_cpuModel.isEmpty()) {
                m_cpuModel = shortCpu(QString::fromUtf8(value));
            } else if (key == "vendor_id") {
                m_intel = value == "GenuineIntel";
            } else if (key == "physical id") {
                package = value;
            } else if (key == "core id") {
                cores.insert(package + '/' + value);
            }
        }
        m_cores = int(cores.size());
    }

    m_cards = {
        {.id = u"cpu"_s, .name = u"CPU"_s, .title = t("Processor", "Processore"), .model = m_cpuModel, .color = u"#3d7ebf"_s},
        {.id = u"memory"_s, .name = t("Memory", "Memoria"), .title = t("Memory", "Memoria"), .color = u"#7a5ac2"_s, .parts = {{.name = t("Programs", "Programmi")}, {.name = t("File cache", "Cache dei file")}}},
        {.id = u"disk"_s, .name = t("Disk", "Disco"), .title = t("Disk", "Disco"), .color = u"#2f8f6a"_s, .top = 0, .parts = {{.name = t("Reading", "Lettura")}, {.name = t("Writing", "Scrittura")}}},
        {.id = u"network"_s, .name = t("Network", "Rete"), .title = t("Network", "Rete"), .color = u"#b5602a"_s, .top = 0, .parts = {{.name = t("Receiving", "Ricezione")}, {.name = t("Sending", "Invio")}}},
        {.id = u"gpu"_s, .name = u"GPU"_s, .title = t("Graphics card", "Scheda grafica"), .color = u"#a8497e"_s},
    };
    m_chosen = u"cpu"_s;

    makeCores();
    wantUsual();
    card(u"cpu"_s)->hardware = {.brief = briefCpu(m_cpuModel), .full = m_cpuModel};
    card(u"memory"_s)->hardware = Hardware::memory();
    card(u"disk"_s)->hardware = Hardware::disk();
    m_byCore = KSharedConfig::openConfig()->group(u"Performance"_s).readEntry("ByCore", false);
    m_byThread = KSharedConfig::openConfig()->group(u"Performance"_s).readEntry("ByThread", false);
    for (Card &c : m_cards) {
        c.separate = KSharedConfig::openConfig()->group(u"Performance"_s).readEntry(u"Separate-"_s + c.id, true);
    }
    const int pace = KSharedConfig::openConfig()->group(u"Performance"_s).readEntry("Pace", m_pace);
    m_pace = std::ranges::count(Paces, pace) > 0 ? pace : m_pace;
    // (flowing is how it comes; who chose a pace before there was this one keeps what they chose)
    const KConfigGroup chosen = KSharedConfig::openConfig()->group(u"Performance"_s);
    m_flowing = m_pace == Paces.front() && chosen.readEntry("Flowing", !chosen.hasKey("Pace"));
    startAgain();
    m_draw.setTimerType(Qt::PreciseTimer);
    connect(&m_draw, &QTimer::timeout, this, &Machine::draw);
    m_draw.start(m_pace);
    m_signature = deviceSignature();
    look();

    m_letGo.setSingleShot(true);
    m_letGo.setInterval(std::chrono::minutes(5));
    connect(&m_letGo, &QTimer::timeout, this, &Machine::letGo);
    m_call.setSingleShot(true);
    m_call.setTimerType(Qt::PreciseTimer);
    connect(&m_call, &QTimer::timeout, this, &Machine::called);
    m_askAgain.setSingleShot(true);
    connect(&m_askAgain, &QTimer::timeout, this, [this] {
        if (!value(u"cpu/all/usage"_s)) {
            askAgain();
        }
    });
    m_lookSoon.setSingleShot(true);
    m_lookSoon.setInterval(700); // (a device has several sensors)
    connect(&m_lookSoon, &QTimer::timeout, this, [this] {
        wantUsual();
        look();
    });
    const QString service = u"org.kde.ksystemstats1"_s;
    const QString path = u"/org/kde/ksystemstats1"_s;
    QDBusConnection::sessionBus().connect(service, path, service, u"sensorAdded"_s, &m_lookSoon, SLOT(start()));
    QDBusConnection::sessionBus().connect(service, path, service, u"sensorRemoved"_s, this, SLOT(sensorGone(QString)));
    auto *watcher = new QDBusServiceWatcher(service, QDBusConnection::sessionBus(), QDBusServiceWatcher::WatchForOwnerChange, this);
    connect(watcher, &QDBusServiceWatcher::serviceOwnerChanged, this, [this](const QString &, const QString &before, const QString &) {
        if (!before.isEmpty() || m_metrics.empty()) {
            m_metrics.clear(); // (what it said last is not how things are)
            m_ticks = 0;
            m_askAgain.start(700);
        } else if (!value(u"cpu/all/usage"_s)) {
            // (it was this program that called it, and is waiting for its answer; or it came by itself, and has to be asked)
            m_askAgain.start(2500);
        }
    });
}

Machine::~Machine() = default;

void Machine::askAgain()
{
    m_metrics.clear();
    m_startAgain = true;
    wantUsual();
    look(); // (which also has it started, if it is not running)
}

void Machine::wantUsual()
{
    want(u"cpu/all/usage"_s);
    want(u"cpu/all/averageFrequency"_s, true);
    want(u"cpu/all/averageTemperature"_s, true);
    want(u"cpu/loadaverages/loadaverage1"_s, true);
    want(u"memory/physical/used"_s);
    want(u"memory/physical/total"_s);
    want(u"memory/physical/cache"_s, true);
    want(u"memory/swap/used"_s, true);
    want(u"memory/swap/total"_s, true);
    for (const Thread &thread : std::as_const(m_cpuThreads)) {
        want(thread.sensor, true);
    }
}

void Machine::makeCores()
{
    m_known = Proc::cores();
    m_cpuThreads.clear();
    m_coreUse.clear();
    for (const Core &core : std::as_const(m_known)) {
        CoreUse use{.name = u"Core %1"_s.arg(core.name), .saving = core.saving};
        for (const int cpu : core.cpus) {
            use.threads.append(int(m_cpuThreads.size()));
            m_cpuThreads.append({.sensor = u"cpu/cpu%1/usage"_s.arg(cpu), .history = History(length())});
        }
        m_coreUse.append(use);
    }
}

void Machine::want(const QString &id, bool onlyDetailed)
{
    if (m_metrics.contains(id)) {
        return;
    }
    auto metric = std::make_unique<Metric>(id);
    metric->onlyDetailed = onlyDetailed;
    metric->enable(!m_resting && (!onlyDetailed || m_detailed));
    m_metrics.emplace(id, std::move(metric));
}

// A Sensor does not tell that its own is gone, and goes on with the last value it had: also when the device is back, which
// has to be asked for again.
void Machine::sensorGone(const QString &id)
{
    if (m_metrics.erase(id) > 0) {
        m_lookSoon.start();
    }
}

// Which disks, network devices and graphics cards there are.
void Machine::look()
{
    m_query = std::make_unique<SensorQuery>(QString());
    connect(m_query.get(), &SensorQuery::finished, this, [this](SensorQuery *query) {
        sensorsFound(query->sensorIds());
    });
    m_query->execute();
}

void Machine::sensorsFound(const QStringList &ids)
{
    const QSet<QString> all(ids.cbegin(), ids.cend());
    // Only real devices: the partitions, the encrypted volume over one of them and the bridges and tunnels of the
    // virtual machines carry the same bytes a second time (ksystemstats' own "all" counts them twice).
    const auto devices = [&all](const QString &group, const QString &folder, const QString &sensor) {
        QStringList found;
        const auto names = QDir(folder).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString &name : names) {
            if (QFile::exists(folder + u'/' + name + u"/device"_s) && all.contains(group + u'/' + name + u'/' + sensor)) {
                found.append(group + u'/' + name + u'/' + sensor);
            }
        }
        return found;
    };
    m_diskReads = devices(u"disk"_s, u"/sys/block"_s, u"read"_s);
    m_diskWrites = devices(u"disk"_s, u"/sys/block"_s, u"write"_s);
    const QString net = u"/sys/class/net"_s;
    m_downloads = devices(u"network"_s, net, u"download"_s);
    m_uploads = devices(u"network"_s, net, u"upload"_s);
    m_received = devices(u"network"_s, net, u"totalDownload"_s);
    m_sent = devices(u"network"_s, net, u"totalUpload"_s);
    m_wifi.clear();
    for (const QString &id : std::as_const(m_downloads)) {
        const QString device = id.section(u'/', 0, 1);
        if (QFile::exists(net + u'/' + device.section(u'/', 1) + u"/wireless"_s)) {
            m_wifi = device;
        }
    }
    // the one in use: the Wi-Fi, or else the first with a cable in it
    QString inUse = m_wifi.section(u'/', 1);
    for (const QString &id : std::as_const(m_downloads)) {
        const QString device = id.section(u'/', 1, 1);
        QFile state(net + u'/' + device + u"/operstate"_s);
        if (inUse.isEmpty() && state.open(QIODevice::ReadOnly) && state.readAll().trimmed() == "up") {
            inUse = device;
        }
    }
    if (inUse.isEmpty() && !m_downloads.isEmpty()) {
        inUse = m_downloads.constFirst().section(u'/', 1, 1);
    }
    m_networkCard = inUse.isEmpty() ? Hardware::Name() : Hardware::network(inUse);
    QStringList graphics;
    m_diskHeat.clear();
    for (const QString &id : ids) {
        if (id.startsWith("gpu/gpu"_L1) && id.endsWith("/usage"_L1)) {
            graphics.append(id.section(u'/', 0, 1));
        } else if (id.startsWith("lmsensors/nvme"_L1) && id.endsWith("/temp1"_L1) && m_diskHeat.isEmpty()) {
            m_diskHeat = id;
        }
    }

    for (const QStringList &list : {m_diskReads, m_diskWrites, m_downloads, m_uploads}) {
        for (const QString &id : list) {
            want(id);
        }
    }
    for (const QStringList &list : {m_received, m_sent}) {
        for (const QString &id : list) {
            want(id, true);
        }
    }
    if (!m_wifi.isEmpty()) {
        want(m_wifi + u"/network"_s, true);
        want(m_wifi + u"/signal"_s, true);
    }
    if (!m_diskHeat.isEmpty()) {
        want(m_diskHeat, true);
    }
    findCards(all, graphics);
    // (a device that went away and came back has new sensors under the old names)
    std::erase_if(m_metrics, [&all](const auto &item) {
        const auto status = item.second->sensor.status();
        return (status == Sensor::Status::Error || status == Sensor::Status::Removed) && !all.contains(item.first);
    });
}

// The first graphics card is always measured. The others, of a laptop with two say, only while the page is open: asking
// a sleeping one how it is would keep it awake.
void Machine::findCards(const QSet<QString> &all, QStringList devices)
{
    std::sort(devices.begin(), devices.end());
    // (what is set aside for a virtual machine is not another card)
    const auto graphics = Hardware::numbered(Hardware::graphics(), devices.size());
    const auto known = [&graphics](const QString &device) {
        return graphics.value(device.mid(7).toInt()); // (of "gpu/gpu1")
    };
    devices.removeIf([&known](const QString &device) {
        return known(device).copy;
    });
    m_gpu = devices.value(0);
    Card *first = card(u"gpu"_s);
    first->device = m_gpu;
    if (m_gpu.isEmpty()) {
        // (without a device it is not measured any more, and would stay as it is)
        first->ready = false;
        first->history = History(length());
    }
    m_cards.removeIf([&devices](const Card &c) {
        return c.id.startsWith("gpu:"_L1) && !devices.mid(1).contains(c.device);
    });
    for (qsizetype i = 0; i < devices.size(); ++i) {
        const QString &device = devices[i];
        want(device + u"/usage"_s, i > 0);
        if (all.contains(device + u"/name"_s)) {
            want(device + u"/name"_s);
        }
        for (const QString &name : {u"usedVram"_s, u"totalVram"_s, u"temperature"_s, u"coreFrequency"_s}) {
            if (all.contains(device + u'/' + name)) {
                want(device + u'/' + name, true);
            }
        }
        if (i > 0 && std::none_of(m_cards.cbegin(), m_cards.cend(), [&device](const Card &c) {
                return c.device == device;
            })) {
            const QString number = device.mid(7); // (of "gpu/gpu1")
            m_cards.append({.id = u"gpu:"_s + number, .name = u"GPU %1"_s.arg(i + 1), .title = t("Graphics card", "Scheda grafica"), .color = u"#b0563f"_s, .history = History(length()), .device = device});
        }
    }
    for (Card &c : m_cards) {
        c.folder = c.device.isEmpty() ? QString() : known(c.device).folder;
        c.share = Hardware::graphicsShare(c.folder);
        c.fastest = Hardware::graphicsClock(c.folder).fastest;
    }
    if (!card(m_chosen)) {
        setChosen(u"cpu"_s);
    }
}

QString Machine::deviceSignature() const
{
    // (also a disk that is plugged in)
    QString signature = QDir(u"/sys/block"_s).entryList(QDir::Dirs | QDir::NoDotAndDotDot).join(u' ') + u'\n';
    const QDir folder(u"/sys/class/net"_s);
    const auto names = folder.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &name : names) {
        QFile state(folder.filePath(name) + u"/operstate"_s);
        signature += name + u':' + (state.open(QIODevice::ReadOnly) ? QString::fromLatin1(state.readAll().trimmed()) : QString()) + u' ';
    }
    return signature;
}

std::optional<double> Machine::value(const QString &id, Over over) const
{
    const auto it = m_metrics.find(id);
    if (it == m_metrics.end() || !it->second->ready(over)) {
        return std::nullopt;
    }
    return it->second->means[size_t(over)].figure;
}

bool Machine::fresh(const QString &id) const
{
    const auto it = m_metrics.find(id);
    return it != m_metrics.end() && it->second->fresh();
}

std::optional<double> Machine::sum(const QStringList &ids, Over over) const
{
    std::optional<double> total;
    for (const QString &id : ids) {
        if (const auto one = value(id, over)) {
            total = total.value_or(0) + *one;
        }
    }
    return total;
}

// a temperature: 0 is what a sensor says when it has nothing to say
std::optional<double> Machine::warm(const QString &id) const
{
    const auto degrees = value(id);
    return degrees && *degrees > 0 ? degrees : std::nullopt;
}

QString Machine::text(const QString &id) const
{
    const auto it = m_metrics.find(id);
    return it != m_metrics.end() && it->second->answers() ? it->second->sensor.value().toString() : QString();
}

void Machine::setResting(bool resting)
{
    if (resting) {
        // Another window over this one, for a moment: whoever comes back finds the minute that has passed.
        m_letGo.start();
        return;
    }
    m_letGo.stop();
    for (const auto &item : m_metrics) {
        item.second->forget(Over::List); // (the list did stop, and its next mean is not to be of all this time)
    }
    if (m_resting) {
        m_resting = false;
        m_draw.start(m_pace);
        for (const auto &item : m_metrics) {
            item.second->enable(!item.second->onlyDetailed || m_detailed);
        }
    }
    Q_EMIT updated();
}

void Machine::callIn(int ms)
{
    m_call.start(ms);
}

void Machine::letGo()
{
    m_resting = true;
    m_startAgain = true;
    m_draw.stop();
    for (const auto &item : m_metrics) {
        item.second->enable(false);
    }
}

std::optional<double> Machine::cpu(Over over) const
{
    return value(u"cpu/all/usage"_s, over);
}

std::optional<double> Machine::memoryUsed(Over over) const
{
    const auto used = value(u"memory/physical/used"_s, over);
    const double total = memoryTotal(over);
    return used && total > 0 ? std::optional(*used / total) : std::nullopt;
}

std::optional<double> Machine::memoryCache(Over over) const
{
    // (What is neither used nor free. The sensor of the cache also counts what programs share with each other, and
    // the one of the free memory counts the cache as free: the kernel says it as it is.)
    static const QRegularExpression line(u"^MemFree:\\s+(\\d+) kB"_s, QRegularExpression::MultilineOption);
    const auto used = memoryUsed(over);
    QFile info(u"/proc/meminfo"_s);
    if (!used || !info.open(QIODevice::ReadOnly)) {
        return std::nullopt;
    }
    const auto free = line.match(QString::fromLatin1(info.readAll()));
    return free.hasMatch() ? std::optional(std::max(0.0, memoryTotal(over) * (1 - *used) - free.captured(1).toDouble() * 1024)) : std::nullopt;
}

double Machine::memoryTotal(Over over) const
{
    return value(u"memory/physical/total"_s, over).value_or(0);
}

std::optional<double> Machine::disk(Over over) const
{
    const auto read = sum(m_diskReads, over);
    const auto written = sum(m_diskWrites, over);
    return read || written ? std::optional(read.value_or(0) + written.value_or(0)) : std::nullopt;
}

std::optional<double> Machine::network(Over over) const
{
    const auto down = sum(m_downloads, over);
    const auto up = sum(m_uploads, over);
    return down || up ? std::optional(down.value_or(0) + up.value_or(0)) : std::nullopt;
}

std::optional<double> Machine::gpu(Over over) const
{
    // (the busiest, as for the apps)
    std::optional<double> most;
    for (const Card &c : m_cards) {
        if (!c.device.isEmpty() && (c.device == m_gpu || fresh(c.device + u"/usage"_s))) {
            if (const auto one = busy(c, over)) {
                most = std::max(most.value_or(0), *one);
            }
        }
    }
    return most;
}

std::optional<double> Machine::busy(const Card &graphics, Over over) const
{
    const auto told = value(graphics.device + u"/usage"_s, over);
    return told ? std::optional(std::clamp(*told * graphics.share, 0.0, 100.0)) : std::nullopt;
}

std::optional<double> Machine::speed(const Card &graphics) const
{
    // (the kernel's counter also grows when others open its counters, and Plasma's helper takes it all for speed: many
    // times the fastest there is. It says 0 too, whenever the card was asleep at that moment.)
    if (const double now = graphics.fastest > 0 ? Hardware::graphicsClock(graphics.folder).now : 0; now > 0) {
        return now;
    }
    return value(graphics.device + u"/coreFrequency"_s);
}

void Machine::tick(int processCount)
{
    m_processes = processCount;
    ++m_ticks;
    for (const auto &item : m_metrics) {
        item.second->settle(Over::List);
    }
    // a cable plugged in, a Wi-Fi network joined: its sensors come a moment later
    if (const QString now = deviceSignature(); now != m_signature) {
        m_signature = now;
        m_lookAgain = 3;
    }
    if (m_lookAgain > 0) {
        --m_lookAgain;
        look();
    } else if (m_ticks % 20 == 0 && silent()) {
        askAgain();
    }
    // some computers switch cores off and on while they work
    if (const auto now = Proc::cores(); now != m_known) {
        makeCores();
        m_threads = int(m_cpuThreads.size());
        wantUsual();
    }
    updateAbout();
    Q_EMIT updated();
}

void Machine::draw()
{
    // (this goes on also when nobody looks, and a virtual machine may be started meanwhile)
    for (Card &c : m_cards) {
        if (!c.folder.isEmpty()) {
            c.share = Hardware::graphicsShare(c.folder);
        }
    }
    // (what comes before a suspension is not of the last minute)
    if (const double suspended = Proc::suspended(); suspended - m_suspended > 1) {
        m_suspended = suspended;
        m_startAgain = true;
    }
    for (const auto &item : m_metrics) {
        item.second->settle(Over::Graph);
    }
    updateCards();
    if (m_detailed && !m_letGo.isActive()) { // (or else nobody sees them: the list's own updates will do)
        Q_EMIT updated();
        Q_EMIT drawn();
    }
}

void Machine::startAgain()
{
    for (Card &c : m_cards) {
        c.history = History(length());
        for (auto &part : c.parts) {
            part.history = History(length());
        }
    }
    for (Thread &thread : m_cpuThreads) {
        thread.history = History(length());
    }
}

Machine::Card *Machine::card(const QString &id)
{
    const auto it = std::find_if(m_cards.begin(), m_cards.end(), [&id](const Card &c) {
        return c.id == id;
    });
    return it == m_cards.end() ? nullptr : &*it;
}

void Machine::updateStorage()
{
    constexpr int EveryMs = 5000; // (it changes slowly, and every disk is asked)
    if (m_storageRead.isValid() && m_storageRead.elapsed() < EveryMs) {
        return;
    }
    m_storageRead.start();
    m_storage = {};
    QFile mounts(u"/proc/self/mountinfo"_s);
    QStringList points = mounts.open(QIODevice::ReadOnly) ? Proc::mountPoints(mounts.readAll()) : QStringList();
    if (points.isEmpty()) {
        points.append(u"/"_s);
    }
    for (const QString &point : std::as_const(points)) {
        const QStorageInfo info(point);
        m_storage.total += double(info.bytesTotal());
        m_storage.used += double(info.bytesTotal() - info.bytesFree());
        m_storage.free += double(info.bytesAvailable());
    }
}

void Machine::updateCards()
{
    if (m_startAgain) {
        m_startAgain = false;
        startAgain();
    }
    updateStorage();
    for (Thread &thread : m_cpuThreads) {
        const auto figure = m_detailed && fresh(thread.sensor) ? value(thread.sensor) : std::nullopt;
        thread.ready = figure.has_value();
        thread.value = figure.value_or(0);
        thread.now = figure ? Format::number(*figure, 0) + u'%' : u"…"_s;
        if (figure) {
            thread.history.add(*figure);
        }
    }
    // (the last figure from before a pause is not one of this minute)
    const bool now = fresh(u"cpu/all/usage"_s);
    const auto show = [this, now](const QString &id, const std::optional<double> &figure, const QString &shown, const QString &sub) {
        Card *c = card(id);
        c->ready = figure.has_value();
        if (figure && now) {
            c->history.add(*figure);
        }
        // (not measured is not zero)
        c->now = figure ? shown : u"…"_s;
        c->sub = figure ? sub : QString();
        return c;
    };

    const auto part = [this, now](const QString &id, int which, const std::optional<double> &figure, const QString &shown) {
        Card::Part &p = card(id)->parts[which];
        p.now = figure ? shown : u"…"_s;
        if (figure && now) {
            p.history.add(*figure);
        }
    };

    const auto cpu = this->cpu(Over::Graph);
    QStringList sub;
    if (const auto speed = value(u"cpu/all/averageFrequency"_s); speed && *speed > 0) {
        sub.append(Format::number(*speed / 1000, 1) + u" GHz"_s);
    }
    if (const auto degrees = warm(u"cpu/all/averageTemperature"_s)) {
        sub.append(Format::number(*degrees, 0) + u" °C"_s);
    }
    show(u"cpu"_s, cpu, Format::number(cpu.value_or(0), 0) + u'%', sub.join(u" · "_s));

    const auto memory = memoryUsed(Over::Graph);
    const double memoryTotal = this->memoryTotal(Over::Graph);
    Card *c = show(u"memory"_s, memory ? std::optional(*memory * 100) : std::nullopt, Format::number(memory.value_or(0) * 100, 0) + u'%',
                   t("%1 of %2", "%1 di %2").arg(Format::number(memory.value_or(0) * memoryTotal / Format::GiB, 1), Format::size(memoryTotal)));
    c->model = Format::size(memoryTotal);
    const auto cache = memoryCache(Over::Graph);
    if (memory && cache) { // (both or none: one is drawn over the other)
        const double programs = *memory * memoryTotal;
        part(u"memory"_s, 0, *memory * 100, Format::size(programs));
        part(u"memory"_s, 1, (programs + *cache) / memoryTotal * 100, Format::size(*cache));
    }

    const auto disk = this->disk(Over::Graph);
    c = show(u"disk"_s, disk, Format::speed(disk.value_or(0)), t("%1 used", "%1 occupati").arg(Format::size(m_storage.used)));
    c->model = t("%1 in all", "%1 in tutto").arg(Format::size(m_storage.total));

    const auto read = sum(m_diskReads);
    const auto written = sum(m_diskWrites);
    part(u"disk"_s, 0, read, Format::speed(read.value_or(0)));
    part(u"disk"_s, 1, written, Format::speed(written.value_or(0)));

    const auto network = this->network(Over::Graph);
    part(u"network"_s, 0, sum(m_downloads), Format::speed(sum(m_downloads).value_or(0)));
    part(u"network"_s, 1, sum(m_uploads), Format::speed(sum(m_uploads).value_or(0)));
    const double down = sum(m_downloads).value_or(0) / Format::MiB;
    const double up = sum(m_uploads).value_or(0) / Format::MiB;
    c = show(u"network"_s, network, Format::speed(network.value_or(0)), u"↓ %1 · ↑ %2"_s.arg(Format::number(down, 1), Format::number(up, 1)));
    c->name = m_wifi.isEmpty() ? t("Network", "Rete") : u"Wi‑Fi"_s;
    c->hardware = m_networkCard;
    c->model = m_wifi.isEmpty() ? t("by cable", "via cavo") : text(m_wifi + u"/network"_s);

    for (const QString &id : {u"disk"_s, u"network"_s}) {
        Card *rate = card(id);
        const auto &values = rate->history.values();
        rate->top = rateTop(values.isEmpty() ? 0 : *std::max_element(values.cbegin(), values.cend()));
    }

    for (Card &one : m_cards) {
        if (one.device.isEmpty()) {
            continue;
        }
        const auto gpu = one.device == m_gpu || fresh(one.device + u"/usage"_s) ? busy(one, Over::Graph) : std::nullopt;
        const auto video = value(one.device + u"/usedVram"_s);
        show(one.id, gpu, Format::number(gpu.value_or(0), 0) + u'%', video ? t("%1 used", "%1 usati").arg(Format::size(*video)) : QString());
        const QString name = text(one.device + u"/name"_s);
        one.model = shortGpu(name);
        one.hardware = {.brief = one.model, .full = name};
    }
}

QVariantList Machine::facts(const QString &id) const
{
    QVariantList list;
    const auto size = [](double bytes) {
        return bytes > 0 ? Format::size(bytes) : u"0 MB"_s;
    };
    const auto rate = [](double bytes) {
        return Format::number(bytes / Format::MiB, 1) + u" MB/s"_s;
    };
    if (id == "cpu"_L1) {
        if (const auto speed = value(u"cpu/all/averageFrequency"_s); speed && *speed > 0) {
            list.append(fact("Speed", "Velocità", Format::number(*speed / 1000, 1) + u" GHz"_s));
        }
        if (const auto degrees = warm(u"cpu/all/averageTemperature"_s)) {
            list.append(fact("Temperature", "Temperatura", Format::number(*degrees, 0) + u" °C"_s));
        }
        if (m_cores > 0) {
            const auto saving = std::count_if(m_coreUse.cbegin(), m_coreUse.cend(), [](const CoreUse &core) {
                return core.saving;
            });
            const QString cores = twoKinds() ? u"%1 P + %2 E"_s.arg(m_coreUse.size() - saving).arg(saving) : QString::number(m_cores);
            list.append(fact("Cores and threads", "Core e thread", twoKinds() ? t("%1, %2 threads", "%1, %2 thread").arg(cores).arg(m_threads) : t("%1 and %2", "%1 e %2").arg(cores).arg(m_threads)));
        }
        list.append(fact("Processes", "Processi", QString::number(m_processes)));
        if (const auto load = value(u"cpu/loadaverages/loadaverage1"_s)) {
            list.append(fact("Average load", "Carico medio", Format::number(*load, 1)));
        }
    } else if (id == "memory"_L1) {
        const double total = memoryTotal();
        const double used = memoryUsed().value_or(0) * total;
        list.append(fact("In use", "In uso", size(used)));
        list.append(fact("Free for the apps", "Libera per le app", size(total - used)));
        if (const auto cache = memoryCache() ? memoryCache() : value(u"memory/physical/cache"_s)) {
            list.append(fact("File cache", "Cache dei file", size(*cache)));
        }
        const auto swap = value(u"memory/swap/total"_s);
        if (const auto used = value(u"memory/swap/used"_s); used && swap && *swap > 0) {
            list.append(fact("Swap", "Scambio", t("%1 of %2", "%1 di %2").arg(size(*used), size(*swap))));
        }
    } else if (id == "disk"_L1) {
        if (const auto read = sum(m_diskReads)) {
            list.append(fact("Reading", "Lettura", rate(*read)));
        }
        if (const auto written = sum(m_diskWrites)) {
            list.append(fact("Writing", "Scrittura", rate(*written)));
        }
        list.append(fact("Used", "Occupato", size(m_storage.used)));
        list.append(fact("Free", "Libero", size(m_storage.free)));
        if (const auto degrees = warm(m_diskHeat)) {
            list.append(fact("Temperature", "Temperatura", Format::number(*degrees, 0) + u" °C"_s));
        }
    } else if (id == "network"_L1) {
        if (const auto down = sum(m_downloads)) {
            list.append(fact("Receiving", "Ricezione", rate(*down)));
        }
        if (const auto up = sum(m_uploads)) {
            list.append(fact("Sending", "Invio", rate(*up)));
        }
        if (const auto received = sum(m_received)) {
            list.append(fact("Received so far", "Ricevuti finora", size(*received)));
        }
        if (const auto sent = sum(m_sent)) {
            list.append(fact("Sent so far", "Inviati finora", size(*sent)));
        }
        // (0 is what it says until it has looked)
        if (const auto strength = m_wifi.isEmpty() ? std::nullopt : value(m_wifi + u"/signal"_s); strength && *strength > 0) {
            list.append(fact("Wi‑Fi signal", "Segnale Wi‑Fi", Format::number(*strength, 0) + u'%'));
        }
    } else if (id.startsWith("gpu"_L1)) {
        const auto of = std::find_if(m_cards.cbegin(), m_cards.cend(), [&id](const Card &c) {
            return c.id == id;
        });
        if (of == m_cards.cend()) {
            return list;
        }
        const QString device = of->device;
        if (const auto used = value(device + u"/usedVram"_s)) {
            const double total = value(device + u"/totalVram"_s).value_or(0);
            list.append(fact("Video memory", "Memoria video", total > 0 ? t("%1 of %2", "%1 di %2").arg(size(*used), size(total)) : size(*used)));
        }
        if (const auto degrees = warm(device + u"/temperature"_s)) {
            list.append(fact("Temperature", "Temperatura", Format::number(*degrees, 0) + u" °C"_s));
        }
        if (const auto speed = this->speed(*of); speed && *speed > 0) {
            list.append(fact("Speed", "Frequenza", Format::number(*speed, 0) + u" MHz"_s));
        }
    }
    return list;
}

QVariantList Machine::cards() const
{
    QVariantList list;
    for (const Card &c : m_cards) {
        if (c.ready) {
            list.append(QVariantMap{{u"id"_s, c.id},
                                    {u"name"_s, c.name},
                                    {u"now"_s, c.now},
                                    {u"sub"_s, c.sub},
                                    {u"hardware"_s, c.hardware.brief},
                                    {u"hardwareFull"_s, c.hardware.full},
                                    {u"color"_s, c.color},
                                    {u"values"_s, QVariant::fromValue(c.history.values())},
                                    {u"top"_s, c.top}});
        }
    }
    return list;
}

// the value at the upper edge of its graph: of the rates in two lines, by the higher of the two
double Machine::topOf(const Card &one) const
{
    if ((one.id != "disk"_L1 && one.id != "network"_L1) || !one.separate) {
        return one.top;
    }
    double highest = 0;
    for (const auto &part : one.parts) {
        const auto &values = part.history.values();
        highest = values.isEmpty() ? highest : std::max(highest, *std::max_element(values.cbegin(), values.cend()));
    }
    return rateTop(highest);
}

double Machine::span() const
{
    const auto of = [this](const History &history) {
        const auto &values = history.values();
        if (values.size() < length()) {
            return std::numeric_limits<double>::infinity();
        }
        const auto [least, most] = std::minmax_element(values.cbegin(), values.cend());
        return *most - *least;
    };
    double widest = 0;
    double top = 100;
    if (m_byCore && m_chosen == "cpu"_L1) {
        for (const Thread &thread : m_cpuThreads) {
            widest = std::max(widest, of(thread.history));
        }
    } else {
        for (const Card &c : m_cards) {
            if (c.id != m_chosen) {
                continue;
            }
            top = topOf(c);
            if (c.parts.isEmpty() || !c.separate) {
                widest = of(c.history);
            } else {
                for (const auto &part : c.parts) {
                    widest = std::max(widest, of(part.history));
                }
            }
        }
    }
    return top > 0 ? std::min(1.0, widest / top) : 1;
}

QVariantMap Machine::current() const
{
    for (const Card &c : m_cards) {
        if (c.id == m_chosen) {
            const bool rates = c.id == "disk"_L1 || c.id == "network"_L1;
            QVariantList lines;
            const double top = topOf(c);
            if (!c.parts.isEmpty() && (!rates || c.separate)) {
                for (const auto &part : c.parts) {
                    lines.append(QVariantMap{{u"name"_s, part.name}, {u"now"_s, part.now}, {u"values"_s, QVariant::fromValue(part.history.values())}});
                }
            }
            QStringList scale; // (what the graph's level lines are worth, from the top)
            for (int quarter = 4; quarter > 0; --quarter) {
                const double share = quarter / 4.0;
                scale.append(rates                  ? rateText(top * share)
                                 : c.id == "memory"_L1 ? Format::size(memoryTotal() * share)
                                                       : Format::number(100 * share, 0) + u'%');
            }
            scale.append(rates || c.id == "memory"_L1 ? u"0"_s : u"0%"_s);
            return {{u"id"_s, c.id},
                    {u"scale"_s, scale},
                    {u"lines"_s, lines},
                    {u"rates"_s, rates},
                    {u"ready"_s, c.ready},
                    {u"title"_s, c.title},
                    {u"model"_s, c.model},
                    {u"now"_s, c.now},
                    {u"color"_s, c.color},
                    {u"values"_s, QVariant::fromValue(c.history.values())},
                    {u"top"_s, top},
                    {u"facts"_s, facts(c.id)}};
        }
    }
    return {};
}

QString Machine::chosen() const
{
    return m_chosen;
}

void Machine::setChosen(const QString &id)
{
    if (m_chosen != id) {
        m_chosen = id;
        Q_EMIT updated();
        Q_EMIT chosenChanged();
    }
}

bool Machine::detailed() const
{
    return m_detailed;
}

void Machine::setDetailed(bool detailed)
{
    if (m_detailed == detailed) {
        return;
    }
    m_detailed = detailed;
    // (they are measured only while this page is open: a new minute begins)
    for (Thread &thread : m_cpuThreads) {
        thread.history = History(length());
        thread.ready = false;
    }
    for (Card &c : m_cards) {
        if (c.id.startsWith("gpu:"_L1)) {
            c.history = History(length());
        }
    }
    for (const auto &item : m_metrics) {
        item.second->enable(!m_resting && (!item.second->onlyDetailed || detailed));
    }
    Q_EMIT updated();
}

bool Machine::byCore() const
{
    return m_byCore;
}

void Machine::setByCore(bool byCore)
{
    if (m_byCore != byCore) {
        m_byCore = byCore;
        KSharedConfig::openConfig()->group(u"Performance"_s).writeEntry("ByCore", byCore);
        Q_EMIT updated();
    }
}

bool Machine::separate() const
{
    return std::any_of(m_cards.cbegin(), m_cards.cend(), [this](const Card &c) {
        return c.id == m_chosen && c.separate;
    });
}

void Machine::setSeparate(bool separate)
{
    if (Card *c = card(m_chosen); c && c->separate != separate) {
        c->separate = separate;
        KSharedConfig::openConfig()->group(u"Performance"_s).writeEntry(u"Separate-"_s + c->id, separate);
        Q_EMIT updated();
    }
}

int Machine::pace() const
{
    return m_pace;
}

void Machine::setPace(int pace)
{
    if (m_pace == pace || std::ranges::count(Paces, pace) == 0) {
        return;
    }
    m_pace = pace;
    m_flowing = m_flowing && pace == Paces.front();
    KSharedConfig::openConfig()->group(u"Performance"_s).writeEntry("Pace", pace);
    for (Card &c : m_cards) {
        c.history.stretch(length());
        for (auto &part : c.parts) {
            part.history.stretch(length());
        }
    }
    for (Thread &thread : m_cpuThreads) {
        thread.history.stretch(length());
    }
    if (!m_resting) {
        m_draw.start(m_pace);
    }
    Q_EMIT updated();
}

bool Machine::flowing() const
{
    return m_flowing;
}

void Machine::setFlowing(bool flowing)
{
    if (m_flowing == flowing) {
        return;
    }
    m_flowing = flowing;
    KSharedConfig::openConfig()->group(u"Performance"_s).writeEntry("Flowing", flowing);
    if (flowing) {
        setPace(Paces.front());
    }
    Q_EMIT updated();
}

int Machine::length() const
{
    return 60000 / m_pace + 1;
}

bool Machine::byThread() const
{
    return m_byThread;
}

void Machine::setByThread(bool byThread)
{
    if (m_byThread != byThread) {
        m_byThread = byThread;
        KSharedConfig::openConfig()->group(u"Performance"_s).writeEntry("ByThread", byThread);
        Q_EMIT updated();
    }
}

QString Machine::twoThreads() const
{
    const bool two = std::any_of(m_coreUse.cbegin(), m_coreUse.cend(), [](const CoreUse &core) {
        return core.threads.size() > 1;
    });
    return !two ? QString() : m_intel ? u"Hyper-Threading"_s : u"SMT"_s;
}

bool Machine::twoKinds() const
{
    return !m_coreUse.isEmpty() && m_coreUse.constFirst().saving != m_coreUse.constLast().saving;
}

QVariantList Machine::cores() const
{
    QVariantList list;
    if (!m_byCore) {
        return list;
    }
    for (const CoreUse &core : m_coreUse) {
        QVariantList threads;
        for (const int i : core.threads) {
            const Thread &thread = m_cpuThreads[i];
            threads.append(QVariantMap{{u"now"_s, thread.ready ? thread.now : u"…"_s}, {u"value"_s, thread.value}, {u"values"_s, QVariant::fromValue(thread.history.values())}});
        }
        if (m_byThread && threads.size() > 1) {
            for (int i = 0; i < threads.size(); ++i) {
                list.append(QVariantMap{{u"name"_s, core.name}, {u"saving"_s, core.saving}, {u"thread"_s, i + 1}, {u"threads"_s, QVariantList{threads[i]}}});
            }
        } else {
            list.append(QVariantMap{{u"name"_s, core.name}, {u"saving"_s, core.saving}, {u"thread"_s, 0}, {u"threads"_s, threads}});
        }
    }
    return list;
}

bool Machine::silent() const
{
    // (a few seconds are its right: the service may have to be started)
    return m_ticks > 4 && !value(u"cpu/all/usage"_s) && !value(u"memory/physical/used"_s);
}

QString Machine::name() const
{
    return m_name;
}

QVariantMap Machine::system() const
{
    return {{u"value"_s, m_system.brief}, {u"tip"_s, m_system.full}};
}

QVariantList Machine::about() const
{
    return m_about;
}

void Machine::updateAbout()
{
    QVariantList list;
    const auto add = [&list](const QString &name, const QString &value, const QString &tip = {}) {
        if (!value.isEmpty()) {
            list.append(QVariantMap{{u"name"_s, name}, {u"value"_s, value}, {u"tip"_s, tip == value ? QString() : tip}});
        }
    };
    add(u"Plasma"_s, m_plasma);
    add(u"Kernel"_s, m_kernel.brief, m_kernel.full);
    add(u"CPU"_s, briefCpu(m_cpuModel), m_cpuModel);
    QStringList cards;
    QStringList names;
    for (const Card &one : std::as_const(m_cards)) {
        if (!one.device.isEmpty() && !one.hardware.brief.isEmpty()) {
            cards.append(one.hardware.brief);
            names.append(one.hardware.full);
        }
    }
    add(u"GPU"_s, cards.join(u" + "_s), names.join(u'\n'));
    if (const double total = memoryTotal(); total > 0) {
        add(t("Memory", "Memoria"), Format::number(total / Format::GiB, 0) + u" GB"_s, card(u"memory"_s)->hardware.full);
    }
    add(t("On for", "Acceso da"), Format::duration(Proc::uptime()));
    if (list != m_about) {
        m_about = list;
        Q_EMIT aboutChanged();
    }
}
