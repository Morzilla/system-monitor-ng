/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "grouping.h"

#include <QSet>
#include <QStringList>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace
{
// accounts of people, as systemd counts them; the ones below and above are services'
constexpr qint64 FirstPerson = 1000;
constexpr qint64 LastPerson = 60000;

const QSet<QString> &windowManager()
{
    static const QSet<QString> names{u"kwin_wayland"_s, u"kwin_wayland_wrapper"_s, u"kwin_wayland_wr"_s, u"kwin_x11"_s, u"Xwayland"_s, u"Xorg"_s, u"X"_s};
    return names;
}

const QSet<QString> &audio()
{
    static const QSet<QString> names{u"pipewire"_s, u"pipewire-pulse"_s, u"wireplumber"_s, u"pulseaudio"_s};
    return names;
}

// The session and its helpers: without one of these windows, passwords, files or devices stop working, or the
// session ends. (Names, since a program started by hand, or by another desktop, is not in the session's slice.)
const QSet<QString> &session()
{
    static const QSet<QString> names{
        u"systemd"_s, u"(sd-pam)"_s, u"init"_s, u"login"_s, u"sshd"_s, u"sshd-session"_s, u"su"_s, u"sudo"_s,
        u"startplasma-wayland"_s, u"startplasma-x11"_s, u"plasma_session"_s, u"ksmserver"_s, u"kded6"_s, u"kcminit"_s,
        u"plasmalogin-helper"_s, u"sddm-helper"_s, u"gdm-session-worker"_s, u"gdm-wayland-session"_s, u"gnome-session-binary"_s,
        u"dbus-broker"_s, u"dbus-broker-launch"_s, u"dbus-daemon"_s, u"dbus-launch"_s,
        u"kglobalacceld"_s, u"kactivitymanagerd"_s, u"org_kde_powerdevil"_s, u"polkit-kde-authentication-agent-1"_s, u"kaccess"_s,
        u"xembedsniproxy"_s, u"gmenudbusmenuproxy"_s, u"plasma-keyboard"_s, u"xsettingsd"_s, u"ksystemstats"_s, u"kscreen_backend_launcher"_s,
        u"kscreenlocker_greet"_s, u"ksecretd"_s, u"kwalletd6"_s, u"gnome-keyring-daemon"_s, u"ssh-agent"_s, u"gpg-agent"_s,
        u"xdg-desktop-portal"_s, u"xdg-desktop-portal-kde"_s, u"xdg-desktop-portal-gtk"_s, u"xdg-document-portal"_s, u"xdg-permission-store"_s,
        u"at-spi-bus-launcher"_s, u"at-spi2-registryd"_s, u"dconf-service"_s, u"uresourced"_s, u"obexd"_s, u"fusermount3"_s,
        u"gvfsd"_s, u"gvfsd-fuse"_s, u"flatpak-session-helper"_s, u"flatpak-portal"_s,
    };
    return names;
}

QString baseName(const QString &path)
{
    return path.section(u'/', -1);
}

bool isOneOf(const ProcessFacts &facts, const QSet<QString> &names)
{
    // (the kernel keeps 15 letters of a name, and the file cannot always be read)
    constexpr int KernelNameLength = 15;
    if (facts.name.size() == KernelNameLength && std::any_of(names.cbegin(), names.cend(), [&facts](const QString &name) {
            return name.startsWith(facts.name);
        })) {
        return true;
    }
    // (sshd rewrites its own command line, and the name with it: "sshd-session: user@pts/0")
    return names.contains(facts.name) || names.contains(facts.name.section(u':', 0, 0)) || (!facts.exe.isEmpty() && names.contains(baseName(facts.exe)));
}

bool isKernel(const ProcessFacts &facts)
{
    return facts.pid == 2 || facts.ppid == 2;
}

QString unescape(const QString &text)
{
    // systemd's: "\x2d" for a dash
    QString out;
    for (qsizetype i = 0; i < text.size(); ++i) {
        bool ok = false;
        if (text[i] == u'\\' && i + 3 < text.size() && text[i + 1] == u'x') {
            const int code = QStringView(text).mid(i + 2, 2).toInt(&ok, 16);
            if (ok) {
                out += QChar(code);
                i += 3;
            }
        }
        if (!ok) {
            out += text[i];
        }
    }
    return out;
}

// programs that run other programs: the file name says nothing about the app
bool isInterpreter(const QString &name)
{
    static const QSet<QString> names{u"bash"_s, u"sh"_s, u"dash"_s, u"zsh"_s, u"fish"_s, u"env"_s, u"perl"_s, u"ruby"_s, u"node"_s, u"java"_s, u"gjs"_s, u"flatpak"_s, u"electron"_s, u"bwrap"_s, u"snap"_s, u"wine"_s, u"wine64"_s};
    return names.contains(name) || name.startsWith("python"_L1) || name.startsWith("electron"_L1);
}

// Chromium's own code makes this unit, and with it every browser and every app built on it: it names none of them.
bool saysNothing(const Unit &unit)
{
    return unit.name.startsWith("app-org.chromium.Chromium-"_L1);
}

// What a unit is when none of its processes has a window: two different programs must never become one, since the
// buttons act on all of it.
QString keyOf(const Unit &unit, const QString &firstExe, const std::function<QString(const QString &)> &desktopId)
{
    if (unit.login || unit.id.isEmpty()) {
        return u"unit:terminal"_s;
    }
    if (!saysNothing(unit)) {
        if (const QString id = desktopId(unit.id); !id.isEmpty()) {
            return u"app:"_s + id;
        }
        // (a service has its name to itself; a scope gets its one from whoever started the program)
        if (!unit.app || !unit.name.endsWith(".scope"_L1)) {
            return u"unit:"_s + unit.id;
        }
    }
    const QString file = baseName(firstExe);
    if (file.isEmpty() || isInterpreter(file)) {
        return u"scope:"_s + unit.name;
    }
    QString id = desktopId(file);
    if (id.isEmpty()) {
        id = desktopId(firstExe);
    }
    return id.isEmpty() ? QString(u"program:"_s + firstExe) : QString(u"app:"_s + id);
}
}

bool Grouping::isInterpreter(const QString &file)
{
    return ::isInterpreter(file);
}

Unit Grouping::parseUnit(const QString &cgroup)
{
    Unit unit;
    const QStringList parts = cgroup.split(u'/', Qt::SkipEmptyParts);
    qsizetype at = -1;
    qsizetype userManager = -1;
    for (qsizetype i = 0; i < parts.size(); ++i) {
        if (parts[i].startsWith("user@"_L1)) {
            userManager = i;
        } else if (parts[i].startsWith("session-"_L1) && parts[i].endsWith(".scope"_L1) && userManager < 0) {
            at = i;
            unit.login = true;
            break;
        } else if (userManager >= 0 && (!parts[i].endsWith(".slice"_L1) || (parts[i].startsWith("app-"_L1)))) {
            // The outermost one: Konsole makes further groups of its own inside, one for each tab.
            at = i;
            break;
        }
    }
    if (at < 0) {
        // (nothing of the user's: a service of the system)
        if (userManager < 0 && !parts.isEmpty()) {
            at = parts.size() - 1;
        } else {
            return unit;
        }
    }
    unit.name = parts[at];
    unit.path = u'/' + parts.mid(0, at + 1).join(u'/');

    QString id = unit.name.section(u'.', 0, -2);
    const bool scope = unit.name.endsWith(".scope"_L1);
    if (id.startsWith("app-"_L1)) {
        // app[-LAUNCHER]-ID[@RANDOM].service, app[-LAUNCHER]-ID-RANDOM.scope; a dash inside the ID is escaped
        unit.app = true;
        const QString random = id.section(u'@', 1);
        unit.autostart = random == "autostart"_L1;
        id = id.section(u'@', 0, 0);
        QStringList pieces = id.split(u'-').mid(1);
        if (!unit.name.endsWith(".service"_L1) && pieces.size() > 1) {
            pieces.removeLast();
        }
        id = pieces.isEmpty() ? QString() : pieces.constLast();
    } else if (id.startsWith("snap."_L1) && scope) {
        // snap.PACKAGE.APP-UUID.scope, whose desktop file is PACKAGE_APP
        unit.app = true;
        const QStringList pieces = id.split(u'.');
        if (pieces.size() >= 3) {
            id = pieces[1] + u'_' + pieces[2].left(pieces[2].indexOf(u'-') < 0 ? pieces[2].size() : pieces[2].indexOf(u'-'));
        }
    } else if (id.startsWith("dbus-:"_L1)) {
        // dbus-:1.28-org.example.Thing@0.service: started because somebody called it
        id = id.section(u'-', 2).section(u'@', 0, 0);
    } else {
        id = id.section(u'@', 0, 0);
    }
    unit.id = unescape(id);
    return unit;
}

bool Grouping::isProtected(const ProcessFacts &facts, qint64 me)
{
    if (facts.pid <= 2 || isKernel(facts)) {
        return true;
    }
    if (facts.uid != me || (facts.realUid >= 0 && facts.realUid != me)) {
        return true;
    }
    if (facts.cgroup.contains("/session.slice/"_L1) || facts.cgroup.contains("/init.scope"_L1)) {
        return true;
    }
    if (parseUnit(facts.cgroup).name.startsWith("plasma-"_L1)) {
        return true;
    }
    return facts.name == "plasmashell"_L1 || baseName(facts.exe) == "plasmashell"_L1 || isOneOf(facts, windowManager()) || isOneOf(facts, audio())
        || isOneOf(facts, session());
}

QHash<qint64, Placement> Grouping::place(const QList<ProcessFacts> &processes,
                                         qint64 me,
                                         const QHash<qint64, QString> &windows,
                                         bool windowsKnown,
                                         const std::function<QString(const QString &)> &desktopId)
{
    QHash<qint64, const ProcessFacts *> byPid;
    QHash<qint64, Placement> placed;
    QHash<QString, QString> firstExe; // of each unit
    for (const ProcessFacts &facts : processes) {
        byPid.insert(facts.pid, &facts);
        const Unit unit = placed[facts.pid].unit = parseUnit(facts.cgroup);
        if (!firstExe.contains(unit.path)) {
            firstExe.insert(unit.path, facts.exe);
        }
    }

    // the system's pieces, and the apps that can be told by themselves: by their window or their file
    QHash<qint64, QString> own;
    for (const ProcessFacts &facts : processes) {
        Placement &p = placed[facts.pid];
        if (isProtected(facts, me)) {
            p.group = Group::System;
            if (isKernel(facts)) {
                p.key = u"sys:kernel"_s;
            } else if (facts.uid != me || (facts.realUid >= 0 && facts.realUid != me)) {
                p.key = facts.uid >= FirstPerson && facts.uid <= LastPerson && facts.uid != me ? u"sys:users"_s : u"sys:services"_s;
            } else if (facts.name == "plasmashell"_L1) {
                p.key = u"sys:plasmashell"_s;
            } else if (isOneOf(facts, windowManager())) {
                p.key = u"sys:kwin"_s;
            } else if (isOneOf(facts, audio())) {
                p.key = u"sys:audio"_s;
            } else {
                p.key = u"sys:session"_s;
            }
            continue;
        }
        const QString file = baseName(facts.exe);
        QString id;
        if (const auto window = windows.constFind(facts.pid); window != windows.constEnd()) {
            id = desktopId(*window);
            if (id.isEmpty() && !isInterpreter(file)) {
                id = desktopId(file);
            }
        } else if ((p.unit.login || p.unit.name.isEmpty() || p.unit.name.startsWith("dbus-"_L1)) && !file.isEmpty() && !isInterpreter(file)) {
            // (only where the unit says nothing: inside an app's one, the editor's helper "git" is the editor's, and
            // the many parts of a service are the service)
            id = desktopId(file);
        }
        if (!id.isEmpty()) {
            own.insert(facts.pid, u"app:"_s + id);
        }
    }

    for (const ProcessFacts &facts : processes) {
        Placement &p = placed[facts.pid];
        if (!p.key.isEmpty()) {
            continue;
        }
        // Itself, or the nearest parent that is an app, as long as both are in the same group of systemd's: an app
        // started from another one is given a group of its own.
        const ProcessFacts *at = &facts;
        for (int steps = 0; at && steps < 64; ++steps) {
            if (const auto it = own.constFind(at->pid); it != own.constEnd()) {
                p.key = *it;
                break;
            }
            const ProcessFacts *parent = byPid.value(at->ppid);
            if (!parent || placed.value(parent->pid).unit.path != p.unit.path || isProtected(*parent, me)) {
                break;
            }
            at = parent;
        }
        if (!p.key.isEmpty()) {
            continue;
        }
        p.key = keyOf(p.unit, firstExe.value(p.unit.path), desktopId);
    }

    // An app is open when one of its processes has a window.
    QSet<QString> open;
    for (const ProcessFacts &facts : processes) {
        const Placement &p = placed[facts.pid];
        if (windows.contains(facts.pid) || (!windowsKnown && p.unit.app && !p.unit.autostart && p.key.startsWith("app:"_L1))) {
            open.insert(p.key);
        }
    }
    for (Placement &p : placed) {
        if (p.group != Group::System) {
            p.group = open.contains(p.key) ? Group::App : Group::Background;
        }
    }
    return placed;
}
