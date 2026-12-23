/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// Which app a process goes to, and which ones are the system's.
#include "gpuuse.h"
#include "grouping.h"
#include "names.h"

#include <QTest>

#include <unistd.h>

using namespace Qt::StringLiterals;

namespace
{
constexpr qint64 Me = 1000;
const QString manager = u"/user.slice/user-1000.slice/user@1000.service/"_s;

ProcessFacts process(qint64 pid, qint64 ppid, const QString &name, const QString &cgroup, qint64 uid = Me)
{
    ProcessFacts facts;
    facts.pid = pid;
    facts.ppid = ppid;
    facts.startTime = pid;
    facts.uid = facts.realUid = uid;
    facts.name = name;
    facts.exe = uid == Me ? u"/usr/bin/"_s + name : QString();
    facts.cgroup = cgroup;
    return facts;
}

// the desktop files there are in these tests
QString desktopId(const QString &id)
{
    static const QHash<QString, QString> files{
        {u"org.kde.konsole"_s, u"org.kde.konsole"_s},
        {u"konsole"_s, u"org.kde.konsole"_s},
        {u"org.kde.kate"_s, u"org.kde.kate"_s},
        {u"kate"_s, u"org.kde.kate"_s},
        {u"brave-browser"_s, u"brave-browser"_s},
        {u"brave"_s, u"brave-browser"_s},
        {u"org.telegram.desktop"_s, u"org.telegram.desktop"_s},
        {u"git"_s, u"git-gui"_s},
    };
    return files.value(id);
}
}

class GroupingTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void unit_data()
    {
        QTest::addColumn<QString>("cgroup");
        QTest::addColumn<QString>("id");
        QTest::addColumn<bool>("app");
        QTest::addColumn<bool>("autostart");
        QTest::addColumn<bool>("login");
        QTest::newRow("scope") << manager + u"app.slice/app-org.kde.konsole-1234.scope"_s << u"org.kde.konsole"_s << true << false << false;
        QTest::newRow("tab inside") << manager + u"app.slice/app-org.kde.konsole-1234.scope/tab(77).scope"_s << u"org.kde.konsole"_s << true << false << false;
        QTest::newRow("slice around") << manager + u"app.slice/app-org.kde.konsole-1234.slice/tab(77).scope"_s << u"org.kde.konsole"_s << true << false << false;
        QTest::newRow("service") << manager + u"app.slice/app-org.kde.kate@a1b2c3.service"_s << u"org.kde.kate"_s << true << false << false;
        QTest::newRow("launcher") << manager + u"app.slice/app-flatpak-org.telegram.desktop-3310.scope"_s << u"org.telegram.desktop"_s << true << false << false;
        QTest::newRow("escaped") << manager + u"app.slice/app-brave\\x2dbrowser-99.scope"_s << u"brave-browser"_s << true << false << false;
        QTest::newRow("autostart") << manager + u"app.slice/app-org.kde.kdeconnect.daemon@autostart.service"_s << u"org.kde.kdeconnect.daemon"_s << true << true << false;
        QTest::newRow("called") << manager + u"app.slice/dbus-:1.28-org.example.Thing@0.service"_s << u"org.example.Thing"_s << false << false << false;
        QTest::newRow("snap") << manager + u"app.slice/snap.firefox.firefox-0f3a-11.scope"_s << u"firefox_firefox"_s << true << false << false;
        QTest::newRow("service of the user") << manager + u"background.slice/kde-baloo.service"_s << u"kde-baloo"_s << false << false << false;
        QTest::newRow("login") << u"/user.slice/user-1000.slice/session-7.scope"_s << u"session-7"_s << false << false << true;
        QTest::newRow("system") << u"/system.slice/cups.service"_s << u"cups"_s << false << false << false;
        QTest::newRow("nothing") << u"/"_s << QString() << false << false << false;
    }
    void unit()
    {
        QFETCH(QString, cgroup);
        const Unit unit = Grouping::parseUnit(cgroup);
        QTEST(unit.id, "id");
        QTEST(unit.app, "app");
        QTEST(unit.autostart, "autostart");
        QTEST(unit.login, "login");
        QVERIFY(cgroup.startsWith(unit.path));
    }

    void systemIsProtected()
    {
        const QString app = manager + u"app.slice/app-x-1.scope"_s;
        QVERIFY(Grouping::isProtected(process(1, 0, u"systemd"_s, u"/init.scope"_s, 0), Me));
        QVERIFY(Grouping::isProtected(process(50, 2, u"kworker/1:0"_s, u"/"_s, 0), Me));
        QVERIFY(Grouping::isProtected(process(900, 1, u"cupsd"_s, u"/system.slice/cups.service"_s, 0), Me));
        // somebody else's
        QVERIFY(Grouping::isProtected(process(901, 1, u"kate"_s, app, 1001), Me));
        // one that has gained other rights
        ProcessFacts raised = process(902, 1, u"tool"_s, app);
        raised.uid = 0;
        QVERIFY(Grouping::isProtected(raised, Me));
        // by its place, whatever its name
        QVERIFY(Grouping::isProtected(process(903, 1, u"anything"_s, manager + u"session.slice/anything.service"_s), Me));
        QVERIFY(Grouping::isProtected(process(904, 1, u"systemd"_s, manager + u"init.scope"_s), Me));
        QVERIFY(Grouping::isProtected(process(905, 1, u"thing"_s, manager + u"background.slice/plasma-thing.service"_s), Me));
        // by its name, wherever it is
        for (const QString &name : {u"plasmashell"_s, u"kwin_wayland"_s, u"kwin_wayland_wrapper"_s, u"Xwayland"_s, u"dbus-broker"_s, u"systemd"_s, u"pipewire"_s, u"startplasma-wayland"_s}) {
            QVERIFY2(Grouping::isProtected(process(906, 1, name, app), Me), qPrintable(name));
        }
        // as the kernel cuts it, when the file cannot be read
        ProcessFacts cut = process(907, 1, u"kwin_wayland_wr"_s, app);
        cut.exe.clear();
        QVERIFY(Grouping::isProtected(cut, Me));
        cut.name = u"polkit-kde-auth"_s;
        QVERIFY(Grouping::isProtected(cut, Me));
        // behind another name
        ProcessFacts renamed = process(908, 1, u"other"_s, app);
        renamed.exe = u"/usr/bin/plasmashell"_s;
        QVERIFY(Grouping::isProtected(renamed, Me));
        ProcessFacts remote = process(909, 1, u"sshd-session: me@pts/0"_s, u"/user.slice/user-1000.slice/session-7.scope"_s);
        remote.exe.clear();
        QVERIFY(Grouping::isProtected(remote, Me));

        QVERIFY(!Grouping::isProtected(process(910, 1, u"kate"_s, app), Me));
        QVERIFY(!Grouping::isProtected(process(911, 1, u"baloo_file"_s, manager + u"background.slice/kde-baloo.service"_s), Me));
    }

    void apps()
    {
        const QString konsole = manager + u"app.slice/app-org.kde.konsole-100.scope"_s;
        const QString brave = manager + u"app.slice/app-brave\\x2dbrowser-200.scope"_s;
        const QString login = u"/user.slice/user-1000.slice/session-7.scope"_s;
        const QList<ProcessFacts> processes{
            process(100, 10, u"konsole"_s, konsole),
            process(101, 100, u"bash"_s, konsole + u"/tab(1).scope"_s),
            process(102, 101, u"make"_s, konsole + u"/tab(1).scope"_s),
            process(103, 102, u"cc1plus"_s, konsole + u"/tab(1).scope"_s),
            // an editor started from the terminal, with a window of its own, and a helper of it
            process(110, 101, u"kate"_s, konsole + u"/tab(1).scope"_s),
            process(111, 110, u"git"_s, konsole + u"/tab(1).scope"_s),
            process(200, 100, u"brave"_s, brave),
            process(201, 200, u"brave"_s, brave),
            process(300, 10, u"baloo_file"_s, manager + u"background.slice/kde-baloo.service"_s),
            process(400, 10, u"plasmashell"_s, manager + u"session.slice/plasma-plasmashell.service"_s),
            process(401, 10, u"kwin_wayland"_s, manager + u"session.slice/plasma-kwin_wayland.service"_s),
            process(500, 1, u"sshd-session"_s, login),
            process(501, 500, u"bash"_s, login),
            process(502, 501, u"kate"_s, login),
            process(600, 1, u"cupsd"_s, u"/system.slice/cups.service"_s, 0),
            process(601, 1, u"kate"_s, u"/user.slice/user-1001.slice/session-9.scope"_s, 1001),
            process(602, 2, u"kworker"_s, u"/"_s, 0),
        };
        const QHash<qint64, QString> windows{{100, u"org.kde.konsole"_s}, {110, u"org.kde.kate"_s}, {200, u"brave-browser"_s}, {400, u"org.kde.plasmashell"_s}};
        const auto placed = Grouping::place(processes, Me, windows, true, desktopId);
        QCOMPARE(placed.size(), processes.size());

        for (const qint64 pid : {100, 101, 102, 103}) {
            QCOMPARE(placed[pid].key, u"app:org.kde.konsole"_s);
            QCOMPARE(placed[pid].group, Group::App);
        }
        // the editor is itself, and its helper goes with it
        QCOMPARE(placed[110].key, u"app:org.kde.kate"_s);
        QCOMPARE(placed[111].key, u"app:org.kde.kate"_s);
        // started from the terminal, but in a unit of its own
        QCOMPARE(placed[200].key, u"app:brave-browser"_s);
        QCOMPARE(placed[201].key, u"app:brave-browser"_s);
        QCOMPARE(placed[300].key, u"unit:kde-baloo"_s);
        QCOMPARE(placed[300].group, Group::Background);
        // the system's, also with a window
        QCOMPARE(placed[400].key, u"sys:plasmashell"_s);
        QCOMPARE(placed[400].group, Group::System);
        QCOMPARE(placed[401].key, u"sys:kwin"_s);
        QCOMPARE(placed[500].key, u"sys:session"_s);
        QCOMPARE(placed[501].key, u"unit:terminal"_s);
        QCOMPARE(placed[501].group, Group::Background);
        QCOMPARE(placed[502].key, u"app:org.kde.kate"_s);
        QCOMPARE(placed[600].key, u"sys:services"_s);
        QCOMPARE(placed[601].key, u"sys:users"_s);
        QCOMPARE(placed[601].group, Group::System);
        QCOMPARE(placed[602].key, u"sys:kernel"_s);

        // no app ever holds a piece of the system: the buttons act on every process of an app
        for (const ProcessFacts &facts : processes) {
            QCOMPARE(placed[facts.pid].group == Group::System, Grouping::isProtected(facts, Me));
        }
    }

    // Every program made with Chromium's code names its unit the same: they must never become one app, or closing one
    // closes the others too.
    void chromium_data()
    {
        QTest::addColumn<bool>("installed");
        QTest::newRow("without Chromium") << false;
        QTest::newRow("with Chromium") << true;
    }
    void chromium()
    {
        QFETCH(bool, installed);
        const auto files = [installed](const QString &id) {
            return installed && (id == "org.chromium.Chromium"_L1 || id == "chromium"_L1) ? u"org.chromium.Chromium"_s : desktopId(id);
        };
        const auto scope = [](int pid) {
            return manager + u"app.slice/app-org.chromium.Chromium-%1.scope"_s.arg(pid);
        };
        const QList<ProcessFacts> processes{
            process(100, 10, u"slack"_s, scope(100)),
            process(101, 100, u"slack"_s, scope(100)),
            process(200, 10, u"brave"_s, scope(200)),
            process(201, 200, u"brave"_s, scope(200)),
            process(300, 10, u"electron"_s, scope(300)),
            process(400, 10, u"electron"_s, scope(400)),
            process(500, 10, u"chromium"_s, scope(500)),
        };
        const auto placed = Grouping::place(processes, Me, {}, true, files);
        QCOMPARE(placed[100].key, u"program:/usr/bin/slack"_s);
        QCOMPARE(placed[101].key, placed[100].key);
        QCOMPARE(placed[200].key, u"app:brave-browser"_s);
        QCOMPARE(placed[201].key, placed[200].key);
        // (what only runs others says nothing either)
        QVERIFY(placed[300].key != placed[400].key);
        QCOMPARE(placed[500].key, installed ? u"app:org.chromium.Chromium"_s : u"program:/usr/bin/chromium"_s);
        // a real one out of a sandbox, whose unit is not made by the program
        const QString flatpak = manager + u"app.slice/app-flatpak-org.chromium.Chromium-7.scope"_s;
        QCOMPARE(Grouping::place({process(600, 10, u"bwrap"_s, flatpak)}, Me, {}, true, files)[600].key, installed ? u"app:org.chromium.Chromium"_s : u"scope:app-flatpak-org.chromium.Chromium-7.scope"_s);
    }

    void scopesOfTheSameName()
    {
        const auto scope = [](int pid) {
            return manager + u"app.slice/app-example.Engine-%1.scope"_s.arg(pid);
        };
        const auto placed = Grouping::place({process(1000, 10, u"aaa"_s, scope(1)), process(1001, 10, u"bbb"_s, scope(2)), process(1002, 10, u"aaa"_s, scope(3))}, Me, {}, true, desktopId);
        QVERIFY(placed[1000].key != placed[1001].key);
        QCOMPARE(placed[1000].key, placed[1002].key);
    }

    void withoutWindows()
    {
        // nobody tells which windows there are: what was started as an app is open, what started with the session is not
        const QList<ProcessFacts> processes{
            process(100, 10, u"konsole"_s, manager + u"app.slice/app-org.kde.konsole-100.scope"_s),
            process(101, 10, u"telegram"_s, manager + u"app.slice/app-org.telegram.desktop@autostart.service"_s),
        };
        const auto placed = Grouping::place(processes, Me, {}, false, desktopId);
        QCOMPARE(placed[100].group, Group::App);
        QCOMPARE(placed[101].group, Group::Background);
        QCOMPARE(placed[101].key, u"app:org.telegram.desktop"_s);
        // told, and there is none
        QCOMPARE(Grouping::place(processes, Me, {}, true, desktopId)[100].group, Group::Background);
    }

    void loop()
    {
        // (a PID reused while /proc was being read can make two processes each other's parent)
        const QString unit = manager + u"app.slice/x.service"_s;
        const auto placed = Grouping::place({process(20, 21, u"a"_s, unit), process(21, 20, u"b"_s, unit)}, Me, {}, true, desktopId);
        QCOMPARE(placed[20].key, u"unit:x"_s);
    }

    void namesWithArguments()
    {
        QCOMPARE(Names::withoutArguments(u"teams-for-linux --gpu-preferences=YAAA --x"_s), u"teams-for-linux"_s);
        QCOMPARE(Names::withoutArguments(u"thing -x"_s), u"thing"_s);
        QCOMPARE(Names::withoutArguments(u"Isolated Web Co"_s), u"Isolated Web Co"_s);
        QCOMPARE(Names::withoutArguments(u"a - b"_s), u"a - b"_s);
        QCOMPARE(Names::withoutArguments(u"cc1plus"_s), u"cc1plus"_s);
    }

    void graphics()
    {
        const auto client = GpuUse::parse("pos:\t0\ndrm-driver:\tamdgpu\ndrm-client-id:\t29\ndrm-pdev:\t0000:06:00.0\ndrm-engine-gfx:\t1000 ns\ndrm-engine-video:\t400 ns\ndrm-engine-capacity-video:\t2\n");
        QVERIFY(client);
        QCOMPARE(client->id, "0000:06:00.0/29");
        QCOMPARE(client->engines["gfx"].busy, 1000.0);
        QCOMPARE(client->engines["video"].busy, 200.0);
        // no driver, or one that does not tell
        QVERIFY(!GpuUse::parse("pos:\t0\nflags:\t02\n"));
        QVERIFY(!GpuUse::parse("drm-driver:\tnouveau\ndrm-client-id:\t3\n"));

        const auto most = [](const QHash<QByteArray, double> &shares) {
            return shares.isEmpty() ? 0 : *std::max_element(shares.cbegin(), shares.cend());
        };
        const auto map = [](const GpuClient &one) {
            return QHash<QByteArray, GpuClient>{{one.id, one}};
        };
        GpuClient later = *client;
        later.engines["gfx"].busy = 1300;
        QCOMPARE(most(GpuUse::shares(map(*client), map(later), 1000)), 30.0);
        QCOMPARE(most(GpuUse::shares({}, map(later), 1000)), 0.0); // (new: since when is not known)
        // Intel's newer driver counts cycles, with the ones gone by
        const auto cycles = GpuUse::parse("drm-client-id:\t1\ndrm-pdev:\tx\ndrm-cycles-rcs:\t100\ndrm-total-cycles-rcs:\t1000\n");
        const auto after = GpuUse::parse("drm-client-id:\t1\ndrm-pdev:\tx\ndrm-cycles-rcs:\t600\ndrm-total-cycles-rcs:\t2000\n");
        QVERIFY(cycles && after);
        QCOMPARE(most(GpuUse::shares(map(*cycles), map(*after), 5)), 50.0);
        // two cards with an engine of the same name
        auto other = *cycles;
        other.id = "y/1";
        auto otherAfter = *after;
        otherAfter.id = "y/1";
        QCOMPARE(most(GpuUse::shares({{cycles->id, *cycles}, {other.id, other}}, {{after->id, *after}, {otherAfter.id, otherAfter}}, 5)), 50.0);
    }

    void mountPoints()
    {
        const QByteArray info =
            "22 1 0:21 / /proc rw - proc proc rw\n"
            "30 1 0:33 /root / rw shared:1 - btrfs /dev/mapper/luks-1 rw,subvol=/root\n"
            "31 30 0:33 /home /home rw shared:2 - btrfs /dev/mapper/luks-1 rw,subvol=/home\n"
            "32 30 8:1 / /mnt/My\\040disk rw - ext4 /dev/sda1 rw\n"
            "33 30 7:0 / /snap/core/1 ro - squashfs /dev/loop0 ro\n"
            "34 30 0:50 / /net rw - nfs4 server:/share rw\n"
            "35 30 0:51 / /tank/a rw - zfs tank/a rw\n"
            "36 30 0:52 / /tank/b rw - zfs tank/b rw\n";
        QCOMPARE(Proc::mountPoints(info), QStringList({u"/"_s, u"/mnt/My disk"_s, u"/tank/a"_s}));
        QVERIFY(Proc::mountPoints({}).isEmpty());
    }

    void compilers()
    {
        QVERIFY(Names::isCompiler(u"cc1plus"_s));
        QVERIFY(Names::isCompiler(u"clang-21"_s));
        QVERIFY(!Names::isCompiler(u"clang-format"_s));
        QVERIFY(!Names::isCompiler(u"clangd"_s));
        QVERIFY(!Names::isCompiler(u"make"_s));
        QVERIFY(!Names::isCompiler(u"stress"_s));
    }
};

QTEST_GUILESS_MAIN(GroupingTest)
#include "groupingtest.moc"
