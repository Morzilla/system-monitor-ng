/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "sessions.h"

#include "names.h"

#include <QDBusArgument>
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusServiceWatcher>
#include <QFileInfo>
#include <QLocale>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace
{
const QString Logind = u"org.freedesktop.login1"_s;
const QString LogindPath = u"/org/freedesktop/login1"_s;
const QString Manager = u"org.freedesktop.login1.Manager"_s;
const QString SessionInterface = u"org.freedesktop.login1.Session"_s;
const QString Accounts = u"org.freedesktop.Accounts"_s;
const QString Properties = u"org.freedesktop.DBus.Properties"_s;
constexpr int PatienceMs = 5000;
constexpr int SoonMs = 250; // (one who comes is told in several ways, one right after the other)

// Others write these: the name of an account is its owner's to choose, a host's name comes from the network. On one
// line, not endless, and with nothing that a tooltip would take for formatting.
QString plain(const QString &text)
{
    QString clean = text.left(200).simplified();
    clean.removeIf([](QChar c) {
        return c == u'<' || c.category() == QChar::Other_Control || c.category() == QChar::Other_Format;
    });
    return clean.trimmed();
}
}

Session Session::read(const QVariantMap &properties)
{
    Session session;
    // (the user is a pair: the number and the object's path)
    if (const auto user = properties.value(u"User"_s); user.canConvert<QDBusArgument>()) {
        const auto argument = user.value<QDBusArgument>();
        if (argument.currentSignature() == "(uo)"_L1) {
            uint uid = 0;
            QDBusObjectPath path;
            argument.beginStructure();
            argument >> uid >> path;
            argument.endStructure();
            session.uid = uid;
        }
    }
    session.login = plain(properties.value(u"Name"_s).toString());
    session.type = properties.value(u"Type"_s).toString();
    session.kind = properties.value(u"Class"_s).toString();
    session.state = properties.value(u"State"_s).toString();
    session.tty = plain(properties.value(u"TTY"_s).toString());
    session.remote = properties.value(u"Remote"_s).toBool();
    session.host = plain(properties.value(u"RemoteHost"_s).toString());
    session.since = qint64(properties.value(u"Timestamp"_s).toULongLong() / 1000);
    return session;
}

bool Session::counts() const
{
    // ("user", and its kinds "user-early", "user-light"…)
    return uid >= 0 && (kind == "user"_L1 || kind.startsWith("user-"_L1)) && state != "closing"_L1;
}

QString Session::where() const
{
    if (remote) {
        return host.isEmpty() ? t("Remote", "Da remoto") : t("Remote: %1", "Da remoto: %1").arg(host);
    }
    if (type == "wayland"_L1 || type == "x11"_L1 || type == "mir"_L1) {
        return t("At this computer", "A questo computer");
    }
    return tty.startsWith("tty"_L1) ? t("Text console (%1)", "Console di testo (%1)").arg(tty) : t("In a terminal", "In un terminale");
}

QList<Person> Sessions::together(const QList<Session> &sessions, qint64 me)
{
    QList<Session> sorted = sessions;
    std::stable_sort(sorted.begin(), sorted.end(), [](const Session &a, const Session &b) {
        return a.since < b.since;
    });
    QList<Person> people;
    for (const Session &session : std::as_const(sorted)) {
        if (!session.counts()) {
            continue;
        }
        auto person = std::find_if(people.begin(), people.end(), [&session](const Person &one) {
            return one.uid == session.uid;
        });
        if (person == people.end()) {
            person = people.insert(people.end(), {.uid = session.uid, .login = session.login, .name = session.login, .me = session.uid == me});
        }
        if (person->since <= 0) {
            person->since = session.since;
        }
        if (const QString where = session.where(); !person->places.contains(where)) {
            person->places.append(where);
        }
    }
    return people;
}

QString Sessions::since(qint64 time, const QDateTime &now)
{
    const QDateTime then = QDateTime::fromMSecsSinceEpoch(time);
    // (a computer without a clock of its own starts in 1970, until the network tells it the time)
    if (then.date().year() < 2000 || then > now) {
        return {};
    }
    // (in the language of the texts, which is one of two)
    static const QLocale locale = QLocale().language() == QLocale::Italian || QLocale().language() == QLocale::English ? QLocale() : QLocale(QLocale::English, QLocale::UnitedKingdom);
    const QString hour = locale.toString(then.time(), QLocale::ShortFormat);
    const qint64 days = then.date().daysTo(now.date());
    if (days == 0) {
        return t("since %1", "dalle %1").arg(hour);
    }
    if (days == 1) {
        return t("since yesterday, %1", "da ieri, %1").arg(hour);
    }
    const QString date = locale.toString(then.date(), then.date().year() == now.date().year() ? u"d MMM"_s : u"d MMM yyyy"_s);
    const int day = then.date().day();
    return (day == 8 || day == 11 ? t("since %1", "dall'%1") : t("since %1", "dal %1")).arg(date);
}

Sessions::Sessions(const QDBusConnection &bus, qint64 me, QObject *parent)
    : QObject(parent)
    , m_bus(bus)
    , m_me(me)
{
    m_later.setSingleShot(true);
    m_later.setInterval(SoonMs);
    connect(&m_later, &QTimer::timeout, this, &Sessions::ask);
    for (const QString &signal : {u"SessionNew"_s, u"SessionRemoved"_s, u"UserNew"_s, u"UserRemoved"_s}) {
        m_bus.connect(Logind, LogindPath, Manager, signal, this, SLOT(later()));
    }
    m_bus.connect(Logind, QString(), Properties, u"PropertiesChanged"_s, {SessionInterface}, QString(), this, SLOT(sessionChanged(QString, QVariantMap, QStringList)));
    // (logind started again, or gone: what it was asked has no answer any more)
    auto *watcher = new QDBusServiceWatcher(Logind, m_bus, QDBusServiceWatcher::WatchForOwnerChange, this);
    connect(watcher, &QDBusServiceWatcher::serviceOwnerChanged, this, [this] {
        ++m_round;
        m_asking = m_again = false;
        later();
    });
    ask();
}

bool Sessions::known() const
{
    return m_known;
}

QList<Person> Sessions::people() const
{
    QList<Person> people = together(m_sessions, m_me);
    for (Person &person : people) {
        const Account account = m_accounts.value(person.uid);
        if (!account.name.isEmpty()) {
            person.name = account.name;
        }
        person.picture = account.picture;
    }
    std::stable_sort(people.begin(), people.end(), [](const Person &a, const Person &b) {
        return a.me != b.me ? a.me : a.name.localeAwareCompare(b.name) < 0;
    });
    return people;
}

void Sessions::setResting(bool resting)
{
    if (m_resting == resting) {
        return;
    }
    m_resting = resting;
    if (resting) {
        m_later.stop();
    } else {
        m_askedAccounts.clear();
        ask();
    }
}

void Sessions::later()
{
    // (not started again by each one: with somebody always coming it would never be time)
    if (!m_resting && !m_later.isActive()) {
        m_later.start();
    }
}

// logind also tells of who is idle or locks the screen, which changes nothing here
void Sessions::sessionChanged(const QString &, const QVariantMap &changed, const QStringList &gone)
{
    if (changed.value(u"State"_s).toString() == "closing"_L1 || changed.contains(u"Class"_s) || changed.contains(u"Type"_s) || changed.contains(u"TTY"_s) || gone.contains("State"_L1)) {
        later();
    }
}

template<typename Done>
void Sessions::call(const QDBusMessage &message, Done done)
{
    auto *watcher = new QDBusPendingCallWatcher(m_bus.asyncCall(message, PatienceMs), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [watcher, done] {
        watcher->deleteLater();
        done(watcher->reply());
    });
}

template<typename Done>
void Sessions::properties(const QString &service, const QString &path, const QString &interface, Done done)
{
    QDBusMessage message = QDBusMessage::createMethodCall(service, path, Properties, u"GetAll"_s);
    message << interface;
    call(message, [done](const QDBusMessage &reply) {
        const bool good = reply.type() == QDBusMessage::ReplyMessage && reply.signature() == "a{sv}"_L1;
        done(good ? qdbus_cast<QVariantMap>(reply.arguments().constFirst()) : QVariantMap(), reply);
    });
}

void Sessions::ask()
{
    if (m_asking) {
        m_again = true;
        return;
    }
    m_asking = true;
    m_again = false;
    m_partial = false;
    m_answers.clear();
    const int round = ++m_round;
    QDBusMessage list = QDBusMessage::createMethodCall(Logind, LogindPath, Manager, u"ListSessions"_s);
    list.setAutoStartService(false); // (where it is not running there are no sessions either, and one that keeps failing is not started by this)
    call(list, [this, round](const QDBusMessage &reply) {
        if (round != m_round) {
            return;
        }
        if (reply.type() != QDBusMessage::ReplyMessage || reply.signature() != "a(susso)"_L1) {
            m_asking = false;
            if (m_known) {
                m_known = false;
                m_sessions.clear();
                Q_EMIT changed();
            }
            return;
        }
        QStringList paths;
        const auto list = reply.arguments().constFirst().value<QDBusArgument>();
        list.beginArray();
        while (!list.atEnd()) {
            QString id;
            uint uid = 0;
            QString login;
            QString seat;
            QDBusObjectPath path;
            list.beginStructure();
            list >> id >> uid >> login >> seat >> path;
            list.endStructure();
            paths.append(path.path());
        }
        list.endArray();
        m_left = paths.size();
        if (paths.isEmpty()) {
            finish();
        }
        for (const QString &path : std::as_const(paths)) {
            properties(Logind, path, SessionInterface, [this, round](const QVariantMap &found, const QDBusMessage &reply) {
                if (round != m_round) {
                    return;
                }
                if (!found.isEmpty()) {
                    m_answers.append(Session::read(found));
                } else if (reply.errorName() != "org.freedesktop.DBus.Error.UnknownObject"_L1 && reply.errorName() != "org.freedesktop.login1.NoSuchSession"_L1) {
                    m_partial = true; // (and not just over since the list was made)
                }
                if (--m_left == 0) {
                    finish();
                }
            });
        }
    });
}

void Sessions::finish()
{
    m_asking = false;
    m_sessions = m_answers;
    m_answers.clear();
    const auto found = together(m_sessions, m_me);
    // (that there is nobody else can only be said if all of them are known)
    m_known = !m_partial || std::any_of(found.cbegin(), found.cend(), [](const Person &person) {
        return !person.me;
    });
    for (const Person &person : found) {
        askAccount(person.uid);
    }
    Q_EMIT changed();
    if (m_again) {
        later();
    }
}

void Sessions::askAccount(qint64 uid)
{
    if (m_askedAccounts.contains(uid)) {
        return;
    }
    m_askedAccounts.insert(uid);
    QDBusMessage message = QDBusMessage::createMethodCall(Accounts, u"/org/freedesktop/Accounts"_s, Accounts, u"FindUserById"_s);
    message << uid;
    call(message, [this, uid](const QDBusMessage &reply) {
        if (reply.type() != QDBusMessage::ReplyMessage || reply.signature() != "o"_L1) {
            return;
        }
        properties(Accounts, reply.arguments().constFirst().value<QDBusObjectPath>().path(), u"org.freedesktop.Accounts.User"_s, [this, uid](const QVariantMap &found, const QDBusMessage &) {
            if (found.isEmpty()) {
                return;
            }
            Account account{.name = plain(found.value(u"RealName"_s).toString())};
            // (another one's home is not looked into: it cannot be read, or may be on a disk that is asleep)
            const QString file = found.value(u"IconFile"_s).toString();
            const QString home = found.value(u"HomeDirectory"_s).toString();
            const bool theirs = uid != m_me && (home.isEmpty() || file.startsWith(home));
            if (const QFileInfo info(file); file.startsWith(u'/') && !theirs && info.isFile() && info.isReadable()) {
                account.picture = file;
            }
            const Account before = m_accounts.value(uid);
            if (before.name != account.name || before.picture != account.picture) {
                m_accounts.insert(uid, account);
                Q_EMIT changed();
            }
        });
    });
}
