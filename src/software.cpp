/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "software.h"

#include <KConfigGroup>
#include <KDesktopFile>
#include <KOSRelease>

#include <QRegularExpression>
#include <QStandardPaths>
#include <QStringList>
#include <QSysInfo>

using namespace Qt::StringLiterals;

QString Software::computer()
{
    const QString name = QSysInfo::machineHostName();
    // (what one is called that nobody gave a name: by itself, or by the network with the number it gave)
    static const QRegularExpression number(u"^[0-9.]+$|:"_s);
    return name.section(u'.', 0, 0) == "localhost"_L1 || number.match(name).hasMatch() ? QString() : name;
}

Software::Name Software::distribution()
{
    const KOSRelease release;
    const QString brief = QStringList{release.name(), release.versionId()}.join(u' ').trimmed();
    return {.brief = brief, .full = release.prettyName().isEmpty() ? brief : release.prettyName()};
}

QString Software::briefKernel(const QString &release)
{
    static const QRegularExpression number(u"^\\d+(\\.\\d+)+(-rc\\d+)?"_s);
    const auto found = number.match(release);
    return found.hasMatch() ? found.captured() : release;
}

Software::Name Software::kernel()
{
    const QString release = QSysInfo::kernelVersion();
    return {.brief = briefKernel(release), .full = release};
}

QString Software::plasma()
{
    if (!qEnvironmentVariable("XDG_CURRENT_DESKTOP").split(u':').contains("KDE"_L1)) {
        return {};
    }
    // (where KDE's own Info Centre reads it too: Plasma answers no question about it)
    for (const QString &session : {u"wayland-sessions/plasma.desktop"_s, u"xsessions/plasmax11.desktop"_s, u"xsessions/plasma.desktop"_s}) {
        const QString file = QStandardPaths::locate(QStandardPaths::GenericDataLocation, session);
        if (const QString version = file.isEmpty() ? QString() : KDesktopFile(file).desktopGroup().readEntry("X-KDE-PluginInfo-Version"); !version.isEmpty()) {
            return version;
        }
    }
    return {};
}
