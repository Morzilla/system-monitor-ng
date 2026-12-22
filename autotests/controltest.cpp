/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// Closing and slowing down, on processes this test starts itself: copies of this same program that only wait. The
// message to systemd goes to a stand-in on a bus of the test's own.
#include "admin.h"
#include "export.h"
#include "hardware.h"
#include "processcontrol.h"

#include <QCoreApplication>
#include <QDBusArgument>
#include <QDBusMessage>
#include <QDBusVirtualObject>
#include <QDir>
#include <QFileInfo>
#include <QScopeGuard>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

#include <csignal>
#include <memory>
#include <optional>
#include <thread>

#include <sys/resource.h>
#include <unistd.h>

using namespace Qt::StringLiterals;
using Outcome = ProcessControl::Outcome;

namespace
{
struct Child {
    QProcess process;
    ProcessId id;
    bool running()
    {
        process.waitForFinished(100);
        return process.state() == QProcess::Running;
    }
    ~Child()
    {
        process.kill();
        process.waitForFinished();
    }
};

int niceOf(qint64 id)
{
    return getpriority(PRIO_PROCESS, id_t(id));
}

// (what it says is waited for)
ProcessControl::Slowed slow(ProcessControl &control, const QList<ProcessId> &processes, const QList<Unit> &units, bool slow)
{
    std::optional<ProcessControl::Slowed> result;
    control.setSlow(processes, units, slow, [&result](const ProcessControl::Slowed &slowed) {
        result = slowed;
    });
    [[maybe_unused]] const bool ok = QTest::qWaitFor([&result] {
        return result.has_value();
    }, 12000);
    return result.value_or(ProcessControl::Slowed{.outcome = Outcome::Gone});
}

class StandIn : public QDBusVirtualObject
{
public:
    QList<QDBusMessage> calls;
    QString introspect(const QString &) const override
    {
        return {};
    }
    bool handleMessage(const QDBusMessage &message, const QDBusConnection &connection) override
    {
        calls.append(message);
        return connection.send(message.createReply());
    }
};
}

class ControlTest : public QObject
{
    Q_OBJECT

    // (@p name: the program is copied under it, since a process is known by its file)
    std::unique_ptr<Child> start(const QString &name = u"harmless"_s, const QString &how = u"--wait"_s)
    {
        const QString file = m_folder.filePath(name);
        if (!QFile::exists(file)) {
            QFile::copy(QCoreApplication::applicationFilePath(), file);
        }
        auto child = std::make_unique<Child>();
        child->process.start(file, {how});
        // (it says when it is ready, with its signals set)
        if (child->process.waitForStarted() && child->process.waitForReadyRead()) {
            child->id = {child->process.processId(), Proc::startTime(child->process.processId())};
        }
        return child;
    }

    QTemporaryDir m_folder;
    // (never used by the signals: a connection to nothing, so that a mistake here cannot reach the real systemd)
    ProcessControl m_control{QDBusConnection(u"none"_s)};

    ProcessControl::Slowed slow(const QList<ProcessId> &processes, const QList<Unit> &units, bool slow)
    {
        return ::slow(m_control, processes, units, slow);
    }
    // the one process below another, once there is one
    static ProcessId childOf(qint64 pid)
    {
        ProcessId found;
        [[maybe_unused]] const bool ok = QTest::qWaitFor([&] {
            const auto pids = Proc::all();
            for (const qint64 one : pids) {
                if (const auto stat = Proc::stat(one); stat && stat->ppid == pid && stat->state != 'Z') {
                    found = {one, stat->startTime};
                    return true;
                }
            }
            return false;
        }, 3000);
        return found;
    }
    static bool runs(const ProcessId &process)
    {
        const auto now = Proc::stat(process.pid);
        return now && now->startTime == process.startTime && now->state != 'Z';
    }

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(m_folder.isValid());
    }

    void facts()
    {
        const auto child = start(u"odd) (name"_s);
        const auto facts = Proc::read(child->id.pid);
        QVERIFY(facts);
        QCOMPARE(facts->ppid, QCoreApplication::applicationPid());
        QCOMPARE(facts->name, u"odd) (name"_s);
        QCOMPARE(Proc::name(child->id.pid), u"odd) (name"_s);
        QCOMPARE(facts->uid, qint64(getuid()));
        QCOMPARE(facts->startTime, child->id.startTime);
        QVERIFY(facts->startTime > 0);
        QVERIFY(facts->exe.endsWith("odd) (name"_L1));
        QVERIFY(Proc::pss(child->id.pid) > 0);
        QVERIFY(!Proc::read(0));
    }

    void close()
    {
        const auto child = start();
        QVERIFY(child->id.startTime > 0);
        QCOMPARE(m_control.signal(child->id, SIGTERM), Outcome::Done);
        QVERIFY(child->process.waitForFinished(3000));
        QCOMPARE(child->process.exitCode(), 3); // (it was asked, and left by itself)
        QCOMPARE(m_control.signal(child->id, SIGTERM), Outcome::Gone);
    }

    void force()
    {
        const auto child = start(u"stubborn"_s, u"--ignore"_s);
        QCOMPARE(m_control.signal(child->id, SIGTERM), Outcome::Done);
        QVERIFY(child->running());
        QCOMPARE(m_control.signal(child->id, SIGKILL), Outcome::Done);
        QVERIFY(child->process.waitForFinished(3000));
        QCOMPARE(child->process.exitStatus(), QProcess::CrashExit);
    }

    void anotherProcessWithTheSamePid()
    {
        const auto child = start();
        // the list remembers a process that had this PID before
        const ProcessId before{child->id.pid, child->id.startTime - 1};
        QCOMPARE(m_control.signal(before, SIGTERM), Outcome::Gone);
        QCOMPARE(m_control.signal(before, SIGKILL), Outcome::Gone);
        QCOMPARE(slow({before}, {}, true).outcome, Outcome::Gone);
        QCOMPARE(niceOf(child->id.pid), niceOf(0));
        QVERIFY(child->running());
        // and one it never got to know
        QCOMPARE(m_control.signal({child->id.pid, 0}, SIGKILL), Outcome::Protected);
        QVERIFY(child->running());
    }

    void piecesOfTheSystem()
    {
        for (const QString &name : {u"plasmashell"_s, u"kwin_wayland"_s, u"dbus-broker"_s}) {
            const auto child = start(name);
            QVERIFY(child->id.startTime > 0);
            QCOMPARE(m_control.signal(child->id, SIGTERM), Outcome::Protected);
            QCOMPARE(m_control.signal(child->id, SIGKILL), Outcome::Protected);
            QCOMPARE(slow({child->id}, {}, true).outcome, Outcome::Protected);
            QVERIFY2(child->running(), qPrintable(name));
        }
        QCOMPARE(m_control.signal({1, Proc::startTime(1)}, SIGTERM), Outcome::Protected);
        QCOMPARE(m_control.signal({2, Proc::startTime(2)}, SIGTERM), Outcome::Protected);
    }

    void numbersThatMeanManyProcesses()
    {
        // (kill() takes 0 and negative numbers as "the whole group", "everything")
        for (const qint64 pid : {0, -1, -int(getpgrp())}) {
            QCOMPARE(m_control.signal({pid, 5}, SIGTERM), Outcome::Protected);
        }
    }

    void onlyTwoSignals()
    {
        const auto child = start();
        QCOMPARE(m_control.signal(child->id, SIGSTOP), Outcome::Refused);
        QCOMPARE(m_control.signal(child->id, 0), Outcome::Refused);
        QVERIFY(child->running());
    }

    void slowByNice()
    {
        const auto child = start(u"threads"_s, u"--threads"_s);
        const int usual = niceOf(child->id.pid);
        if (usual >= 10) {
            QSKIP("the test itself runs at low priority");
        }
        QVERIFY(!m_control.isSlow({child->id}, {}));
        // (one of its threads was slower than the others already: it goes back to that)
        const auto threads = Proc::threads(child->id.pid);
        QVERIFY(threads.size() >= 2);
        const qint64 slower = threads.constLast();
        QCOMPARE(setpriority(PRIO_PROCESS, id_t(slower), usual + 3), 0);

        const auto down = slow({child->id}, {}, true);
        QCOMPARE(down.outcome, Outcome::Done);
        QVERIFY(down.byNice);
        QVERIFY(!down.byShare);
        for (const qint64 thread : threads) {
            QCOMPARE(niceOf(thread), 10);
        }
        QVERIFY(m_control.isSlow({child->id}, {}));
        // again, there is nothing to do
        QCOMPARE(slow({child->id}, {}, true).outcome, Outcome::Nothing);

        const auto back = slow({child->id}, {}, false);
        if (!ProcessControl::niceNeedsPassword()) {
            QCOMPARE(niceOf(child->id.pid), usual);
            QCOMPARE(niceOf(slower), usual + 3);
            QVERIFY(back.needPassword.isEmpty());
            QVERIFY(!m_control.isSlow({child->id}, {}));
        } else {
            // not allowed without the administrator: it says for which threads, and what they had
            QCOMPARE(back.needPassword.size(), threads.size());
            for (const auto &one : back.needPassword) {
                QCOMPARE(one.nice, one.thread == slower ? usual + 3 : usual);
            }
            QVERIFY(m_control.isSlow({child->id}, {}));
        }
    }

    void slowByItself()
    {
        // a program that chose a low priority was not slowed from here, and is not to be put "back"
        for (const int own : {10, 19}) {
            const auto child = start();
            if (niceOf(child->id.pid) > own) {
                QSKIP("the test itself runs at low priority");
            }
            QCOMPARE(setpriority(PRIO_PROCESS, id_t(child->id.pid), own), 0);
            QVERIFY(!m_control.isSlow({child->id}, {}));
            const auto back = slow({child->id}, {}, false);
            QCOMPARE(back.outcome, Outcome::Nothing);
            QVERIFY(back.needPassword.isEmpty());
            QCOMPARE(slow({child->id}, {}, true).outcome, Outcome::Nothing);
            QVERIFY(!m_control.isSlow({child->id}, {}));
            QCOMPARE(niceOf(child->id.pid), own);
        }
    }

    void forceWithTheOnesBornSince()
    {
        // it starts a new one all the time, each in a process group of its own; one was there before the question
        const auto child = start(u"breeder"_s, u"--breed"_s);
        const ProcessId known = childOf(child->id.pid);
        QVERIFY(known.startTime > 0);
        QTest::qWait(300);
        QList<ProcessId> born;
        const auto pids = Proc::all();
        for (const qint64 pid : pids) {
            if (const auto stat = Proc::stat(pid); stat && stat->ppid == child->id.pid && pid != known.pid) {
                born.append({pid, stat->startTime});
            }
        }
        QVERIFY(!born.isEmpty());

        QList<ProcessId> ended;
        QCOMPARE(m_control.end({child->id}, {}, [&known](const ProcessId &process) {
            return process == known;
        }, &ended), Outcome::Done);
        QVERIFY(ended.contains(child->id));
        QVERIFY(child->process.waitForFinished(3000));
        for (const ProcessId &process : born) {
            QVERIFY(ended.contains(process));
            QTRY_VERIFY(!runs(process));
        }
        // the one that was not asked about is left alone
        QVERIFY(!ended.contains(known));
        QVERIFY(runs(known));
        QCOMPARE(m_control.signal(known, SIGKILL), Outcome::Done);
    }

    void forceWhatHasGone()
    {
        // it closed while the question was on the screen, and another one was opened: nobody asked about that
        const auto first = start();
        const ProcessId asked = first->id;
        first->process.kill();
        QVERIFY(first->process.waitForFinished(3000));
        const auto second = start();
        QList<ProcessId> ended;
        QCOMPARE(m_control.end({asked}, {}, [](const ProcessId &) {
            return false;
        }, &ended), Outcome::Gone);
        QVERIFY(ended.isEmpty());
        QVERIFY(second->running());
    }

    void twoKindsOfCores()
    {
        // an i5-13500H's way: four fast cores with two threads, four saving ones with one
        QTemporaryDir folder;
        const auto write = [&folder](const QString &name, const QByteArray &text) {
            const QString path = folder.filePath(name);
            QVERIFY(QDir().mkpath(QFileInfo(path).path()));
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(text + '\n');
        };
        write(u"system/cpu/online"_s, "0-11");
        for (int cpu = 0; cpu < 12; ++cpu) {
            const int first = cpu / 2 * 2;
            write(u"system/cpu/cpu%1/topology/thread_siblings_list"_s.arg(cpu), cpu < 8 ? QByteArray::number(first) + '-' + QByteArray::number(first + 1) : QByteArray::number(cpu));
        }
        const auto names = [] {
            QStringList list;
            const auto cores = Proc::cores();
            for (const Core &core : cores) {
                list.append(core.name + u':' + QString::number(core.cpus.size()));
            }
            return list.join(u' ');
        };
        const auto back = qScopeGuard([] {
            Proc::setDevicesFolder(u"/sys/devices"_s);
        });
        Proc::setDevicesFolder(folder.path());
        QCOMPARE(names(), u"1:2 2:2 3:2 4:2 5:1 6:1 7:1 8:1"_s);
        Proc::setDevicesFolder(u"/nowhere"_s);
        QVERIFY(Proc::cores().isEmpty());
        write(u"cpu_core/cpus"_s, "0-7");
        write(u"cpu_atom/cpus"_s, "8-11");
        Proc::setDevicesFolder(folder.path());
        QCOMPARE(names(), u"P1:2 P2:2 P3:2 P4:2 E1:1 E2:1 E3:1 E4:1"_s);
        QVERIFY(Proc::cores().constLast().saving);
    }
    void theMemoryModules()
    {
        QHash<QString, QString> board{{u"MEMORY_DEVICE_0_SIZE"_s, u"17179869184"_s},
                                      {u"MEMORY_DEVICE_0_TYPE"_s, u"DDR4"_s},
                                      {u"MEMORY_DEVICE_0_SPEED_MTS"_s, u"3200"_s},
                                      {u"MEMORY_DEVICE_0_CONFIGURED_SPEED_MTS"_s, u"2667"_s},
                                      {u"MEMORY_DEVICE_0_MANUFACTURER"_s, u"Unknown"_s},
                                      {u"MEMORY_DEVICE_2_SIZE"_s, u"17179869184"_s},
                                      {u"MEMORY_DEVICE_2_TYPE"_s, u"DDR4"_s},
                                      {u"MEMORY_DEVICE_2_MANUFACTURER"_s, u"Hynix"_s},
                                      {u"MEMORY_DEVICE_2_SPEED_MTS"_s, u"2933"_s}};
        QCOMPARE(Hardware::memory(board).brief, u"DDR4-2667, 2 × 16 GB"_s);
        QCOMPARE(Hardware::memory(board).full, u"DDR4-2667\n16 GB\n16 GB Hynix"_s);
        board[u"MEMORY_DEVICE_2_SIZE"_s] = u"8589934592"_s;
        QCOMPARE(Hardware::memory(board).brief, u"DDR4-2667, 16 + 8 GB"_s);
        QVERIFY(Hardware::memory({{u"MEMORY_DEVICE_0_SIZE"_s, u"17179869184"_s}, {u"MEMORY_DEVICE_0_TYPE"_s, u"RAM"_s}}).brief.isEmpty());
        QVERIFY(Hardware::memory(QHash<QString, QString>()).brief.isEmpty());
    }
    void theNetworkCard()
    {
        QCOMPARE(Hardware::shortNetwork(u"RTL8852AE 802.11ax PCIe Wireless Network Adapter"_s), u"RTL8852AE 802.11ax"_s);
        QCOMPARE(Hardware::shortNetwork(u"RTL8111/8168/8211/8411 PCI Express Gigabit Ethernet Controller"_s), u"RTL8111/8168/8211/8411"_s);
        QCOMPARE(Hardware::shortNetwork(u"Wi-Fi 6 AX200"_s), u"Wi-Fi 6 AX200"_s);
        QCOMPARE(Hardware::shortNetwork(u"Ethernet Controller I225-V"_s), u"Ethernet Controller I225-V"_s);
    }
    void theTable()
    {
        const QList<QStringList> lines{{u"a;b"_s, u"say \"hi\""_s, u"1,5"_s}, {u"=1+1"_s, u"-bash"_s, QString()}};
        QCOMPARE(Export::table(lines, QLocale(QLocale::Italian, QLocale::Italy)), QByteArray("\xEF\xBB\xBF\"a;b\";\"say \"\"hi\"\"\";1,5\r\n'=1+1;'-bash;\r\n"));
        QCOMPARE(Export::table(lines, QLocale::c()), QByteArray("\xEF\xBB\xBF" "a;b,\"say \"\"hi\"\"\",\"1,5\"\r\n'=1+1,'-bash,\r\n"));
        QVERIFY(!Export::write(u"/nowhere/at/all.csv"_s, "x").isEmpty());
    }
    void coresOfAProcess()
    {
        const auto cores = Proc::cores();
        QVERIFY(!cores.isEmpty());
        if (cores.size() < 2) {
            QSKIP("one core");
        }
        const auto child = start(u"many"_s, u"--threads"_s);
        const QSet<int> all = ProcessControl::cpus({child->id});
        const QList<int> few = cores.constFirst().cpus;
        QCOMPARE(ProcessControl::setCpus({child->id}, few), Outcome::Done);
        QCOMPARE(ProcessControl::cpus({child->id}), QSet<int>(few.cbegin(), few.cend()));
        const auto threads = Proc::threads(child->id.pid);
        QVERIFY(threads.size() > 1);
        for (const qint64 thread : threads) {
            QCOMPARE(ProcessControl::cpus({{thread, 0}}), QSet<int>(few.cbegin(), few.cend()));
        }
        // and back, without a password
        QCOMPARE(ProcessControl::setCpus({child->id}, QList<int>(all.cbegin(), all.cend())), Outcome::Done);
        QCOMPARE(ProcessControl::cpus({child->id}), all);
    }
    void coresThatCannotBe()
    {
        const auto child = start();
        const QSet<int> all = ProcessControl::cpus({child->id});
        QCOMPARE(ProcessControl::setCpus({child->id}, {}), Outcome::Refused);
        QCOMPARE(ProcessControl::setCpus({child->id}, {-1}), Outcome::Refused);
        QCOMPARE(ProcessControl::setCpus({child->id}, {1 << 20}), Outcome::Refused);
        // the same PID, another process
        QCOMPARE(ProcessControl::setCpus({{child->id.pid, child->id.startTime + 1}}, {0}), Outcome::Gone);
        // with a piece of the system nothing is touched
        QCOMPARE(ProcessControl::setCpus({child->id, {1, 1}}, {0}), Outcome::Protected);
        QCOMPARE(ProcessControl::cpus({child->id}), all);
    }

    // the helper, run here as this user: what root adds to it is only that the system never says no
    void helper()
    {
        Admin admin({QStringLiteral(HELPER)});
        const auto told = [](const auto &ask) {
            std::optional<Outcome> outcome;
            ask([&outcome](Outcome one) {
                outcome = one;
            });
            [[maybe_unused]] const bool ok = QTest::qWaitFor([&outcome] {
                return outcome.has_value();
            });
            return outcome;
        };
        const auto child = start(u"plasmashell"_s, u"--threads"_s); // (a piece of the system, by its name)
        const auto signal = [&](const QList<ProcessId> &processes, int which) {
            return told([&](const Admin::Done &done) {
                admin.signal(processes, which, done);
            });
        };
        QCOMPARE(signal({child->id}, SIGTERM), Outcome::Refused); // not started yet
        admin.start();
        QCOMPARE(admin.state(), Admin::State::Asking);
        QTRY_COMPARE(admin.state(), Admin::State::On);

        QCOMPARE(signal({{1, Proc::startTime(1)}}, SIGTERM), Outcome::Protected);
        QCOMPARE(signal({{child->id.pid, child->id.startTime + 1}}, SIGKILL), Outcome::Gone);
        QVERIFY(child->running());

        const QSet<int> all = ProcessControl::cpus({child->id});
        const auto cpus = [&](const QList<int> &list) {
            return told([&](const Admin::Done &done) {
                admin.setCpus({child->id}, list, done);
            });
        };
        QCOMPARE(cpus({}), Outcome::Refused);
        QCOMPARE(cpus({1 << 20}), Outcome::Refused);
        QCOMPARE(ProcessControl::cpus({child->id}), all);
        QCOMPARE(cpus({*all.cbegin()}), Outcome::Done);
        QCOMPARE(ProcessControl::cpus({child->id}), QSet<int>{*all.cbegin()});

        QCOMPARE(told([&](const Admin::Done &done) {
            admin.setSlow({child->id}, true, done);
        }), Outcome::Done);
        QVERIFY(admin.isSlow({child->id}));
        const auto threads = Proc::threads(child->id.pid);
        for (const qint64 thread : threads) {
            QVERIFY(niceOf(thread) >= 10);
        }

        QCOMPARE(signal({child->id}, SIGTERM), Outcome::Done);
        QTRY_VERIFY(!child->running());
        admin.stop();
        QTRY_COMPARE(admin.state(), Admin::State::Off);
        QVERIFY(!admin.isSlow({child->id}));
    }
    void helperThatDoesNotStart()
    {
        Admin admin({u"/nowhere/at-all"_s});
        int failed = 0;
        connect(&admin, &Admin::failed, this, [&failed](bool refused) {
            failed += refused ? 100 : 1;
        });
        admin.start();
        QTRY_COMPARE(failed, 1);
        QCOMPARE(admin.state(), Admin::State::Off);
        Admin closed({u"/bin/sh"_s, u"-c"_s, u"exit 126"_s});
        connect(&closed, &Admin::failed, this, [&failed](bool refused) {
            failed += refused ? 100 : 1;
        });
        closed.start();
        QTRY_COMPARE(failed, 101);
    }
    void nothingIsSlowedWithAPieceOfTheSystem()
    {
        const auto child = start();
        const auto shell = start(u"plasmashell"_s);
        const int usual = niceOf(child->id.pid);
        QCOMPARE(slow({child->id, shell->id}, {}, true).outcome, Outcome::Protected);
        QCOMPARE(niceOf(child->id.pid), usual);
    }

    void slowByShare()
    {
        // the unit this test runs in: only its number is read, the message goes to the stand-in
        Unit unit = Grouping::parseUnit(Proc::cgroup(QCoreApplication::applicationPid()));
        unit.app = true;
        unit.name = u"app-test-1.scope"_s;
        if (!ProcessControl::hasShare(unit) || m_control.isSlow({}, {unit})) {
            QSKIP("no unit with a usual share of the processor here");
        }
        QFile config(m_folder.filePath(u"bus.conf"_s));
        QVERIFY(config.open(QIODevice::WriteOnly));
        config.write("<!DOCTYPE busconfig PUBLIC \"-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN\" \"http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd\">"
                     "<busconfig><type>session</type><listen>unix:dir="
                     + m_folder.path().toUtf8()
                     + "</listen><auth>EXTERNAL</auth><policy context=\"default\"><allow send_destination=\"*\" eavesdrop=\"true\"/><allow eavesdrop=\"true\"/><allow "
                       "own=\"*\"/></policy></busconfig>");
        config.close();
        QProcess daemon;
        daemon.start(u"dbus-daemon"_s, {u"--config-file="_s + config.fileName(), u"--nofork"_s, u"--print-address"_s});
        if (!daemon.waitForStarted() || !daemon.waitForReadyRead(3000)) {
            QSKIP("no dbus-daemon");
        }
        const QString address = QString::fromUtf8(daemon.readLine().trimmed());
        StandIn systemd;
        {
            // (answered from another thread: the call waits for its answer)
            QThread thread;
            auto server = QDBusConnection::connectToBus(address, u"server"_s);
            QVERIFY(server.registerVirtualObject(u"/org/freedesktop/systemd1"_s, &systemd));
            QVERIFY(server.registerService(u"org.freedesktop.systemd1"_s));
            systemd.moveToThread(&thread);
            thread.start();

            const auto child = start();
            const int usual = niceOf(child->id.pid);
            ProcessControl control(QDBusConnection::connectToBus(address, u"client"_s));
            QCOMPARE(Grouping::parseUnit(Proc::cgroup(child->id.pid)).path, unit.path);
            const auto down = ::slow(control, {child->id}, {unit}, true);
            QCOMPARE(down.outcome, Outcome::Done);
            QVERIFY(down.byShare);
            QVERIFY(!down.byNice);
            QCOMPARE(niceOf(child->id.pid), usual); // (the share is enough, and can be undone)
            // (the stand-in changes nothing: the unit has its usual share, and there is nothing to undo)
            QCOMPARE(::slow(control, {child->id}, {unit}, false).outcome, Outcome::Nothing);

            thread.quit();
            thread.wait();
        }
        QDBusConnection::disconnectFromBus(u"client"_s);
        QDBusConnection::disconnectFromBus(u"server"_s);
        daemon.terminate();
        daemon.waitForFinished();

        QCOMPARE(systemd.calls.size(), 1);
        const QDBusMessage &call = systemd.calls.constFirst();
        QCOMPARE(call.interface(), u"org.freedesktop.systemd1.Manager"_s);
        QCOMPARE(call.member(), u"SetUnitProperties"_s);
        QCOMPARE(call.signature(), u"sba(sv)"_s); // (as systemd's own introspection gives it)
        QCOMPARE(call.arguments().at(0).toString(), unit.name);
        QCOMPARE(call.arguments().at(1).toBool(), true);
        const auto value = [](const QDBusMessage &message) {
            const auto argument = message.arguments().at(2).value<QDBusArgument>();
            QString name;
            QDBusVariant value;
            argument.beginArray();
            argument.beginStructure();
            argument >> name >> value;
            argument.endStructure();
            argument.endArray();
            return std::pair(name, value.variant());
        };
        QCOMPARE(value(call), std::pair(u"CPUWeight"_s, QVariant::fromValue(quint64(20))));
    }
};

int main(int argc, char **argv)
{
    // a child of the test: it waits, for a minute at most
    const QByteArray how = argc > 1 ? argv[1] : "";
    if (how == "--wait" || how == "--ignore" || how == "--threads" || how == "--breed") {
        signal(SIGTERM, how == "--ignore" ? SIG_IGN : [](int) {
            _exit(3);
        });
        if (how == "--threads") {
            std::thread([] {
                sleep(60);
            }).detach();
        }
        [[maybe_unused]] const auto written = write(STDOUT_FILENO, "ready\n", 6);
        alarm(60);
        for (int left = 200; how == "--breed" && left > 0; --left) {
            if (fork() == 0) {
                setpgid(0, 0);
                alarm(20);
                for (;;) {
                    pause();
                }
            }
            usleep(50000);
        }
        for (;;) {
            pause();
        }
    }
    QCoreApplication app(argc, argv);
    ControlTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "controltest.moc"
