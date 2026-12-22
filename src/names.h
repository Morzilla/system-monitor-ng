/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// Plain names: for an app its desktop file's, for what has none a short list of the usual ones; and the texts of
// this program in Italian or English.
#pragma once

#include <QHash>
#include <QObject>
#include <QString>

/** the program's own texts, as t() in the pages */
QString t(const char *en, const char *it);

struct AppInfo {
    QString name;
    QString what; // two or three words on what it is
    QString icon;
};

class Names : public QObject
{
    Q_OBJECT
public:
    explicit Names(QObject *parent = nullptr);

    /** the desktop file for an app id, for a program's file name or for its whole path; empty if there is none */
    QString desktopId(const QString &idOrFile) const;
    /** @p key a Placement's; @p program the main process's name, for what has no other one */
    AppInfo describe(const QString &key, const QString &program) const;

    /** a process inside its app: "Tab or extension", "C++ compiler"; its own name if nothing plainer is known */
    static QString process(const QString &name, const QString &command);
    /** a process's name without the arguments that some programs (Chromium's, Electron's) write into it */
    static QString withoutArguments(const QString &name);
    static bool isCompiler(const QString &name);

private:
    void readFiles();

    QHash<QString, QString> m_byFile; // program's file name -> desktop file's name
    struct Folder {
        QString program;
        QString name; // empty when it holds more than one app
    };
    QHash<QString, Folder> m_byFolder; // a folder that is one app's -> its desktop file's name
    mutable QHash<QString, QString> m_known;
};
