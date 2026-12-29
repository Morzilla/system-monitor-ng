/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// sysmondrive OUTDIR WxH ACTION…: the program's window, driven with real mouse and key events. Only for a hidden
// compositor: see hidden.sh.
//   rclick:TEXT (the first of that name, in the list)  click:TEXT  dclick:TEXT  hover:TEXT  wheel:TEXT (down to the end of what is there)  away  key:NAME  type:TEXT  wait:MS  size:WxH  part:ID (of the performance page)  shot:NAME  save:FILE.csv|png  texts  check (texts that lie on each other or come out of their card)  boxes  rows[:MOST]  sh:COMMAND  load:MS (own CPU)  flow:MS (how the large graph moves)  minute (how many values the graphs have)  minimize  restore
#include "admin.h"
#include "monitor.h"
#include "procinfo.h"

#include <KLocalizedQmlContext>

#include <QApplication>
#include <QEventLoop>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QtPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTest>
#include <QTextStream>
#include <QTimer>

#include <private/qquickitem_p.h>
#include <qpa/qwindowsysteminterface.h>

#include <cmath>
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

// a text as it is painted, in the window, and what it has to stay in
struct Painted {
    QString text;
    QRectF at;
    QRectF frame; // the nearest box with a visible ground or edge
    QQuickItem *layer; // the popup it is in, if any
};

void painted(QQuickItem *item, QRectF seen, QRectF frame, QQuickItem *layer, QList<Painted> &found)
{
    // (culled: a row the list keeps to use again)
    if (!item->isVisible() || item->opacity() == 0 || QQuickItemPrivate::get(item)->culled) {
        return;
    }
    const QRectF here = item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
    if (item->clip()) {
        seen &= here;
    }
    if (item->inherits("QQuickOverlay")) {
        layer = item;
    } else if (layer && layer->inherits("QQuickOverlay")) {
        layer = item;
    }
    const QString text = item->property("text").toString();
    if (item->inherits("QQuickText") && !text.isEmpty()) {
        const qreal width = item->property("contentWidth").toReal();
        const qreal height = item->property("contentHeight").toReal();
        const int across = item->property("effectiveHorizontalAlignment").toInt();
        const int down = item->property("verticalAlignment").toInt();
        const qreal x = across & Qt::AlignRight ? item->width() - width : across & Qt::AlignHCenter ? (item->width() - width) / 2 : 0;
        const qreal y = down & Qt::AlignBottom ? item->height() - height : down & Qt::AlignVCenter ? (item->height() - height) / 2 : 0;
        const QRectF at = item->mapRectToScene(QRectF(x, y, width, height)) & seen;
        if (at.width() > 4 && at.height() > 4) {
            found.append({text, at, frame, layer});
        }
    }
    // (a control's ground is a child of it beside the text: the control itself is the box then)
    auto *ground = item->property("background").value<QQuickItem *>();
    if ((ground && ground->isVisible()) || (item->inherits("QQuickRectangle") && item->height() > 20)) {
        frame = here;
    }
    const auto children = item->childItems();
    for (QQuickItem *child : children) {
        painted(child, seen, frame, layer, found);
    }
}

int check(QQuickWindow *window, QTextStream &out)
{
    QList<Painted> all;
    const QRectF whole(0, 0, window->width(), window->height());
    painted(window->contentItem(), QRectF(-1e4, -1e4, 2e4, 2e4), whole, nullptr, all);
    int wrong = 0;
    const auto say = [&out, &wrong](const Painted &one, const QString &what) {
        ++wrong;
        out << "  WRONG \"" << one.text.left(60) << "\" [" << int(one.at.x()) << ',' << int(one.at.y()) << ' ' << int(one.at.width()) << 'x' << int(one.at.height()) << "] " << what << '\n';
    };
    for (qsizetype i = 0; i < all.size(); ++i) {
        const Painted &one = all[i];
        const QRectF over = one.at - QMarginsF(1.5, 1.5, 1.5, 1.5);
        if (!one.frame.contains(over)) {
            say(one, u"comes out of its box %1,%2 %3x%4"_s.arg(int(one.frame.x())).arg(int(one.frame.y())).arg(int(one.frame.width())).arg(int(one.frame.height())));
        }
        if (!whole.contains(over)) {
            say(one, u"comes out of the window"_s);
        }
        for (qsizetype j = i + 1; j < all.size(); ++j) {
            const QRectF both = one.at & all[j].at;
            if (one.layer == all[j].layer && both.width() > 2 && both.height() > 2) {
                say(one, u"lies on \"%1\" by %2x%3"_s.arg(all[j].text.left(60)).arg(int(both.width())).arg(int(both.height())));
            }
        }
    }
    return wrong;
}

// where everything is, to compare two versions
void boxes(QQuickItem *item, QTextStream &out)
{
    if (!item->isVisible() || QQuickItemPrivate::get(item)->culled) {
        return;
    }
    const QRectF at = item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
    const QString kind = QString::fromLatin1(item->metaObject()->className()).section(u"_QML"_s, 0, 0);
    out << "  box " << kind << ' ' << at.x() << ',' << at.y() << ' ' << at.width() << 'x' << at.height() << ' ' << item->property("text").toString().simplified().left(40) << '\n';
    const auto children = item->childItems();
    for (QQuickItem *child : children) {
        boxes(child, out);
    }
}

// (QTest::qWait looks a hundred times a second whether it is over)
void rest(int ms)
{
    QEventLoop loop;
    QTimer::singleShot(ms, Qt::PreciseTimer, &loop, &QEventLoop::quit);
    loop.exec();
}

// How the large graph moves: the pictures of the window, the steps in them, and the ones that are not a whole pixel or
// change the place of a line among the pixels.
void flow(QQuickWindow *window, double pixels, int ms, QTextStream &out)
{
    auto *graph = window->findChild<QQuickItem *>(u"wholeGraph"_s);
    int frames = 0;
    int steps = 0;
    int jumps = 0;
    int uneven = 0;
    double before = -1;
    const auto counted = QObject::connect(window, &QQuickWindow::afterAnimating, window, [&] {
        ++frames;
        const double step = graph->property("step").toDouble();
        const double at = (step * graph->property("came").toInt() - graph->property("shift").toDouble()) * pixels;
        const double moved = at - before;
        uneven += std::abs(at - std::round(at)) > 0.01 ? 1 : 0;
        if (before >= 0 && std::abs(moved) > 0.01) {
            ++steps;
            jumps += moved < 0 || moved > graph->property("stride").toDouble() * pixels * 1.5 ? 1 : 0;
        }
        before = at;
    });
    rest(ms);
    QObject::disconnect(counted);
    out << "flow: " << frames * 1000.0 / ms << " pictures a second, " << steps * 1000.0 / ms << " steps of " << graph->property("stride").toDouble() * pixels << " pixels (" << graph->property("step").toDouble() * pixels
        << " for each value, " << pixels << " for each of the window's), " << jumps << " longer or backwards, " << uneven << " not whole\n";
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
        if (action == "click"_L1 || action == "hover"_L1 || action == "dclick"_L1 || action == "rclick"_L1 || action == "wheel"_L1) {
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
            } else if (action == "wheel"_L1) {
                for (int turn = 0; turn < 30; ++turn) {
                    QTest::wheelEvent(window, at, {0, -120});
                    QTest::qWait(10);
                }
            } else if (action == "rclick"_L1) {
                QTest::mouseClick(window, Qt::RightButton, {}, at);
            } else if (action == "dclick"_L1) {
                QTest::mouseDClick(window, Qt::LeftButton, {}, at);
            }
            QTest::qWait(400);
            out << action << ' ' << value << " at " << at.x() << ',' << at.y() << '\n';
        } else if (action == "size"_L1) {
            window->resize(value.section(u'x', 0, 0).toInt(), value.section(u'x', 1).toInt());
            QTest::qWait(500);
        } else if (action == "part"_L1) {
            auto *page = window->findChild<QQuickItem *>(u"performancePage"_s);
            page->property("machine").value<QObject *>()->setProperty("chosen", value);
            QTest::qWait(700);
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
            rest(value.toInt());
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
        } else if (action == "boxes"_L1) {
            out << "boxes " << value << '\n';
            boxes(window->contentItem(), out);
        } else if (action == "check"_L1) {
            window->grabWindow(); // (what has just come gets its place)
            out << "check " << value << ": " << check(window, out) << " wrong at " << window->width() << 'x' << window->height() << '\n';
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
        } else if (action == "minute"_L1) {
            const auto *machine = monitor->machine();
            const auto size = [](const QVariant &values) {
                return values.value<QList<double>>().size();
            };
            out << "minute: " << size(machine->current().value(u"values"_s)) << " values of " << machine->length() << " in the large graph, span " << machine->span() << "; " << size(monitor->details().value(u"cpuValues"_s))
                << " in the panel's\n";
        } else if (action == "flow"_L1) {
            flow(window, monitor->pixels(), value.toInt(), out);
        } else if (action == "load"_L1) {
            const double before = cpuMs();
            rest(value.toInt());
            const double used = cpuMs() - before;
            out << "own CPU: " << used << " ms in " << value << " ms = " << used / value.toDouble() * 100 << "% of one core\n";
        }
        out.flush();
    }
    return 0;
}
