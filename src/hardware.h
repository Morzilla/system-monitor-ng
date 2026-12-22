/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// What the computer is made of, by the names the parts have: from udev, that has read them at start (also the memory
// modules, whose table only root may read) and knows the names of the PCI and USB devices.
#pragma once

#include <QHash>
#include <QString>

namespace Hardware
{
struct Name {
    QString brief{}; // for a card; empty when it is not known
    QString full{};
};

Name memory();
/** the same from udev's properties of the computer's board */
Name memory(const QHash<QString, QString> &properties);
/** the disk the system is on */
Name disk();
/** a network device, by its name in the kernel */
Name network(const QString &interface);
/** without the maker's long name and what everybody knows of such a card */
QString shortNetwork(const QString &model);
}
