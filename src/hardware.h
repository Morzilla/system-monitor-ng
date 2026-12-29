/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// What the computer is made of, by the names the parts have: from udev, that has read them at start (also the memory
// modules, whose table only root may read) and knows the names of the PCI and USB devices.
#pragma once

#include <QHash>
#include <QList>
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

/** a graphics card as the kernel has it */
struct Graphics {
    QString folder{}; // in /sys
    bool copy = false; // a part of another one, set aside for a virtual machine (SR-IOV)
};
/** in the order the sensors number them: the first is gpu0 */
QList<Graphics> graphics(const QString &devices = QStringLiteral("/sys/bus/pci/devices"));
/**
 * The ones that the service with the sensors has a number for, when it has so many. It looks only once, at its start:
 * copies set aside since then are not among them, and would shift the others. Empty if it cannot be told.
 */
QList<Graphics> numbered(QList<Graphics> all, qsizetype many);
/**
 * What the sensor's percentage is to be multiplied by. Intel's xe driver counts as the whole only the computer's own
 * share of the time: with one copy set aside, in use or not, half of it, and a card half busy is said to be at 100%.
 */
double graphicsShare(const QString &folder);
/** the clock of one of Intel's cards in MHz, now (or as last asked for, if it sleeps) and at its fastest; 0 where the
 * kernel does not say */
struct Clock {
    double now = 0;
    double fastest = 0;
};
Clock graphicsClock(const QString &folder);
}
