/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "hardware.h"

#include "format.h"

#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QRegularExpression>
#include <QStorageInfo>
#include <QStringList>

#include <libudev.h>

#include <algorithm>
#include <memory>

using namespace Qt::StringLiterals;

namespace
{
QByteArray line(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().trimmed() : QByteArray();
}

QHash<QString, QString> properties(const char *subsystem, const QString &name)
{
    QHash<QString, QString> found;
    const std::unique_ptr<udev, decltype(&udev_unref)> context(udev_new(), udev_unref);
    if (!context) {
        return found;
    }
    const std::unique_ptr<udev_device, decltype(&udev_device_unref)> device(udev_device_new_from_subsystem_sysname(context.get(), subsystem, QFile::encodeName(name).constData()),
                                                                          udev_device_unref);
    if (!device) {
        return found;
    }
    for (udev_list_entry *entry = udev_device_get_properties_list_entry(device.get()); entry; entry = udev_list_entry_get_next(entry)) {
        found.insert(QString::fromUtf8(udev_list_entry_get_name(entry)), QString::fromUtf8(udev_list_entry_get_value(entry)));
    }
    return found;
}

// what the makers of boards write when they have nothing to write
QString meant(const QString &text)
{
    static const QRegularExpression nothing(u"^(unknown|other|not specified|undefined|none|ram|dram|to be filled.*|<.*>|0+|[-. ]*)$"_s, QRegularExpression::CaseInsensitiveOption);
    const QString simple = text.simplified();
    return nothing.match(simple).hasMatch() ? QString() : simple;
}
}

Hardware::Name Hardware::memory()
{
    return memory(properties("dmi", u"id"_s));
}

Hardware::Name Hardware::memory(const QHash<QString, QString> &properties)
{
    QStringList sizes;
    QStringList modules;
    QString type;
    qint64 speed = 0;
    for (int i = 0; i < 64; ++i) {
        const auto of = [&properties, i](QLatin1StringView what) {
            return properties.value(u"MEMORY_DEVICE_%1_%2"_s.arg(i).arg(what));
        };
        const double bytes = of("SIZE"_L1).toDouble();
        if (bytes <= 0) {
            continue; // (an empty slot, or none at all)
        }
        const double gib = bytes / Format::GiB;
        sizes.append(Format::number(gib, gib == qint64(gib) ? 0 : 1));
        if (type.isEmpty()) {
            type = meant(of("TYPE"_L1));
        }
        // (they all go as fast as the slowest)
        qint64 fast = of("CONFIGURED_SPEED_MTS"_L1).toLongLong();
        fast = fast > 0 ? fast : of("SPEED_MTS"_L1).toLongLong();
        if (fast > 0) {
            speed = speed > 0 ? std::min(speed, fast) : fast;
        }
        QStringList module{sizes.constLast() + u" GB"_s};
        for (const QString &part : {meant(of("MANUFACTURER"_L1)), meant(of("PART_NUMBER"_L1))}) {
            if (!part.isEmpty()) {
                module.append(part);
            }
        }
        modules.append(module.join(u' '));
    }
    if (type.isEmpty()) {
        return {}; // (a virtual machine: how much there is, the card says already)
    }
    const QString kind = speed > 0 ? u"%1-%2"_s.arg(type).arg(speed) : type;
    const bool same = std::all_of(sizes.cbegin(), sizes.cend(), [&sizes](const QString &size) {
        return size == sizes.constFirst();
    });
    const QString much = sizes.size() == 1 ? sizes.constFirst() : same ? u"%1 × %2"_s.arg(sizes.size()).arg(sizes.constFirst()) : sizes.join(u" + "_s);
    return {.brief = u"%1, %2 GB"_s.arg(kind, much), .full = kind + u'\n' + modules.join(u'\n')};
}

Hardware::Name Hardware::disk()
{
    // from the file system down to the real thing: the encrypted volume, the partition, the disk
    const QString blocks = u"/sys/class/block/"_s;
    QString name = QFileInfo(QFileInfo(QString::fromLocal8Bit(QStorageInfo::root().device())).canonicalFilePath()).fileName();
    for (int depth = 0; depth < 8 && !name.isEmpty(); ++depth) {
        const QStringList under = QDir(blocks + name + u"/slaves"_s).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        if (!under.isEmpty()) {
            name = under.constFirst();
        } else if (QFile::exists(blocks + name + u"/partition"_s)) {
            name = QFileInfo(QFileInfo(blocks + name).canonicalFilePath()).dir().dirName();
        } else {
            break;
        }
    }
    // ("name" is what a memory card has)
    for (const QString &file : {u"/device/model"_s, u"/device/name"_s}) {
        QFile model(blocks + name + file);
        if (!name.isEmpty() && model.open(QIODevice::ReadOnly)) {
            const QString text = QString::fromUtf8(model.readAll()).simplified();
            return {.brief = text, .full = text};
        }
    }
    return {};
}

QString Hardware::shortNetwork(const QString &model)
{
    static const QRegularExpression extra(u"\\s*\\b(PCIe|PCI Express|PCI-E|Gigabit Ethernet|Wireless (Network )?Adapter|Network Adapter|Network Connection|Ethernet Controller)\\b.*$"_s,
                                          QRegularExpression::CaseInsensitiveOption);
    const QString brief = QString(model).remove(extra).simplified();
    return brief.isEmpty() ? model.simplified() : brief;
}

Hardware::Name Hardware::network(const QString &interface)
{
    const auto found = properties("net", interface);
    QString model = found.value(u"ID_MODEL_FROM_DATABASE"_s);
    if (model.isEmpty()) {
        model = found.value(u"ID_MODEL"_s).replace(u'_', u' '); // (a USB one says it by itself)
    }
    if (model.isEmpty()) {
        return {};
    }
    const QString maker = found.value(u"ID_VENDOR_FROM_DATABASE"_s);
    return {.brief = shortNetwork(model), .full = maker.isEmpty() ? model : maker + u'\n' + model};
}

QList<Hardware::Graphics> Hardware::graphics(const QString &devices)
{
    QList<Graphics> found;
    const auto entries = QDir(devices).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QFileInfo &entry : entries) {
        const QString folder = entry.canonicalFilePath();
        const QByteArray kind = line(folder + u"/class"_s);
        const QByteArray maker = line(folder + u"/vendor"_s);
        // (those the sensors know: a server's little display chip has no number)
        if ((kind == "0x030000" || kind == "0x030200" || kind == "0x038000") && (maker == "0x8086" || maker == "0x1002" || maker == "0x10de")) {
            found.append({.folder = folder, .copy = QFile::exists(folder + u"/physfn"_s)});
        }
    }
    std::ranges::sort(found, {}, &Graphics::folder);
    return found;
}

double Hardware::graphicsShare(const QString &folder)
{
    if (QFileInfo(folder + u"/driver"_s).canonicalFilePath().section(u'/', -1) != "xe"_L1) {
        return 1;
    }
    return 1.0 / (1 + std::max(0, line(folder + u"/sriov_numvfs"_s).toInt()));
}

QList<Hardware::Graphics> Hardware::numbered(QList<Graphics> all, qsizetype many)
{
    if (all.size() != many) {
        all.removeIf([](const Graphics &one) {
            return one.copy;
        });
    }
    return all.size() == many ? all : QList<Graphics>();
}

Hardware::Clock Hardware::graphicsClock(const QString &folder)
{
    const auto read = [](const QString &now, const QString &wanted, const QString &fastest) {
        // (it sleeps between two pictures and says 0 then, at one look in two: what it runs at when it wakes)
        const double at = line(now).toDouble();
        return Clock{.now = at > 0 ? at : line(wanted).toDouble(), .fastest = line(fastest).toDouble()};
    };
    // the xe driver, and i915
    if (const QString xe = folder + u"/tile0/gt0/freq0/"_s; !folder.isEmpty() && QFile::exists(xe)) {
        return read(xe + u"act_freq"_s, xe + u"cur_freq"_s, xe + u"rp0_freq"_s);
    }
    const QStringList cards = folder.isEmpty() ? QStringList() : QDir(folder + u"/drm"_s).entryList({u"card*"_s}, QDir::Dirs);
    const QString i915 = folder + u"/drm/"_s + cards.value(0);
    return cards.isEmpty() ? Clock() : read(i915 + u"/gt_act_freq_mhz"_s, i915 + u"/gt_cur_freq_mhz"_s, i915 + u"/gt_RP0_freq_mhz"_s);
}
