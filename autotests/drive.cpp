/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// sysmondrive OUTDIR WxH ACTION…: the program's window, driven with real mouse and key events. Only for a hidden
// compositor: see hidden.sh.
//   rclick:TEXT (the first of that name, in the list)  click:TEXT  dclick:TEXT  hover:TEXT  away  key:NAME  type:TEXT  wait:MS  shot:NAME  save:FILE.csv|png  texts  rows[:MOST]  sh:COMMAND  load:MS (own CPU)  minimize  restore
#include "admin.h"
#include "monitor.h"
#include "procinfo.h"

#include <KLocalizedQmlContext>

#include <QApplication>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QtPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTest>
#include <QTextStream>

#include <qpa/qwindowsysteminterface.h>

#include <ctime>

using namespace Qt::StringLiterals;

// (the pages are a static module: without this the linker leaves its types out)
Q_IMPORT_PLUGIN(org_ng_systemmonitorPlugin)

namespace
{
// the one drawn last, which is the one on top: a dialog's button over the page's of the same name
QQuickItem *find(QQuickItem *root, const QString &text, bool first = false)
{
    if (!root->isVisible() || root->opacity() == 0) {
        return nullptr;
    }
    if (root->property("text").toString() == text && root->width() > 0) {
        return root;
    }
    const auto children = root->childItems();
    QQuickItem *found = nullptr;
    for (QQuickItem *child : children) {
        if (auto *one = find(child, text, first)) {
            found = one;
            if (first) {
                break;
            }
        }
    }
    return found;
}

void texts(QQuickItem *item, QTextStream &out)
{
    if (!item->isVisible()) {
        return;
    }
    const QString text = item->property("text").toString();
    if (!text.isEmpty() && item->inherits("QQuickText")) {
        const QPointF at = item->mapToScene({0, 0});
        out << "  [" << int(at.x()) << ',' << int(at.y()) << ' ' << int(item->width()) << 'x' << int(item->height()) << "] " << text.left(140)
            << (item->property("truncated").toBool() ? " (cut)" : "") << '\n';
    }
    const auto children = item->childItems();
    for (QQuickItem *child : children) {
        texts(child, out);
    }
}

double cpuMs()
{
    timespec time{};
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &time);
    return double(time.tv_sec) * 1000 + double(time.tv_nsec) / 1e6;
}
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QTextStream out(stdout);
    const QStringList arguments = app.arguments();
    if (arguments.size() < 3) {
        return 1;
    }
    // (DEVICES: another computer's /sys/devices, for its cores)
    if (const QString devices = qEnvironmentVariable("DEVICES"); !devices.isEmpty()) {
        Proc::setDevicesFolder(devices);
    }
    // (no question for the password here: HELPER is a command that starts the helper as this user)
    if (const QString helper = qEnvironmentVariable("HELPER"); !helper.isEmpty()) {
        Admin::setUsualCommand(helper.split(u' '));
    }
    QQmlApplicationEngine engine;
    KLocalization::setupLocalizedContext(&engine);
    engine.loadFromModule("org.ng.systemmonitor", "Main");
    if (engine.rootObjects().isEmpty()) {
        return 1;
    }
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
    const QStringList size = arguments[2].split(u'x');
    window->resize(size[0].toInt(), size[1].toInt());
    window->show();
    if (!QTest::qWaitForWindowExposed(window)) {
        out << "no window\n";
        return 1;
    }
    // (the hidden KWin has no keyboard, and without one no window ever gets the focus)
    QWindowSystemInterface::handleFocusWindowChanged(window);
    auto *monitor = window->findChild<Monitor *>();
    QTest::qWait(500);

    for (const QString &argument : arguments.mid(3)) {
        const QString action = argument.section(u':', 0, 0);
        const QString value = argument.section(u':', 1);
        if (action == "click"_L1 || action == "hover"_L1 || action == "dclick"_L1 || action == "rclick"_L1) {
            QQuickItem *item = find(window->contentItem(), value, action == "rclick"_L1);
            if (!item) {
                out << "NOT FOUND " << value << '\n';
                continue;
            }
            const QPoint at = item->mapToScene({item->width() / 2, item->height() / 2}).toPoint();
            QTest::mouseMove(window, at);
            QTest::qWait(50);
            if (action == "click"_L1) {
                QTest::mouseClick(window, Qt::LeftButton, {}, at);
            } else if (action == "rclick"_L1) {
                QTest::mouseClick(window, Qt::RightButton, {}, at);
            } else if (action == "dclick"_L1) {
                QTest::mouseDClick(window, Qt::LeftButton, {}, at);
            }
            QTest::qWait(400);
            out << action << ' ' << value << " at " << at.x() << ',' << at.y() << '\n';
        } else if (action == "minimize"_L1) {
            window->showMinimized();
            QTest::qWait(300);
            out << "exposed " << window->isExposed() << '\n';
        } else if (action == "restore"_L1) {
            window->showNormal();
            QTest::qWait(300);
            out << "exposed " << window->isExposed() << '\n';
        } else if (action == "away"_L1) {
            QTest::mouseMove(window, {3, window->height() - 3});
            QTest::qWait(100);
        } else if (action == "key"_L1) {
            const QKeySequence sequence(value);
            QTest::keyClick(window, sequence[0].key(), sequence[0].keyboardModifiers());
            QTest::qWait(150);
            out << value << ": active " << window->isActive() << ", focus on " << (window->activeFocusItem() ? window->activeFocusItem()->metaObject()->className() : "nothing") << '\n';
        } else if (action == "type"_L1) {
            for (const QChar letter : value) {
                QTest::keyClick(window, letter.toLatin1());
            }
            QTest::qWait(300);
        } else if (action == "wait"_L1) {
            QTest::qWait(value.toInt());
        } else if (action == "shot"_L1) {
            QTest::qWait(200);
            window->grabWindow().save(arguments[1] + u'/' + value + u".png"_s);
        } else if (action == "save"_L1) { // (what the dialog would do, without the dialog)
            const QString path = arguments[1] + u'/' + value;
            if (value.endsWith(".png"_L1)) {
                auto *page = window->findChild<QQuickItem *>(u"performancePage"_s);
                QMetaObject::invokeMethod(page, "takePicture", Q_ARG(QVariant, QVariant()));
                QTest::qWait(700);
            } else {
                monitor->takeList();
            }
            QMetaObject::invokeMethod(window, "save", Q_ARG(QVariant, QUrl::fromLocalFile(path)));
            QTest::qWait(500);
        } else if (action == "texts"_L1) {
            texts(window->contentItem(), out);
        } else if (action == "rows"_L1) {
            out << "held " << monitor->held() << " chosen " << monitor->chosen() << " totals " << monitor->totals().join(u" | "_s) << " message " << monitor->message() << '\n';
            const int most = value.isEmpty() ? monitor->rows()->rowCount() : std::min(value.toInt(), monitor->rows()->rowCount());
            for (int row = 0; row < most; ++row) {
                const auto get = [monitor, row](int role) {
                    return monitor->rows()->data(monitor->rows()->index(row), role).toString();
                };
                out << get(RowModel::PidRole) << (get(RowModel::IndentedRole) == "true"_L1 ? "      " : get(RowModel::KindRole) == "0"_L1 ? "" : "   ") << get(RowModel::NameRole) << " (" << get(RowModel::NoteRole) << ')';
                for (int figure = 0; figure < FigureCount; ++figure) {
                    out << " | " << get(RowModel::TextRole + figure);
                }
                out << (get(RowModel::GoneRole) == "true"_L1 ? "  GONE" : "") << '\n';
            }
        } else if (action == "sh"_L1) {
            QProcess process;
            process.start(u"sh"_s, {u"-c"_s, value});
            process.waitForFinished(8000);
            out << "$ " << process.readAll().trimmed() << '\n';
        } else if (action == "load"_L1) {
            const double before = cpuMs();
            QTest::qWait(value.toInt());
            const double used = cpuMs() - before;
            out << "own CPU: " << used << " ms in " << value << " ms = " << used / value.toDouble() * 100 << "% of one core\n";
        }
        out.flush();
    }
    return 0;
}
