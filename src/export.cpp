/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "export.h"

#include <QSaveFile>

using namespace Qt::StringLiterals;

QByteArray Export::table(const QList<QStringList> &lines, const QLocale &locale)
{
    const QChar separator = locale.decimalPoint() == u","_s ? u';' : u',';
    QString text;
    for (const QStringList &line : lines) {
        for (qsizetype i = 0; i < line.size(); ++i) {
            QString cell = line[i];
            // (a process may call itself anything: a spreadsheet would take these for a formula)
            if (!cell.isEmpty() && u"=+-@\t\r"_s.contains(cell[0])) {
                cell.prepend(u'\'');
            }
            if (cell.contains(separator) || cell.contains(u'"') || cell.contains(u'\n') || cell.contains(u'\r')) {
                cell = u'"' + cell.replace(u'"', u"\"\""_s) + u'"';
            }
            text += (i > 0 ? QString(separator) : QString()) + cell;
        }
        text += u"\r\n"_s;
    }
    // (the mark at the start tells Excel that it is UTF-8)
    return "\xEF\xBB\xBF" + text.toUtf8();
}

QString Export::write(const QString &path, const QByteArray &data)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
        return file.errorString();
    }
    return {};
}
