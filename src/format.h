/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// How the figures are written, the same on every page.
#pragma once

#include <QString>

namespace Format
{
/** below this a rate or a share is shown as a dash: nothing worth a number */
constexpr double Least = 0.05;

QString number(double value, int decimals);
/** "33,3%", a dash for next to nothing */
QString percent(double value);
/** bytes as "1,3 GB": 1024 at a time, as people know memory (32 GB of it are sold and are shown as 31 or 32) */
QString size(double bytes);
/** bytes a second as "18,6 MB/s", a dash for next to nothing */
QString rate(double bytes);
/** the same with "0,0 MB/s" for next to nothing: where a dash alone would look like a fault */
QString speed(double bytes);
/** "3 h 12 min" */
QString duration(double seconds);
/** for a figure the system does not give */
QString unknown();
constexpr double MiB = 1024.0 * 1024.0;
constexpr double GiB = MiB * 1024.0;
}
