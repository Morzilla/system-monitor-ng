/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// What is saved to a file: the list of the processes as a table, and the picture of the graphs.
#pragma once

#include <QByteArray>
#include <QLocale>
#include <QString>
#include <QStringList>

namespace Export
{
/** as the spreadsheets of this country read it: with ";" where the decimals have a comma */
QByteArray table(const QList<QStringList> &lines, const QLocale &locale);
/** all of it or nothing; an empty text, or what went wrong */
QString write(const QString &path, const QByteArray &data);
}
