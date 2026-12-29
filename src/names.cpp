/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "names.h"

#include "grouping.h"

#include <KService>
#include <KShell>
#include <KSycoca>

#include <QFileInfo>
#include <QLocale>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>

#include <algorithm>
#include <iterator>

using namespace Qt::StringLiterals;

namespace
{
struct Known {
    QLatin1StringView id; // a whole key for the system's pieces, otherwise the app's or the unit's id
    const char *name;
    const char *nameIt;
    const char *what;
    const char *whatIt;
    QLatin1StringView icon;
};

// what has no desktop file, or one whose name says little
constexpr Known known[] = {
    {"sys:kernel"_L1, "Linux", "Linux", "the kernel's own work", "il lavoro del kernel", "preferences-system-linux"_L1},
    {"sys:services"_L1, "System services", "Servizi di sistema", "network, printing, updates…", "rete, stampa, aggiornamenti…", "preferences-system-services"_L1},
    {"sys:users"_L1, "Other people", "Altre persone", "programs of the other accounts", "programmi degli altri account", "system-users"_L1},
    {"sys:session"_L1, "Desktop session", "Sessione del desktop", "what holds the desktop together", "quello che tiene insieme il desktop", "preferences-desktop"_L1},
    {"sys:audio"_L1, "Sound", "Audio", "PipeWire", "PipeWire", "audio-card"_L1},
    {"sys:plasmashell"_L1, "Panel and desktop", "Pannello e desktop", "plasmashell", "plasmashell", "plasmashell"_L1},
    {"sys:kwin"_L1, "Window manager", "Gestione delle finestre", "KWin", "KWin", "kwin"_L1},
    {"terminal"_L1, "Commands in a session", "Comandi in una sessione", "console or remote", "da console o da remoto", "utilities-terminal"_L1},
    {"akonadi_control"_L1, "Mail and calendar", "Posta e calendario", "Akonadi", "Akonadi", "internet-mail"_L1},
    {"kde-baloo"_L1, "File search", "Ricerca dei file", "indexes the documents", "indicizza i documenti", "system-search"_L1},
    {"onedrive"_L1, "OneDrive", "OneDrive", "synchronises the files", "sincronizza i file", "folder-cloud"_L1},
    {"kunifiedpush-distributor"_L1, "Push messages", "Messaggi push", "delivers notifications to the apps", "consegna le notifiche alle app", "preferences-desktop-notification"_L1},
    {"org.kde.kdeconnect.daemon"_L1, "KDE Connect", "KDE Connect", "links the phone", "collega il telefono", "kdeconnect"_L1},
    {"org.kde.discover.notifier"_L1, "Update notices", "Avvisi degli aggiornamenti", "Discover", "Discover", "system-software-update"_L1},
    {"org.kde.kalendarac"_L1, "Calendar reminders", "Promemoria del calendario", "", "", "appointment-reminder"_L1},
    {"org.kde.xwaylandvideobridge"_L1, "Screen sharing bridge", "Ponte per condividere lo schermo", "for older apps", "per vecchie app", "video-display"_L1},
    {"org.freedesktop.problems.applet"_L1, "Problem reports", "Segnalazione dei problemi", "ABRT", "ABRT", "tools-report-bug"_L1},
    {"drkonqi-coredump-launcher"_L1, "Crash reports", "Rapporti sui blocchi", "DrKonqi", "DrKonqi", "tools-report-bug"_L1},
    {"geoclue-demo-agent"_L1, "Location", "Posizione", "tells the apps where you are, if allowed", "dice alle app dove sei, se permesso", "mark-location"_L1},
    {"ng-settings-history"_L1, "Settings history", "Cronologia delle impostazioni", "Settings NG", "Settings NG", "view-history"_L1},
    {"ng-recent-status"_L1, "Recent files", "File recenti", "", "", "document-open-recent"_L1},
};

struct KnownProcess {
    QLatin1StringView id;
    const char *name;
    const char *nameIt;
};
constexpr KnownProcess knownProcesses[] = {
    {"cc1plus"_L1, "C++ compiler", "Compilatore C++"},
    {"cc1"_L1, "C compiler", "Compilatore C"},
    {"clang"_L1, "C and C++ compiler", "Compilatore C e C++"},
    {"clang++"_L1, "C++ compiler", "Compilatore C++"},
    {"rustc"_L1, "Rust compiler", "Compilatore Rust"},
    {"mysqld"_L1, "Archive (MySQL)", "Archivio (MySQL)"},
    {"mariadbd"_L1, "Archive (MariaDB)", "Archivio (MariaDB)"},
    {"ksgrd_network_helper"_L1, "Network figures", "Misura della rete"},
    // Firefox's
    {"Isolated Web Co"_L1, "Tabs", "Schede"},
    {"Web Content"_L1, "Tabs", "Schede"},
    {"WebExtensions"_L1, "Extensions", "Estensioni"},
    {"Privileged Cont"_L1, "Browser's own pages", "Pagine del browser"},
    {"RDD Process"_L1, "Video", "Video"},
    {"Utility Process"_L1, "Internal service", "Servizio interno"},
    {"Socket Process"_L1, "Network", "Rete"},
};

// "%U", "--flag", "VAR=value" and the wrappers in front of a program say nothing about which one it is
QString programOf(const QString &exec)
{
    static const QSet<QString> wrappers{u"env"_s, u"sh"_s, u"bash"_s, u"flatpak"_s, u"snap"_s, u"python"_s, u"python3"_s, u"perl"_s, u"gjs"_s, u"java"_s, u"pkexec"_s, u"kioclient"_s, u"xdg-open"_s, u"systemctl"_s};
    const QStringList words = KShell::splitArgs(exec);
    if (words.isEmpty()) {
        return {};
    }
    const QString file = words.constFirst().section(u'/', -1);
    return wrappers.contains(file) ? QString() : file;
}
}

QString t(const char *en, const char *it)
{
    static const bool italian = QLocale().language() == QLocale::Italian;
    return QString::fromUtf8(italian ? it : en);
}

Names::Names(QObject *parent)
    : QObject(parent)
{
    readFiles();
    connect(KSycoca::self(), &KSycoca::databaseChanged, this, &Names::readFiles);
}

void Names::readFiles()
{
    m_known.clear();
    m_byFile.clear();
    m_byFolder.clear();
    QSet<QString> shown;
    QHash<QString, QString> programs; // file name -> as the desktop file has it
    const auto services = KService::allServices();
    for (const KService::Ptr &service : services) {
        if (!service->isApplication()) {
            continue;
        }
        const QString file = programOf(service->exec());
        if (file.isEmpty()) {
            continue;
        }
        const QStringList words = KShell::splitArgs(service->exec());
        // Many files may start one program (each page of the settings has one): the one named like it wins, then
        // the ones the menu shows.
        const QString name = service->desktopEntryName();
        const bool same = name.section(u'.', -1).compare(file, Qt::CaseInsensitive) == 0;
        // ("git gui": not every git is that app, and closing the app is not to end them)
        const QString first = words.value(1);
        if (!same && !first.isEmpty() && !first.startsWith(u'-') && !first.startsWith(u'%') && !first.startsWith(u'@')) {
            continue;
        }
        programs.insert(file, words.constFirst());
        const bool better = !m_byFile.contains(file) || (!service->noDisplay() && !shown.contains(file));
        if (same || better) {
            m_byFile.insert(file, name);
            if (same || !service->noDisplay()) {
                shown.insert(file);
            }
        }
    }
    // The command is often a script beside the real program, in a folder of the app's own: "brave-browser-stable"
    // leads to /opt/brave.com/brave, where "brave" is.
    for (auto it = programs.cbegin(); it != programs.cend(); ++it) {
        const QString path = it->startsWith(u'/') ? *it : QStandardPaths::findExecutable(*it);
        const QString target = QFileInfo(path).canonicalFilePath();
        const QString folder = target.section(u'/', 0, -2);
        static const QRegularExpression shared(u"^(/usr(/local)?)?/(s?bin|lib|lib64|libexec)$|/\\.local/bin$|/bin$"_s);
        if (target.isEmpty() || shared.match(folder).hasMatch()) {
            continue;
        }
        const auto known = m_byFolder.constFind(folder);
        if (known == m_byFolder.constEnd()) {
            m_byFolder.insert(folder, {target, m_byFile.value(it.key())});
        } else if (known->program != target) {
            m_byFolder.insert(folder, {target, QString()});
        }
    }
}

QString Names::desktopId(const QString &idOrFile) const
{
    if (idOrFile.isEmpty()) {
        return {};
    }
    if (const auto it = m_known.constFind(idOrFile); it != m_known.constEnd()) {
        return *it;
    }
    if (idOrFile.startsWith(u'/')) {
        return m_byFolder.value(idOrFile.section(u'/', 0, -2)).name;
    }
    QString found;
    if (const auto service = KService::serviceByDesktopName(idOrFile); service && service->isApplication()) {
        found = service->desktopEntryName();
    } else if (const auto lower = KService::serviceByDesktopName(idOrFile.toLower()); lower && lower->isApplication()) {
        found = lower->desktopEntryName();
    } else {
        found = m_byFile.value(idOrFile);
    }
    if (m_known.size() > 5000) {
        // (the units of single commands have a new name each time)
        m_known.clear();
    }
    m_known.insert(idOrFile, found);
    return found;
}

AppInfo Names::describe(const QString &key, const QString &program) const
{
    const auto listed = std::find_if(std::begin(known), std::end(known), [&key](const Known &item) {
        return key == item.id || (!key.startsWith("sys:"_L1) && key.section(u':', 1) == item.id);
    });
    if (listed != std::end(known)) {
        return {t(listed->name, listed->nameIt), t(listed->what, listed->whatIt), QString(listed->icon)};
    }
    if (key.startsWith("app:"_L1)) {
        if (const auto service = KService::serviceByDesktopName(key.mid(4))) {
            QString what = service->genericName();
            if (what.isEmpty() || what == service->name()) {
                what = service->comment();
            }
            return {service->name(), what, service->icon()};
        }
    }
    const QString id = key.section(u':', 1);
    // (a service of a program that also has a desktop file)
    if (const QString file = desktopId(program); !file.isEmpty()) {
        const auto service = KService::serviceByDesktopName(file);
        return {service->name(), service->genericName(), service->icon()};
    }
    if (key.startsWith("program:"_L1)) {
        return {program.isEmpty() ? id.section(u'/', -1) : program, QString(), u"application-x-executable"_s};
    }
    if (key.startsWith("scope:"_L1)) {
        const QString made = Grouping::parseUnit(u"/user@/"_s + id).id;
        return {program.isEmpty() ? made : program, program == made ? QString() : made, u"application-x-executable"_s};
    }
    return {program.isEmpty() ? id : program, program == id || program.isEmpty() ? QString() : id, u"application-x-executable"_s};
}

QString Names::withoutArguments(const QString &name)
{
    for (qsizetype at = name.indexOf(" -"_L1); at > 0; at = name.indexOf(" -"_L1, at + 2)) {
        // (" - " is part of a name)
        if (at + 2 < name.size() && !name[at + 2].isSpace()) {
            return name.left(at);
        }
    }
    return name;
}

QString Names::process(const QString &name, const QString &command)
{
    const auto listed = std::find_if(std::begin(knownProcesses), std::end(knownProcesses), [&name](const KnownProcess &item) {
        return name == item.id;
    });
    if (listed != std::end(knownProcesses)) {
        return t(listed->name, listed->nameIt);
    }
    // the browsers and the apps made like one (Chromium, Electron): what each process is for
    const qsizetype at = command.indexOf(" --type="_L1);
    if (at >= 0) {
        const QString type = command.mid(at + 8).section(u' ', 0, 0);
        if (type == "renderer"_L1) {
            return command.contains("--extension-process"_L1) ? t("Extensions", "Estensioni") : t("Pages and tabs", "Pagine e schede");
        }
        if (type == "gpu-process"_L1) {
            return t("Graphics", "Grafica");
        }
        if (type == "utility"_L1) {
            return t("Internal service", "Servizio interno");
        }
        if (type == "zygote"_L1) {
            return t("Preparing new tabs", "Preparazione delle schede");
        }
    }
    return name;
}

bool Names::isCompiler(const QString &name)
{
    static const QSet<QString> names{u"cc1"_s, u"cc1plus"_s, u"cc1obj"_s, u"lto1"_s, u"lto1-wpa"_s, u"lto1-ltrans"_s, u"clang"_s, u"clang++"_s, u"rustc"_s, u"ghc"_s, u"swift-frontend"_s, u"ld"_s, u"ld.bfd"_s, u"ld.gold"_s, u"ld.lld"_s, u"mold"_s};
    return names.contains(name) || (name.startsWith("clang-"_L1) && name.mid(6).toInt() > 0);
}
