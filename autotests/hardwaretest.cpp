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
};

QTEST_GUILESS_MAIN(HardwareTest)
#include "hardwaretest.moc"
