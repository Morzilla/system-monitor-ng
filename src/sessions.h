/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// Who is connected to this computer, and from where: asked of logind, that tells by itself when somebody comes or
// goes. The names and the pictures are the account service's. Nothing here waits for an answer.
#pragma once

#include <QDBusConnection>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariant>

#include <unistd.h>

class QDBusMessage;

struct Session {
    qint64 uid = -1;
    QString login{};
    QString type{}; // "wayland", "x11", "tty"…
    QString kind{}; // logind's class: "user", "greeter", "manager", "background"…
    QString state{};
    QString tty{};
    bool remote = false;
    QString host{};
    qint64 since = 0; // milliseconds, 0 if it is not known

    /** from the properties logind gives */
    static Session read(const QVariantMap &properties);
    /** somebody is there: not the login screen, a service of theirs, or one who is leaving */
    bool counts() const;
    /** "At this computer", "Remote: HOST", "Text console (tty3)" */
    QString where() const;
};

struct Person {
    qint64 uid = -1;
    QString login{};
    QString name{}; // the login's, where there is no other one
    QString picture{}; // a file, or empty
    bool me = false;
    QStringList places{};
    qint64 since = 0; // the first of the sessions
};

class Sessions : public QObject
{
    Q_OBJECT
public:
    explicit Sessions(const QDBusConnection &bus = QDBusConnection::systemBus(), qint64 me = getuid(), QObject *parent = nullptr);

    /** logind has answered */
    bool known() const;
    /** one for each user, this one first */
    QList<Person> people() const;
    /** nobody is looking: what changes meanwhile is asked for after */
    void setResting(bool resting);

    static QList<Person> together(const QList<Session> &sessions, qint64 me);
    /** "since 14:02", "since yesterday, 14:02", "since 3 Dec"; empty for a time that cannot be */
    static QString since(qint64 time, const QDateTime &now);

Q_SIGNALS:
    void changed();

private Q_SLOTS:
    void later();
    void sessionChanged(const QString &interface, const QVariantMap &changed, const QStringList &gone);

private:
    struct Account {
        QString name{};
        QString picture{};
    };
    template<typename Done>
    void call(const QDBusMessage &message, Done done);
    template<typename Done>
    void properties(const QString &service, const QString &path, const QString &interface, Done done);
    void ask();
    void finish();
    void askAccount(qint64 uid);

    QDBusConnection m_bus;
    const qint64 m_me;
    QTimer m_later;
    int m_round = 0; // an answer to an earlier one is not of now
    bool m_asking = false;
    bool m_again = false; // something changed while it was asking
    bool m_resting = false;
    bool m_known = false;
    qsizetype m_left = 0;
    bool m_partial = false; // of some session it did not say
    QList<Session> m_answers;
    QList<Session> m_sessions;
    QHash<qint64, Account> m_accounts;
    QSet<qint64> m_askedAccounts;
};
