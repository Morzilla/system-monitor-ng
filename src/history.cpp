/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "history.h"

#include <algorithm>

void History::add(double value)
{
    m_values.append(value);
    if (m_values.size() > m_length) {
        m_values.removeFirst();
    }
}

void History::stretch(int length)
{
    if (length == m_length) {
        return;
    }
    const double step = double(m_length - 1) / (length - 1); // (one of the new steps, in old ones)
    QList<double> values;
    const auto last = m_values.size() - 1;
    for (int i = 0; last >= 0 && i < length && i * step <= double(last); ++i) {
        const double at = double(last) - i * step;
        const auto before = qsizetype(at);
        const double after = m_values[std::min(before + 1, last)];
        values.prepend(m_values[before] + (after - m_values[before]) * (at - double(before)));
    }
    m_values = values;
    m_length = length;
}
