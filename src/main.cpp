/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include <KAboutData>
#include <KDBusService>
#include <KConfigGroup>
#include <KLocalizedQmlContext>
#include <KSharedConfig>
#include <KWindowConfig>
#include <KWindowSystem>

#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QtPlugin>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>

#include "names.h"
#include "windowplace.h"

using namespace Qt::StringLiterals;

// (the pages are a static module: without this the linker leaves its types out)
Q_IMPORT_PLUGIN(org_ng_systemmonitorPlugin)

int main(int argc, char **argv)
{
    // (a QApplication and not a QGuiApplication: the desktop's Qt Quick style draws with the widgets' one)
    WindowPlace place(u"ng-system-monitor"_s, argc, argv);
    QApplication app(argc, argv);

    KAboutData about(u"ng-system-monitor"_s,
                     t("System Monitor NG", "Monitor di sistema NG"),
                     QStringLiteral(SYSMON_VERSION),
                     t("See what is using the computer", "Vedi cosa sta usando il computer"),
                     KAboutLicense::GPL_V2,
                     u"© 2026 Morzilla"_s);
    about.setOrganizationDomain("ng.org");
    about.setDesktopFileName(u"org.ng.systemmonitor"_s);
    KAboutData::setApplicationData(about);
    QApplication::setWindowIcon(QIcon::fromTheme(u"utilities-system-monitor"_s));

    QCommandLineParser parser;
    about.setupCommandLine(&parser);
    parser.process(app);
    about.processCommandLine(&parser);

    // (the desktop, or the file QT_QUICK_CONTROLS_CONF names, as Breeze NG's Aurora does, may have chosen one already)
    if (const QString chosen = QQuickStyle::name(); chosen.isEmpty() || (chosen == "Fusion"_L1 && qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))) {
        QQuickStyle::setStyle(u"org.kde.desktop"_s);
    }

    // one window: started again, it comes to the front
    KDBusService service(KDBusService::Unique);

    QQmlApplicationEngine engine;
    KLocalization::setupLocalizedContext(&engine);
    engine.loadFromModule("org.ng.systemmonitor", "Main");
    if (engine.rootObjects().isEmpty()) {
        return 1;
    }
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
    // Its size, and where it was: the place is the compositor's to keep under Wayland, and ours elsewhere.
    KConfigGroup group = KSharedConfig::openStateConfig()->group(u"MainWindow"_s);
    window->create();
    place.restore(window);
    KWindowConfig::restoreWindowSize(window, group);
    KWindowConfig::restoreWindowPosition(window, group);
    QTimer later;
    later.setSingleShot(true);
    later.setInterval(400);
    const auto save = [window, &group] {
        KWindowConfig::saveWindowSize(window, group);
        KWindowConfig::saveWindowPosition(window, group);
    };
    QObject::connect(&later, &QTimer::timeout, window, save);
    QObject::connect(&app, &QCoreApplication::aboutToQuit, window, save);
    for (const auto change : {&QWindow::widthChanged, &QWindow::heightChanged, &QWindow::xChanged, &QWindow::yChanged}) {
        QObject::connect(window, change, &later, qOverload<>(&QTimer::start));
    }
    QObject::connect(window, &QWindow::windowStateChanged, &later, qOverload<>(&QTimer::start));
    if (window->windowState() == Qt::WindowMaximized) {
        window->showMaximized();
    } else {
        window->show();
    }

    QObject::connect(&service, &KDBusService::activateRequested, window, [window] {
        KWindowSystem::updateStartupId(window);
        window->show();
        KWindowSystem::activateWindow(window);
    });
    return QApplication::exec();
}
