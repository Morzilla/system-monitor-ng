/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "rowmodel.h"

#include <QSet>

int RowModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant RowModel::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid | CheckIndexOption::ParentIsInvalid)) {
        return {};
    }
    const Row &row = m_rows[index.row()];
    switch (role) {
    case KeyRole:
        return row.key;
    case OwnerRole:
        return row.owner;
    case KindRole:
        return int(row.kind);
    case NameRole:
    case Qt::DisplayRole:
        return row.name;
    case NoteRole:
        return row.note;
    case PidRole:
        return row.pid;
    case IconRole:
        return row.icon;
    case IndentedRole:
        return row.indented;
    case ExpandableRole:
        return row.expandable;
    case ExpandedRole:
        return row.expanded;
    case GoneRole:
        return row.gone;
    default:
        break;
    }
    if (role >= TextRole && role < int(TextRole) + FigureCount) {
        return row.text[role - TextRole];
    }
    if (role >= HeatRole && role < int(HeatRole) + FigureCount) {
        return row.heat[role - HeatRole];
    }
    return {};
}

QHash<int, QByteArray> RowModel::roleNames() const
{
    return {
        {KeyRole, "key"},
        {OwnerRole, "owner"},
        {KindRole, "kind"},
        {NameRole, "name"},
        {NoteRole, "note"},
        {PidRole, "pid"},
        {IconRole, "iconName"},
        {IndentedRole, "indented"},
        {ExpandableRole, "expandable"},
        {ExpandedRole, "expanded"},
        {GoneRole, "gone"},
        {int(TextRole) + Cpu, "cpuText"},
        {int(TextRole) + Memory, "memoryText"},
        {int(TextRole) + Disk, "diskText"},
        {int(TextRole) + Network, "networkText"},
        {int(TextRole) + Gpu, "gpuText"},
        {int(HeatRole) + Cpu, "cpuHeat"},
        {int(HeatRole) + Memory, "memoryHeat"},
        {int(HeatRole) + Disk, "diskHeat"},
        {int(HeatRole) + Network, "networkHeat"},
        {int(HeatRole) + Gpu, "gpuHeat"},
    };
}

void RowModel::setRows(const QList<Row> &rows)
{
    Q_EMIT aboutToUpdate();
    QSet<QString> wanted;
    wanted.reserve(rows.size());
    for (const Row &row : rows) {
        wanted.insert(row.key);
    }
    for (qsizetype i = m_rows.size() - 1; i >= 0; --i) {
        if (!wanted.contains(m_rows[i].key)) {
            // (a run of them at once)
            qsizetype first = i;
            while (first > 0 && !wanted.contains(m_rows[first - 1].key)) {
                --first;
            }
            beginRemoveRows({}, int(first), int(i));
            m_rows.remove(first, i - first + 1);
            endRemoveRows();
            i = first;
        }
    }

    QSet<QString> present;
    for (const Row &row : std::as_const(m_rows)) {
        present.insert(row.key);
    }
    for (qsizetype i = 0; i < rows.size(); ++i) {
        if (!present.contains(rows[i].key)) {
            qsizetype last = i;
            while (last + 1 < rows.size() && !present.contains(rows[last + 1].key)) {
                ++last;
            }
            beginInsertRows({}, int(i), int(last));
            for (qsizetype n = i; n <= last; ++n) {
                m_rows.insert(n, rows[n]);
            }
            endInsertRows();
            i = last;
            continue;
        }
        if (m_rows[i].key != rows[i].key) {
            qsizetype from = i + 1;
            while (m_rows[from].key != rows[i].key) {
                ++from;
            }
            beginMoveRows({}, int(from), int(from), {}, int(i));
            m_rows.move(from, i);
            endMoveRows();
        }
        if (m_rows[i] != rows[i]) {
            m_rows[i] = rows[i];
            Q_EMIT dataChanged(index(int(i)), index(int(i)));
        }
    }
    Q_EMIT updated();
}

int RowModel::indexOf(const QString &key) const
{
    for (qsizetype i = 0; i < m_rows.size(); ++i) {
        if (m_rows[i].key == key) {
            return int(i);
        }
    }
    return -1;
}

QString RowModel::keyAt(int row) const
{
    return row >= 0 && row < m_rows.size() ? m_rows[row].key : QString();
}

QString RowModel::ownerAt(int row) const
{
    return row >= 0 && row < m_rows.size() ? m_rows[row].owner : QString();
}
