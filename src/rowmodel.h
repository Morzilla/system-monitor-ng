/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// The list as it is shown, one flat list of rows: groups, apps, processes. It is given the rows it should have and
// goes there with the fewest changes, so that the view keeps its place and only draws again what is different.
#pragma once

#include <QAbstractListModel>
#include <qqmlintegration.h>

#include <array>

enum Figure {
    Cpu,
    Memory,
    Disk,
    Network,
    Gpu,
    FigureCount,
};

struct Row {
    enum Kind {
        GroupRow,
        AppRow,
        ProcessRow,
    };
    QString key;
    QString owner; // the app or process that is chosen by clicking here
    Kind kind = AppRow;
    QString name;
    QString note;
    QString pid; // only in the list of all the processes
    QString icon;
    bool indented = false;
    bool expandable = false;
    bool expanded = false;
    bool gone = false; // it ended, and stays in its place until the pointer leaves the list
    std::array<QString, FigureCount> text;
    std::array<double, FigureCount> heat{}; // 0…1, -1 when the figure cannot be known
    bool operator==(const Row &) const = default;
};

class RowModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("the monitor has one")
public:
    enum Role {
        KeyRole = Qt::UserRole + 1,
        OwnerRole,
        KindRole,
        NameRole,
        NoteRole,
        PidRole,
        IconRole,
        IndentedRole,
        ExpandableRole,
        ExpandedRole,
        GoneRole,
        TextRole, // FigureCount of them, then as many for the heat
        HeatRole = TextRole + int(FigureCount),
    };

    using QAbstractListModel::QAbstractListModel;

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    void setRows(const QList<Row> &rows);
    Q_INVOKABLE int indexOf(const QString &key) const;
    Q_INVOKABLE QString keyAt(int row) const;
    Q_INVOKABLE QString ownerAt(int row) const;

Q_SIGNALS:
    // around each update, so that the view can stay where it is
    void aboutToUpdate();
    void updated();

private:
    QList<Row> m_rows;
};
