/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "history.h"

#include <QTest>

class HistoryTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void keepsAMinute()
    {
        History history(31);
        for (int i = 0; i < 40; ++i) {
            history.add(i);
        }
        QCOMPARE(history.values().size(), 31);
        QCOMPARE(history.values().constFirst(), 9);
        QCOMPARE(history.values().constLast(), 39);
    }
    // the newest stays at the right edge, and what was half a minute ago stays there
    void changesPace()
    {
        History history(31);
        for (int i = 0; i < 31; ++i) {
            history.add(i);
        }
        history.stretch(121);
        QCOMPARE(history.values().size(), 121);
        QCOMPARE(history.values().constFirst(), 0);
        QCOMPARE(history.values().at(60), 15);
        QCOMPARE(history.values().at(62), 15.5);
        QCOMPARE(history.values().constLast(), 30);
        history.stretch(31);
        QCOMPARE(history.values().size(), 31);
        QCOMPARE(history.values().at(15), 15);
        history.add(31);
        QCOMPARE(history.values().size(), 31);
        QCOMPARE(history.values().constLast(), 31);
    }
    void changesPaceSoon()
    {
        History history(61);
        history.stretch(121);
        QVERIFY(history.values().isEmpty());
        history.add(5);
        history.stretch(31);
        QCOMPARE(history.values(), QList<double>{5});
        history.add(9);
        history.stretch(61);
        QCOMPARE(history.values(), (QList<double>{5, 7, 9}));
    }
};

QTEST_GUILESS_MAIN(HistoryTest)
#include "historytest.moc"
