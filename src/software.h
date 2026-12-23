/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// What the computer is called and what runs on it: the distribution, Plasma and the kernel. What is not known is empty.
#pragma once

#include "hardware.h"

#include <QString>

namespace Software
{
using Name = Hardware::Name;

/** the name it has on the network */
QString computer();
Name distribution();
Name kernel();
/** "7.3.8-300.fc45.x86_64" as "7.3.8", that the makers of a distribution add their own numbers to */
QString briefKernel(const QString &release);
/** Plasma's version, where the desktop is Plasma */
QString plasma();
}
