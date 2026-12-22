/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#pragma once

#include <QList>

/** the last minute of a figure, one value every update: the list's, unless told how many there are in a minute */
class History
{
public:
    static constexpr int Interval = 2; // seconds, a little over: 2.2 with the work and the pause in between
    static constexpr int Length = 28;

    explicit History(int length = Length)
        : m_length(length)
    {
    }
    void add(double value);
    /** the same minute with another number of values */
    void stretch(int length);
    const QList<double> &values() const
    {
        return m_values;
    }

private:
    QList<double> m_values;
    int m_length;
};
