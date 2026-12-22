/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "format.h"
#include "names.h"

#include <QLocale>

using namespace Qt::StringLiterals;

namespace
{
const QString &dash()
{
    static const QString text = u"–"_s;
    return text;
}
}

QString Format::number(double value, int decimals)
{
    static const QLocale locale = [] {
        QLocale l;
        l.setNumberOptions(QLocale::OmitGroupSeparator);
        return l;
    }();
    return locale.toString(value, 'f', decimals);
}

QString Format::percent(double value)
{
    return value < Least ? dash() : number(value, 1) + u'%';
}

QString Format::size(double bytes)
{
    // (from "1000 MB" on, in GB: four digits are hard to compare)
    if (bytes >= 1000 * MiB) {
        const double gib = bytes / GiB;
        return number(gib, gib >= 100 ? 0 : 1) + u" GB"_s;
    }
    if (bytes >= MiB) {
        return number(bytes / MiB, 0) + u" MB"_s;
    }
    return bytes > 0 ? u"< 1 MB"_s : dash();
}

QString Format::rate(double bytes)
{
    return bytes / MiB < Least ? dash() : speed(bytes);
}

QString Format::speed(double bytes)
{
    const double mib = bytes / MiB;
    return number(mib, mib >= 100 ? 0 : 1) + u" MB/s"_s;
}

QString Format::duration(double seconds)
{
    const auto minutes = qint64(seconds / 60);
    if (minutes < 1) {
        return t("less than a minute", "meno di un minuto");
    }
    const qint64 hours = minutes / 60;
    if (hours < 1) {
        return u"%1 min"_s.arg(minutes);
    }
    if (hours < 24) {
        return u"%1 h %2 min"_s.arg(hours).arg(minutes % 60);
    }
    const qint64 days = hours / 24;
    return days == 1 ? t("1 day %1 h", "1 giorno %1 h").arg(hours % 24) : t("%1 days %2 h", "%1 giorni %2 h").arg(days).arg(hours % 24);
}

QString Format::unknown()
{
    return t("n/a", "n/d");
}
