/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "hardware.h"

#include <QDir>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;

class HardwareTest : public QObject
{
    Q_OBJECT
    QTemporaryDir m_folder;

    void write(const QString &name, const QByteArray &text)
    {
        QFile file(m_folder.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(text);
    }
    void device(const QString &name, const QByteArray &kind, const QByteArray &maker, const QString &driver)
    {
        QVERIFY(QDir(m_folder.path()).mkpath(u"devices/"_s + name));
        QVERIFY(QDir(m_folder.path()).mkpath(u"drivers/"_s + driver));
        write(u"devices/"_s + name + u"/class"_s, kind);
        write(u"devices/"_s + name + u"/vendor"_s, maker);
        QVERIFY(QFile::link(m_folder.filePath(u"drivers/"_s + driver), m_folder.filePath(u"devices/"_s + name + u"/driver"_s)));
    }

private Q_SLOTS:
    void initTestCase()
    {
        device(u"0000:00:02.0"_s, "0x030000\n", "0x8086\n", u"xe"_s);
        write(u"devices/0000:00:02.0/sriov_numvfs"_s, "1\n");
        device(u"0000:00:02.1"_s, "0x030000\n", "0x8086\n", u"vfio-pci"_s);
        QVERIFY(QFile::link(m_folder.filePath(u"devices/0000:00:02.0"_s), m_folder.filePath(u"devices/0000:00:02.1/physfn"_s)));
        device(u"0000:00:1f.3"_s, "0x040300\n", "0x8086\n", u"snd_hda_intel"_s);
        device(u"0000:00:1e.0"_s, "0x030000\n", "0x1a03\n", u"ast"_s);
        device(u"0000:01:00.0"_s, "0x030200\n", "0x1002\n", u"amdgpu"_s);
        write(u"devices/0000:01:00.0/sriov_numvfs"_s, "2\n");
    }
    void tellsCopies()
    {
        const auto found = Hardware::graphics(m_folder.filePath(u"devices"_s));
        QCOMPARE(found.size(), 3);
        QVERIFY(!found[0].copy);
        QVERIFY(found[1].copy);
        QVERIFY(!found[2].copy);
        QVERIFY(found[2].folder.endsWith("0000:01:00.0"_L1));
    }
    void sharesTheTime()
    {
        const QString card = m_folder.filePath(u"devices/0000:00:02.0"_s);
        QCOMPARE(Hardware::graphicsShare(card), 0.5);
        write(u"devices/0000:00:02.0/sriov_numvfs"_s, "3\n");
        QCOMPARE(Hardware::graphicsShare(card), 0.25);
        write(u"devices/0000:00:02.0/sriov_numvfs"_s, "0\n");
        QCOMPARE(Hardware::graphicsShare(card), 1);
        QCOMPARE(Hardware::graphicsShare(m_folder.filePath(u"devices/0000:01:00.0"_s)), 1); // (only xe counts so)
        QCOMPARE(Hardware::graphicsShare(QString()), 1);
    }
    void numbersAsTheSensors()
    {
        const auto all = Hardware::graphics(m_folder.filePath(u"devices"_s));
        QCOMPARE(Hardware::numbered(all, 3).size(), 3);
        // (the copy was set aside after the sensors' service had started: its gpu1 is the other card)
        const auto before = Hardware::numbered(all, 2);
        QCOMPARE(before.size(), 2);
        QVERIFY(!before[1].copy);
        QVERIFY(before[1].folder.endsWith("0000:01:00.0"_L1));
        QVERIFY(Hardware::numbered(all, 4).isEmpty());
        QVERIFY(Hardware::numbered(all, 1).isEmpty());
        QVERIFY(Hardware::numbered({}, 0).isEmpty());
    }
    void readsTheClock()
    {
        const QString xe = m_folder.filePath(u"devices/0000:00:02.0"_s);
        QCOMPARE(Hardware::graphicsClock(xe).fastest, 0);
        QVERIFY(QDir(xe).mkpath(u"tile0/gt0/freq0"_s));
        write(u"devices/0000:00:02.0/tile0/gt0/freq0/act_freq"_s, "650\n");
        write(u"devices/0000:00:02.0/tile0/gt0/freq0/rp0_freq"_s, "1500\n");
        QCOMPARE(Hardware::graphicsClock(xe).now, 650);
        QCOMPARE(Hardware::graphicsClock(xe).fastest, 1500);
        // (asleep at that moment)
        write(u"devices/0000:00:02.0/tile0/gt0/freq0/act_freq"_s, "0\n");
        write(u"devices/0000:00:02.0/tile0/gt0/freq0/cur_freq"_s, "1200\n");
        QCOMPARE(Hardware::graphicsClock(xe).now, 1200);
        const QString i915 = m_folder.filePath(u"devices/0000:00:1f.3"_s);
        QVERIFY(QDir(i915).mkpath(u"drm/card1"_s));
        write(u"devices/0000:00:1f.3/drm/card1/gt_act_freq_mhz"_s, "300\n");
        write(u"devices/0000:00:1f.3/drm/card1/gt_RP0_freq_mhz"_s, "1300\n");
        QCOMPARE(Hardware::graphicsClock(i915).now, 300);
        QCOMPARE(Hardware::graphicsClock(i915).fastest, 1300);
        QCOMPARE(Hardware::graphicsClock(QString()).fastest, 0);
    }
};

QTEST_GUILESS_MAIN(HardwareTest)
#include "hardwaretest.moc"
