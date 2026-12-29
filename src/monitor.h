/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// The processes page: libksysguard's figures for every process, put together into apps, sorted, searched and turned
// into rows; the chosen app with its last minute; the notice when something is heavy; closing and slowing down.
#pragma once

#include "admin.h"
#include "gpuuse.h"
#include "grouping.h"
#include "machine.h"
#include "names.h"
#include "processcontrol.h"
#include "rowmodel.h"
#include "sessions.h"
#include "windows.h"

#include <processcore/process_data_model.h>

#include <QColor>
#include <QDate>
#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QVariant>
#include <QWindow>
#include <qqmlintegration.h>

#include <array>
#include <atomic>
#include <memory>

class Monitor : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(RowModel *rows READ rows CONSTANT)
    Q_PROPERTY(Machine *machine READ machine CONSTANT)
    /** every process in one list, instead of the apps */
    Q_PROPERTY(bool detailed READ detailed WRITE setDetailed NOTIFY viewChanged)
    Q_PROPERTY(QString query READ query WRITE setQuery NOTIFY viewChanged)
    /** a Figure, or -1 for the name */
    Q_PROPERTY(int sortColumn READ sortColumn NOTIFY viewChanged)
    Q_PROPERTY(bool sortAscending READ sortAscending NOTIFY viewChanged)
    /** the pointer is over the list: nothing may move under it */
    Q_PROPERTY(bool held READ held WRITE setHeld NOTIFY viewChanged)
    Q_PROPERTY(QString chosen READ chosen WRITE setChosen NOTIFY chosenChanged)
    /** chosen by who looks, and not the heaviest one that is shown at the start */
    Q_PROPERTY(bool picked READ picked NOTIFY chosenChanged)
    Q_PROPERTY(QVariantMap details READ details NOTIFY chosenChanged)
    Q_PROPERTY(QStringList totals READ totals NOTIFY updated)
    /** for each column whether the system tells it */
    Q_PROPERTY(QVariantList available READ available NOTIFY updated)
    Q_PROPERTY(QVariantMap notice READ notice NOTIFY updated)
    /** who uses most of what the performance page shows */
    Q_PROPERTY(QVariantList top READ top NOTIFY topChanged)
    /** what the machine uses and no app answers for, of the same part: {text, share, why}, or empty */
    Q_PROPERTY(QVariantMap rest READ rest NOTIFY topChanged)
    /** who is connected, this user first: {name, login, me, where, since, picture} */
    Q_PROPERTY(QVariantList people READ people NOTIFY peopleChanged)
    /** how many of them are others; -1 when the system does not tell */
    Q_PROPERTY(int others READ others NOTIFY peopleChanged)
    /** the short commands' part of the processor, "12%", or empty */
    Q_PROPERTY(QString shortCommands READ shortCommands NOTIFY updated)
    /** what the question on the screen is about: {name, count, system, gentle}, empty when there is none (any more) */
    Q_PROPERTY(QVariantMap asked READ asked NOTIFY askedChanged)
    /** what acts on the pieces of the system: "" where it is not installed, or "off", "asking" (for the password), "on" */
    Q_PROPERTY(QString admin READ admin NOTIFY adminChanged)
    /** the question about the cores: {name, cores: [{name, cpus, state 0 none, 1 some, 2 all}]}, or empty */
    Q_PROPERTY(QVariantMap coresAsked READ coresAsked NOTIFY coresAskedChanged)
    /** while it cannot be seen nothing is measured */
    Q_PROPERTY(QWindow *window READ window WRITE setWindow NOTIFY windowChanged)
    /** of its screen, for each of the window's own: also a fraction (the screen itself tells only the next whole one) */
    Q_PROPERTY(double pixels READ pixels NOTIFY pixelsChanged)
    Q_PROPERTY(QString message READ message NOTIFY messageChanged)

public:
    explicit Monitor(QObject *parent = nullptr);
    ~Monitor() override;

    RowModel *rows();
    Machine *machine();
    bool detailed() const;
    void setDetailed(bool detailed);
    QString query() const;
    void setQuery(const QString &query);
    int sortColumn() const;
    bool sortAscending() const;
    bool held() const;
    void setHeld(bool held);
    QString chosen() const;
    bool picked() const;
    void setChosen(const QString &key);
    QVariantMap details() const;
    QStringList totals() const;
    QVariantList available() const;
    QVariantMap notice() const;
    QVariantList top() const;
    QVariantMap rest() const;
    QVariantList people() const;
    int others() const;
    QString shortCommands() const;
    QVariantMap asked() const;
    QVariantMap coresAsked() const;
    QString admin() const;
    QWindow *window() const;
    void setWindow(QWindow *window);
    double pixels() const;
    QString message() const;

    Q_INVOKABLE void sortBy(int column);
    Q_INVOKABLE void toggle(const QString &key);
    /** the app of the notice (it may be over by now, and still be read) */
    Q_INVOKABLE void showNotice(const QString &key);

    // on the chosen app, or process
    Q_INVOKABLE void close();
    /** the processes the question is about are the ones of this moment, whatever happens before the answer */
    Q_INVOKABLE void askForceClose();
    Q_INVOKABLE void forgetForceClose();
    Q_INVOKABLE void forceClose();
    Q_INVOKABLE void setSlow(bool slow);
    Q_INVOKABLE void askCores();
    Q_INVOKABLE void forgetCores();
    /** the numbers of the CPUs it may use from now on */
    Q_INVOKABLE void setCores(const QList<int> &cpus);
    /** asks for the administrator's password, and from then on the pieces of the system can be managed too */
    Q_INVOKABLE void startAdmin();
    Q_INVOKABLE void stopAdmin();
    /** from a process to its app, with the group it is in open */
    Q_INVOKABLE void showApp();
    Q_INVOKABLE void copyPids() const;
    /** its program's file, in the file manager */
    Q_INVOKABLE void showProgram() const;

    /** the processes of this moment, the ones searched for if there is a search, as a table: kept to be saved */
    Q_INVOKABLE void takeList();
    /** the same with a picture, that has no ground of its own */
    Q_INVOKABLE void takePicture(const QVariant &image, const QColor &ground);
    /** what was taken last; "" when it is saved, or why it is not */
    Q_INVOKABLE QString save(const QUrl &file);
    Q_INVOKABLE void showInFolder(const QUrl &file) const;

Q_SIGNALS:
    void viewChanged();
    void chosenChanged();
    void updated();
    void topChanged();
    void messageChanged();
    void peopleChanged();
    void askedChanged();
    void coresAskedChanged();
    void adminChanged();
    void windowChanged();
    void pixelsChanged();
    void reveal(const QString &key);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    struct Figures {
        std::array<double, FigureCount> value{};
        std::array<bool, FigureCount> known{}; // some of it, for an app
        std::array<bool, FigureCount> partial{}; // some of it is not known: there may be more
        // of the graphics card: two processes that keep different engines busy do not add up
        QHash<QByteArray, double> engines{};
        void add(const Figures &other);
    };
    struct Process {
        ProcessFacts facts;
        Figures figures;
        QString key; // "pid:PID:START"
        QString name; // plain
        qint64 ticks = -1; // of processor time, at the last look
        qint64 ownMemory = 0; // not shared with anyone, now
        qint64 pss = -1;
        qint64 ownAtPss = 0;
        int pssAge = 0;
        int age = 0; // updates since it was first seen
        bool readable = false;
        bool told = false; // its disk, network and GPU figures are what they seem
        QString app;
        History cpu;
        History memory;
    };
    struct App {
        QString key;
        Group group = Group::Background;
        AppInfo info;
        QList<qint64> pids;
        Figures figures;
        qint64 startTime = 0;
        qint64 leader = 0; // the process started first
        QList<Unit> units; // the ones started as apps that it has processes in
        QList<Unit> ownUnits; // the ones that nobody else is in
        QString apart; // what tells it from another one of the same name
        History cpu;
        History memory;
        int heavyFor = 0;
        int lightFor = 0;
        qint64 heavySince = 0;
        bool heavyBefore = false; // it was when it was first looked at
        double compilers = 0; // share of the processor of the compilers in it
    };
    struct Item { // something to be sorted
        QString key;
        QString name;
        Figures figures;
    };
    struct Chosen {
        QString key;
        QList<ProcessId> processes;
        bool present = false;
        bool system = false;
        bool byAdmin = false; // a piece of the system, that the helper may act on
        bool mixed = false; // unrelated commands of several sessions: only one at a time can be closed
        QList<Unit> units;
        QList<Unit> ownUnits;
        bool allowed() const
        {
            return present && (!system || byAdmin) && !mixed;
        }
    };

    struct Asked {
        QString key{};
        QString name{};
        QList<ProcessId> processes{};
        QStringList units{}; // paths
        QSet<ProcessId> others{}; // that were there already
        bool system = false;
        bool gentle = false; // asked to end, and not ended at once
    };

    void refresh();
    void readProcesses(double elapsed);
    void measureMemory();
    void addMemory();
    void makeApps();
    void updateNotice();
    void watchClosing();
    void watchAsked();
    void updateRest();
    void updatePeople();
    void setResting(bool resting);
    /** the last minute was not looked at: it starts again, as when the window was opened */
    void startAgain();
    /** rests if nobody can see the window */
    void restUnseen();
    bool raise(const QList<ProcessControl::ThreadNice> &threads);
    /** below it a figure is shown as a dash */
    static double least(int figure);
    void buildRows(bool still = true);
    /** in the list of all the processes, also by its app's name */
    bool found(const Process &p, const QString &query) const;
    QStringList arrange(const QString &scope, QList<Item> items, bool still, const QSet<QString> &alive);
    void fill(Row &row, const Figures &figures) const;
    QString figureText(int figure, const Figures &figures) const;
    bool ready() const;
    bool columnKnown(int figure) const;
    Chosen target() const;
    Chosen targetOf(const QString &key) const;
    /** the processes of a row inside an app: the ones of one kind */
    QList<qint64> kindPids(const QString &key) const;
    void say(const QString &message);
    /** close(), or by force, for a piece of the system: always asked first */
    void askSystem(const Chosen &chosen, bool gentle);
    void endSystem();
    /** limits also the processes that were born while the first ones were being limited */
    void followCores();
    void openGroup(Group group);
    void toldCores(const Asked &asked, const QList<int> &cpus, ProcessControl::Outcome outcome);

    KSysGuard::ProcessDataModel m_source;
    QStringList m_attributes;
    GpuUse m_gpuUse;
    Names m_names;
    Windows m_windows;
    Machine m_machine;
    Sessions m_sessions;
    QVariantList m_people;
    int m_others = -1;
    QDate m_day; // that "since" was said on
    ProcessControl m_control;
    Admin m_admin;
    RowModel m_rows;
    QTimer m_refresh;
    QTimer m_restart;
    bool m_news = false;
    QElapsedTimer m_clock;
    qint64 m_me;
    int m_updates = 0;
    bool m_networkKnown = false;
    bool m_gpuKnown = false;
    bool m_memoryKnown = false;
    bool m_readingMemory = false;
    std::shared_ptr<std::atomic_bool> m_over = std::make_shared<std::atomic_bool>(false);
    QThreadPool m_reader; // one thread
    std::array<QList<double>, FigureCount> m_gaps; // the machine's figure less the sum of the apps', the last ones
    std::array<double, FigureCount> m_rest{}; // their mean, when it is worth a word
    QPointer<QWindow> m_window;
    bool m_resting = false;
    qint64 m_restingSince = 0;
    double m_suspended = Proc::suspended();

    QHash<qint64, Process> m_processes;
    QHash<QString, App> m_apps;
    QHash<QString, Row> m_lastRows;
    QHash<QString, QStringList> m_order;
    QHash<QString, qint64> m_goneSince; // while the list is held
    QSet<QString> m_open;

    bool m_detailed = false;
    QString m_query;
    int m_sortColumn = Cpu;
    bool m_sortAscending = false;
    bool m_held = false;
    QString m_chosen;
    bool m_picked = false;
    int m_waitedForOpen = 0;
    QVariantMap m_notice;
    QString m_message;

    QList<ProcessId> m_closing;
    QString m_closingName;
    qint64 m_closingSince = 0;
    bool m_closingWindow = false;
    bool m_closingForced = false;
    QStringList m_closingUnits; // of what was forced, by path
    Asked m_asked;
    Asked m_coresAsked;
    struct Limited {
        Asked asked{};
        QList<int> cpus{};
        int looks = 0; // left
    };
    Limited m_limited;
    bool m_slowing = false; // systemd has not answered yet
    QElapsedTimer m_uptime;
    QByteArray m_taken;
};
