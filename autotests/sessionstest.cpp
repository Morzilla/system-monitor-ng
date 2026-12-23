/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// Who is connected: with a pretend logind and a pretend account service on a bus of the test's own.
#include "sessions.h"
#include "software.h"

#include <QDBusArgument>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusVirtualObject>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <map>

using namespace Qt::StringLiterals;

struct Listed {
    QString id;
    uint uid;
    QString user;
    QString seat;
    QDBusObjectPath path;
};
Q_DECLARE_METATYPE(Listed)
struct UserPath {
    uint uid;
    QDBusObjectPath path;
};
Q_DECLARE_METATYPE(UserPath)

QDBusArgument &operator<<(QDBusArgument &argument, const Listed &one)
{
    argument.beginStructure();
    argument << one.id << one.uid << one.user << one.seat << one.path;
    argument.endStructure();
    return argument;
}
const QDBusArgument &operator>>(const QDBusArgument &argument, Listed &one)
{
    argument.beginStructure();
    argument >> one.id >> one.uid >> one.user >> one.seat >> one.path;
    argument.endStructure();
    return argument;
}
QDBusArgument &operator<<(QDBusArgument &argument, const UserPath &one)
{
    argument.beginStructure();
    argument << one.uid << one.path;
    argument.endStructure();
    return argument;
}
const QDBusArgument &operator>>(const QDBusArgument &argument, UserPath &one)
{
    argument.beginStructure();
    argument >> one.uid >> one.path;
    argument.endStructure();
    return argument;
}

namespace
{
constexpr uint Me = 5001;
constexpr uint Anna = 5002;
constexpr uint Bruno = 5003;
// 2026-03-10 12:00 UTC
constexpr qint64 Noon = 1773144000000;

const QString Manager = u"org.freedesktop.login1.Manager"_s;

QVariantMap session(uint uid, const QString &user, const QVariantMap &more = {})
{
    QVariantMap map{{u"User"_s, QVariant::fromValue(UserPath{uid, QDBusObjectPath(u"/org/freedesktop/login1/user/_%1"_s.arg(uid))})},
                    {u"Name"_s, user},
                    {u"Type"_s, u"wayland"_s},
                    {u"Class"_s, u"user"_s},
                    {u"State"_s, u"active"_s},
                    {u"TTY"_s, u"tty1"_s},
                    {u"Remote"_s, false},
                    {u"RemoteHost"_s, QString()},
                    {u"Timestamp"_s, quint64(Noon) * 1000}};
    map.insert(more);
    return map;
}

class PretendLogind : public QDBusVirtualObject
{
public:
    std::map<QString, QVariantMap> sessions;
    QSet<QString> goneSince; // still in the list, and over when they are asked about
    QSet<QString> refused;
    int lists = 0;
    bool silent = false;
    QList<std::pair<QDBusMessage, QDBusConnection>> kept;

    QString introspect(const QString &) const override
    {
        return {};
    }
    static QString pathOf(const QString &id)
    {
        return u"/org/freedesktop/login1/session/"_s + id;
    }
    QDBusMessage answer(const QDBusMessage &message)
    {
        if (message.member() == "ListSessions"_L1) {
            ++lists;
            QList<Listed> list;
            for (const auto &[id, properties] : sessions) {
                list.append({id, properties.value(u"User"_s).value<UserPath>().uid, properties.value(u"Name"_s).toString(), QString(), QDBusObjectPath(pathOf(id))});
            }
            return message.createReply(QVariant::fromValue(list));
        }
        const QString id = message.path().section(u'/', -1);
        if (refused.contains(id)) {
            return message.createErrorReply(u"org.freedesktop.DBus.Error.AccessDenied"_s, u"no"_s);
        }
        if (goneSince.contains(id) || !sessions.contains(id)) {
            return message.createErrorReply(u"org.freedesktop.DBus.Error.UnknownObject"_s, u"gone"_s);
        }
        return message.createReply(QVariant(sessions.at(id)));
    }
    bool handleMessage(const QDBusMessage &message, const QDBusConnection &connection) override
    {
        if (silent) {
            kept.append({message, connection});
            return true;
        }
        return connection.send(answer(message));
    }
};

class PretendAccounts : public QDBusVirtualObject
{
public:
    QHash<QString, QVariantMap> users;
    QString introspect(const QString &) const override
    {
        return {};
    }
    bool handleMessage(const QDBusMessage &message, const QDBusConnection &connection) override
    {
        if (message.member() == "FindUserById"_L1) {
            const QString uid = QString::number(message.arguments().constFirst().toLongLong());
            return connection.send(users.contains(uid) ? message.createReply(QVariant::fromValue(QDBusObjectPath(u"/org/freedesktop/Accounts/User"_s + uid)))
                                                       : message.createErrorReply(u"org.freedesktop.Accounts.Error.Failed"_s, u"nobody"_s));
        }
        return connection.send(message.createReply(QVariant(users.value(message.path().section(u"User"_s, -1)))));
    }
};
}

class SessionsTest : public QObject
{
    Q_OBJECT

    QTemporaryDir m_folder;
    QProcess m_daemon;
    QString m_address;

    static Session made(uint uid, const QString &user, const QVariantMap &more = {})
    {
        const QVariantMap p = session(uid, user, more);
        Session one = Session::read(p);
        one.uid = uid; // (as a pair it only comes from the bus)
        return one;
    }

private Q_SLOTS:
    void initTestCase()
    {
        QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedKingdom));
        qDBusRegisterMetaType<Listed>();
        qDBusRegisterMetaType<QList<Listed>>();
        qDBusRegisterMetaType<UserPath>();
    }
    void cleanup()
    {
        for (const QString &name : {u"client"_s, u"server"_s, u"server2"_s}) {
            QDBusConnection::disconnectFromBus(name);
        }
        if (m_daemon.state() != QProcess::NotRunning) {
            m_daemon.terminate();
            m_daemon.waitForFinished();
        }
    }
    bool startBus()
    {
        QFile config(m_folder.filePath(u"bus.conf"_s));
        if (!config.open(QIODevice::WriteOnly)) {
            return false;
        }
        config.write("<!DOCTYPE busconfig PUBLIC \"-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN\" \"http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd\">"
                     "<busconfig><type>session</type><listen>unix:dir=" + m_folder.path().toUtf8() + "</listen><auth>EXTERNAL</auth>"
                     "<policy context=\"default\"><allow send_destination=\"*\" eavesdrop=\"true\"/><allow eavesdrop=\"true\"/><allow own=\"*\"/></policy></busconfig>");
        config.close();
        m_daemon.start(u"dbus-daemon"_s, {u"--config-file="_s + config.fileName(), u"--nofork"_s, u"--print-address"_s});
        if (!m_daemon.waitForStarted() || !m_daemon.waitForReadyRead()) {
            return false;
        }
        m_address = QString::fromUtf8(m_daemon.readLine().trimmed());
        return true;
    }

    void tellsWhoCounts()
    {
        const auto kind = [](const QString &name) {
            return made(Anna, u"anna"_s, {{u"Class"_s, name}}).counts();
        };
        QVERIFY(kind(u"user"_s));
        QVERIFY(kind(u"user-early"_s));
        QVERIFY(kind(u"user-light"_s));
        for (const QString &other : {u"greeter"_s, u"lock-screen"_s, u"manager"_s, u"manager-early"_s, u"background"_s, u"background-light"_s, u"none"_s, QString()}) {
            QVERIFY2(!kind(other), qPrintable(other));
        }
        QVERIFY(!made(Anna, u"anna"_s, {{u"State"_s, u"closing"_s}}).counts());
        QVERIFY(made(Anna, u"anna"_s, {{u"State"_s, u"online"_s}}).counts()); // (another one's desktop is in front)
    }

    void tellsFromWhere()
    {
        QCOMPARE(made(Me, u"me"_s).where(), u"At this computer"_s);
        QCOMPARE(made(Me, u"me"_s, {{u"Type"_s, u"tty"_s}, {u"TTY"_s, u"tty3"_s}}).where(), u"Text console (tty3)"_s);
        QCOMPARE(made(Me, u"me"_s, {{u"Type"_s, u"tty"_s}, {u"TTY"_s, u"pts/3"_s}}).where(), u"In a terminal"_s);
        QCOMPARE(made(Me, u"me"_s, {{u"Remote"_s, true}}).where(), u"Remote"_s);
        // (a host's name comes from the network)
        QCOMPARE(made(Me, u"me"_s, {{u"Remote"_s, true}, {u"RemoteHost"_s, u"<img src=x>\nhost\u202e"_s}}).where(), u"Remote: img src=x> host"_s);
    }

    void putsTogether()
    {
        const QVariantMap remote{{u"Type"_s, u"tty"_s}, {u"Remote"_s, true}, {u"RemoteHost"_s, u"192.0.2.7"_s}, {u"Timestamp"_s, quint64(Noon - 1000) * 1000}};
        const auto people = Sessions::together({made(Me, u"me"_s), made(Anna, u"anna"_s), made(Anna, u"anna"_s, remote), made(Anna, u"anna"_s, remote), made(Bruno, u"bruno"_s, {{u"Class"_s, u"manager"_s}})}, Me);
        QCOMPARE(people.size(), 2);
        QCOMPARE(people[0].login, u"anna"_s);
        QCOMPARE(people[0].places, (QStringList{u"Remote: 192.0.2.7"_s, u"At this computer"_s}));
        QCOMPARE(people[0].since, Noon - 1000);
        QVERIFY(!people[0].me);
        QVERIFY(people[1].me);
    }

    void tellsSinceWhen()
    {
        const QDateTime now(QDate(2026, 3, 10), QTime(12, 30));
        const auto at = [](const QDate &day, const QTime &time) {
            return QDateTime(day, time).toMSecsSinceEpoch();
        };
        QCOMPARE(Sessions::since(at({2026, 3, 10}, {9, 5}), now), u"since 09:05"_s);
        QCOMPARE(Sessions::since(at({2026, 3, 9}, {23, 59}), now), u"since yesterday, 23:59"_s);
        QCOMPARE(Sessions::since(at({2026, 3, 2}, {9, 5}), now), u"since 2 Mar"_s);
        QCOMPARE(Sessions::since(at({2025, 12, 31}, {9, 5}), now), u"since 31 Dec 2025"_s);
        QCOMPARE(Sessions::since(0, now), QString());
        QCOMPARE(Sessions::since(at({2026, 3, 11}, {9, 5}), now), QString());
    }

    void shortensTheKernel()
    {
        QCOMPARE(Software::briefKernel(u"7.3.8-300.fc45.x86_64"_s), u"7.3.8"_s);
        QCOMPARE(Software::briefKernel(u"7.4.0-rc2-1-mainline"_s), u"7.4.0-rc2"_s);
        QCOMPARE(Software::briefKernel(u"strange"_s), u"strange"_s);
    }

    void followsLogind()
    {
        if (!startBus()) {
            QSKIP("no dbus-daemon");
        }
        auto server = QDBusConnection::connectToBus(m_address, u"server"_s);
        PretendLogind logind;
        PretendAccounts accounts;
        logind.sessions[u"1"_s] = session(Me, u"me"_s);
        logind.sessions[u"2"_s] = session(Me, u"me"_s, {{u"Class"_s, u"manager"_s}});
        logind.sessions[u"c1"_s] = session(990, u"sddm"_s, {{u"Class"_s, u"greeter"_s}});
        QFile face(m_folder.filePath(u"face.png"_s));
        QVERIFY(face.open(QIODevice::WriteOnly));
        accounts.users[QString::number(Anna)] = {{u"RealName"_s, u"Anna Example"_s}, {u"IconFile"_s, face.fileName()}, {u"HomeDirectory"_s, u"/home/anna"_s}};
        accounts.users[QString::number(Bruno)] = {{u"RealName"_s, QString()}, {u"IconFile"_s, face.fileName()}, {u"HomeDirectory"_s, m_folder.path()}};
        QVERIFY(server.registerVirtualObject(u"/org/freedesktop/login1"_s, &logind, QDBusConnection::SubPath));
        QVERIFY(server.registerVirtualObject(u"/org/freedesktop/Accounts"_s, &accounts, QDBusConnection::SubPath));
        QVERIFY(server.registerService(u"org.freedesktop.login1"_s));
        QVERIFY(server.registerService(u"org.freedesktop.Accounts"_s));
        const auto tell = [&server](const QString &signal, const QString &id) {
            QDBusMessage message = QDBusMessage::createSignal(u"/org/freedesktop/login1"_s, Manager, signal);
            message << id << QVariant::fromValue(QDBusObjectPath(PretendLogind::pathOf(id)));
            QVERIFY(server.send(message));
        };
        const auto change = [&server](const QString &id, const QVariantMap &what) {
            QDBusMessage message = QDBusMessage::createSignal(PretendLogind::pathOf(id), u"org.freedesktop.DBus.Properties"_s, u"PropertiesChanged"_s);
            message << u"org.freedesktop.login1.Session"_s << what << QStringList();
            QVERIFY(server.send(message));
        };

        Sessions sessions(QDBusConnection::connectToBus(m_address, u"client"_s), Me);
        QVERIFY(!sessions.known());
        QTRY_VERIFY(sessions.known());
        QCOMPARE(sessions.people().size(), 1);
        QVERIFY(sessions.people().constFirst().me);

        // two come; of one of them the picture is in a home that is not ours to look into
        logind.sessions[u"5"_s] = session(Bruno, u"bruno"_s, {{u"Type"_s, u"tty"_s}, {u"Remote"_s, true}, {u"RemoteHost"_s, u"host.example"_s}});
        logind.sessions[u"6"_s] = session(Anna, u"anna"_s);
        logind.sessions[u"7"_s] = session(Anna, u"anna"_s);
        logind.goneSince.insert(u"7"_s);
        const int before = logind.lists;
        tell(u"SessionNew"_s, u"5"_s);
        tell(u"SessionNew"_s, u"6"_s);
        QTRY_COMPARE(sessions.people().size(), 3);
        QTRY_COMPARE(sessions.people().at(1).name, u"Anna Example"_s);
        QCOMPARE(logind.lists, before + 1); // (asked once for both)
        QCOMPARE(sessions.people().at(1).picture, face.fileName());
        QCOMPARE(sessions.people().at(2).name, u"bruno"_s);
        QTest::qWait(100);
        QVERIFY(sessions.people().at(2).picture.isEmpty());
        QCOMPARE(sessions.people().at(2).places, QStringList{u"Remote: host.example"_s});

        // one leaves, but something of theirs still runs
        logind.sessions[u"6"_s].insert(u"State"_s, u"closing"_s);
        change(u"6"_s, {{u"State"_s, u"closing"_s}});
        QTRY_COMPARE(sessions.people().size(), 2);
        // (idle or not is nothing to ask about)
        const int asked = logind.lists;
        change(u"1"_s, {{u"IdleHint"_s, true}});
        QTest::qWait(500);
        QCOMPARE(logind.lists, asked);

        // while nobody looks nothing is asked, and all of it after
        sessions.setResting(true);
        logind.sessions.erase(u"5"_s);
        tell(u"SessionRemoved"_s, u"5"_s);
        QTest::qWait(500);
        QCOMPARE(logind.lists, asked);
        QCOMPARE(sessions.people().size(), 2);
        sessions.setResting(false);
        QTRY_COMPARE(sessions.people().size(), 1);
        QVERIFY(sessions.known());

        // of one it does not say who it is: it cannot be said that there is nobody else
        logind.refused.insert(u"6"_s);
        tell(u"SessionNew"_s, u"6"_s);
        QTRY_VERIFY(!sessions.known());
        logind.refused.clear();
        tell(u"SessionNew"_s, u"6"_s);
        QTRY_VERIFY(sessions.known());

        // logind starts again while it is being asked: the late answer is not taken
        logind.silent = true;
        tell(u"SessionNew"_s, u"8"_s);
        QTRY_COMPARE(logind.kept.size(), 1);
        const auto late = logind.kept.takeFirst();
        logind.sessions[u"9"_s] = session(Bruno, u"bruno"_s);
        const QDBusMessage old = logind.answer(late.first);
        logind.sessions.erase(u"9"_s);
        logind.silent = false;
        QVERIFY(server.unregisterService(u"org.freedesktop.login1"_s));
        QVERIFY(server.registerService(u"org.freedesktop.login1"_s));
        const int lists = logind.lists;
        QTRY_VERIFY(logind.lists > lists);
        late.second.send(old);
        QTest::qWait(300);
        QCOMPARE(sessions.people().size(), 1);

        // and gone for good
        QSignalSpy spy(&sessions, &Sessions::changed);
        QVERIFY(server.unregisterService(u"org.freedesktop.login1"_s));
        QTRY_VERIFY(!sessions.known());
        QCOMPARE(spy.count(), 1);
        QVERIFY(sessions.people().isEmpty());
    }

    // no system bus at all
    void doesWithout()
    {
        Sessions sessions(QDBusConnection(u"none"_s), Me);
        QTest::qWait(100);
        QVERIFY(!sessions.known());
        QVERIFY(sessions.people().isEmpty());
    }
};

QTEST_GUILESS_MAIN(SessionsTest)
#include "sessionstest.moc"
