// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "MainWindow.h"
#include "AboutPage.h"
#include "AlertSettings.h"
#include "GroupingSettings.h"
#include "Async.h"
#include "CameraList.h"
#include "Care.h"
#include "CameraWindow.h"
#include "KeepAwake.h"
#include "Find.h"
#include "Volumes.h"
#include "CutPage.h"
#include "EditorStart.h"
#include "Autostart.h"
#include "EventPictures.h"
#include "EventStore.h"
#include "CutSave.h"
#include "Diagnostics.h"
#include "DoorWatch.h"
#include "EventsPage.h"
#include "Help.h"
#include "LayoutEditor.h"
#include "LiveLine.h"
#include "LiveView.h"
#include "MpvWidget.h"
#include "PinLock.h"
#include "PlaybackView.h"
#include "RecentAlerts.h"
#include "RecorderPage.h"
#include "SaveDialog.h"
#include "SettingsPage.h"
#include "Sidebar.h"
#include "Talker.h"
#include "Theme.h"
#include "Timeline.h"
#include "Filmstrip.h"

#include <atomic>
#include <map>
#include <QFileInfo>
#include <QDir>
#ifndef Q_OS_WIN
#include <QDBusConnection>
#include <QDBusArgument>
#include <QDBusMetaType>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#endif
#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QImage>
#include <QListWidget>
#include <QMutex>
#include <QActionGroup>
#include <QApplication>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QStackedWidget>
#include <QCloseEvent>
#include <QSystemTrayIcon>
#include <QScreen>
#include <QScrollArea>
#include <QThread>
#include <QStyleHints>
#include <QTimer>
#include <QToolButton>
#include <QUrl>

#ifndef Q_OS_WIN
// A picture in the form the desktop's notifications take: "(iiibiiay)".
struct NoticePicture {
    QImage image; // RGB888
};
Q_DECLARE_METATYPE(NoticePicture)
static QDBusArgument &operator<<(QDBusArgument &a, const NoticePicture &p)
{
    a.beginStructure();
    a << p.image.width() << p.image.height() << int(p.image.bytesPerLine()) << false << 8 << 3
      << QByteArray(reinterpret_cast<const char *>(p.image.constBits()), p.image.sizeInBytes());
    a.endStructure();
    return a;
}
static const QDBusArgument &operator>>(const QDBusArgument &a, NoticePicture &) { return a; } // never comes back
#endif

// The place for passwords by the name people know it under.
static QString inKeyring([[maybe_unused]] const QString &desktop, [[maybe_unused]] const QString &windows)
{
#ifdef Q_OS_WIN
    return windows;
#else
    return desktop;
#endif
}

static constexpr int kGap = 14; // around a page

static QPushButton *navButton(const QString &text, const QString &icon, const QString &tip, const QString &keys)
{
    auto *b = new QPushButton(text);
    b->setIcon(theme::icon(icon, b));
    b->setIconSize({18, 18});
    b->setToolTip(QStringLiteral("%1 (%2)").arg(tip, keys));
    b->setCheckable(true);
    b->setProperty("nav", true);
    b->setFocusPolicy(Qt::TabFocus);
    return b;
}

// Both sidebars can be open in it, but the window may be made too narrow for that: then one of them gives way.
class Middle : public QWidget
{
public:
    std::function<int()> spare;
    QSize minimumSizeHint() const override { return QWidget::minimumSizeHint() - QSize(spare ? spare() : 0, 0); }
};

// Presses a button of the sidebar, which has to work while the sidebar is hidden, too.
static void pressWith(QWidget *window, QAbstractButton *b, const QString &keys)
{
    auto *a = new QAction(window);
    a->setShortcut(QKeySequence(keys));
    QObject::connect(a, &QAction::triggered, b, [b] {
        if (!b->isHidden()) // the button itself, not what it is in
            b->click();
    });
    window->addAction(a);
}

MainWindow::MainWindow()
{
#ifndef Q_OS_WIN
    qDBusRegisterMetaType<NoticePicture>();
#endif
    setWindowTitle(tr("ReoStation"));
    resize(1440, 880);
    m_settings = Settings::load();
    logbook::names(m_settings.clipFolder);
    Settings::unsaved = [w = QPointer<MainWindow>(this)](const QString &file) {
        if (w) // not in the middle of whatever is saving
            QTimer::singleShot(0, w, [w, file] { w->note(tr("Couldn't save your settings to %1. Check your free disk space and folder permissions.").arg(file)); });
    };
    Volumes::all().restore(m_settings.ownVolume, m_settings.volumes);
    auto *keepVolumes = new QTimer(this); // not at every step of the slider
    keepVolumes->setSingleShot(true);
    keepVolumes->setInterval(700);
    connect(keepVolumes, &QTimer::timeout, this, [this] { m_settings.save(); });
    connect(&Volumes::all(), &Volumes::changed, this, [this, keepVolumes] {
        m_settings.ownVolume = Volumes::all().on();
        m_settings.volumes = Volumes::all().saved();
        keepVolumes->start();
    });
    m_live = new LiveView;
    m_playback = new PlaybackView;
    m_recorder = new RecorderPage;
    m_pages = new QStackedWidget;
    m_pages->setFocusPolicy(Qt::ClickFocus);
    m_pages->addWidget(m_live);
    m_pages->addWidget(m_playback);
    m_pages->addWidget(m_recorder);
    m_cut = new CutPage;
    m_pages->addWidget(m_cut);
    m_editorStart = new EditorStart;
    m_pages->addWidget(m_editorStart);
    connect(m_editorStart, &EditorStart::recordingsWanted, this, [this] { showPlayback(-1); });
    connect(m_editorStart, &EditorStart::resumeWanted, this, &MainWindow::resumeCut);
    m_events = new EventsPage;
    m_pages->addWidget(m_events);

    m_liveButton = navButton(tr("Live"), QStringLiteral("live"), tr("Watch your cameras live"), QStringLiteral("Ctrl+1"));
    m_playbackButton = navButton(tr("Recordings"), QStringLiteral("recordings"), tr("Watch recordings and save clips"), QStringLiteral("Ctrl+2"));
    connect(m_liveButton, &QPushButton::clicked, this, &MainWindow::showLive);
    connect(m_playbackButton, &QPushButton::clicked, this, [this] {
        const int open = m_live->maximised();
        showPlayback(open >= 0 && m_pages->currentWidget() == m_live ? open : -1);
    });

    m_cutButton = navButton(tr("Video editor"), QStringLiteral("cut"), tr("Trim, remove parts and switch between cameras"), QStringLiteral("Ctrl+4"));
    connect(m_cutButton, &QPushButton::clicked, this, &MainWindow::showCut);
    connect(m_cut, &CutPage::openChanged, this, &MainWindow::updateList);
    connect(m_cut, &CutPage::message, this, [this](const QString &t) { note(t); });
    connect(m_cut, &CutPage::saveRequested, this, [this](bool asMovie) {
        m_cut->setPlaying(false);
        auto *d = new CutSave(m_cut->plan(), asMovie, m_settings.clipFolder, this);
        d->setAttribute(Qt::WA_DeleteOnClose);
        connect(d, &CutSave::saved, this, [this](const QString &dir) {
            note(tr("Saved to %1").arg(dir), tr("Open folder"), [dir] { QDesktopServices::openUrl(QUrl::fromLocalFile(dir)); });
        });
        d->open();
    });
    m_eventsButton = navButton(tr("Events"), QStringLiteral("events"), tr("Browse detections with pictures"), QStringLiteral("Ctrl+5"));
    connect(m_eventsButton, &QPushButton::clicked, this, &MainWindow::showEvents);
    connect(m_events, &EventsPage::message, this, [this](const QString &t) { note(t); });
    connect(m_events, &EventsPage::saveRequested, this, &MainWindow::openSave);
    connect(m_events, &EventsPage::cameraChanged, this, &MainWindow::updateList);
    connect(m_events, &EventsPage::chosenByHand, this, [this](const QSet<int> &some) {
        m_settings.eventCameras = some;
        m_settings.save();
    });
    connect(m_events, &EventsPage::arranged, this, [this](bool on, EventList::Shape shape) {
        m_settings.eventsByCamera = on;
        m_settings.eventsShape = int(shape);
        m_settings.save();
    });
    connect(m_events, &EventsPage::ordered, this, [this](const QList<int> &cameras) {
        m_settings.eventsOrder = cameras;
        m_settings.save();
    });
    connect(m_events, &EventsPage::groupWanted, this, &MainWindow::saveGroup);
    connect(m_events, &EventsPage::groupsWanted, this, &MainWindow::editGroups);
    connect(m_playback, &PlaybackView::groupWanted, this, &MainWindow::saveGroup);
    connect(m_playback, &PlaybackView::groupsWanted, this, &MainWindow::editGroups);
    connect(m_live, &LiveView::groupsWanted, this, &MainWindow::editGroups);
    connect(m_events, &EventsPage::openRequested, this, [this](int ch, const QDateTime &at, const QDateTime &from, const QDateTime &to) {
        showPlayback(ch);
        m_playback->goTo(at);
        m_playback->selectRange(from, to);
    });
    connect(m_playback, &PlaybackView::cutRequested, this, &MainWindow::openCut);

    m_list = new CameraList;
    connect(m_list, &CameraList::clicked, this, [this](int ch) {
        if (m_pages->currentWidget() == m_playback) {
            m_playback->showCameras({ch});
        } else if (m_pages->currentWidget() == m_events) {
            const int first = devices::firstLens(ch);
            m_events->setCamera(m_events->chosen() == QSet<int>{first} ? -1 : first);
            m_settings.eventCameras = m_events->chosen();
            m_settings.save();
        } else {
            if (m_pages->currentWidget() != m_live)
                showLive();
            m_live->maximise(m_live->maximised() == ch ? -1 : ch);
        }
        updateList();
    });
    connect(m_list, &CameraList::toggled, this, [this](int ch) {
        if (m_pages->currentWidget() == m_events) {
            m_events->toggleCamera(devices::firstLens(ch));
            return;
        }
        m_playback->toggleCamera(ch);
    });
    connect(m_live, &LiveView::maximisedChanged, this, &MainWindow::updateList);
    auto *scroll = new QScrollArea;
    scroll->setWidget(m_list);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->viewport()->setAutoFillBackground(false);

    m_cardBox = new QVBoxLayout;
    m_cardBox->setContentsMargins(0, 0, 0, 0);
    m_cardBox->setSpacing(6);
    m_cards << new RecorderCard(-1, false); // until there is a real one
    m_cardBox->addWidget(m_cards.first());
    connect(m_cards.first(), &QPushButton::clicked, this, [this] { showRecorder(); });
    connect(m_recorder, &RecorderPage::infoChanged, this, [this] {
        for (const Disk &d : m_recorder->info().disks)
            if (!d.ok)
                note(tr("The recorder isn't using disk %1").arg(d.number));
        clockSeen(m_recorder->number(), m_recorder->info().ahead);
    });

    m_setupButton = new QToolButton;
    m_setupButton->setIcon(theme::icon(QStringLiteral("settings"), m_setupButton));
    m_setupButton->setText(tr("Settings"));
    m_setupButton->setToolTip(tr("Settings for ReoStation, your recorder and your cameras (Ctrl+,)"));
    m_setupButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_setupButton->setCheckable(true);
    m_setupButton->setIconSize({18, 18});
    m_setupButton->setFocusPolicy(Qt::TabFocus);
    connect(m_setupButton, &QToolButton::clicked, this, &MainWindow::showSettings);
    m_about = new AboutPage;
    m_pages->addWidget(m_about);
    m_helpPage = new HelpPage;
    m_pages->addWidget(m_helpPage);
    connect(m_about, &AboutPage::reportRequested, this, &MainWindow::report);
    connect(m_about, &AboutPage::settingsRequested, this, [this] {
        showSettings();
        if (m_pages->currentWidget() == m_setup)
            m_setup->open(SettingsPage::Program);
    });
    m_about->setDaily(m_settings.checkUpdates);
    m_updateTimer = new QTimer(this);
    m_updateTimer->setInterval(3600 * 1000);
    connect(m_updateTimer, &QTimer::timeout, this, &MainWindow::lookForUpdate);
    m_updateTimer->start();
    QTimer::singleShot(30000, this, &MainWindow::lookForUpdate); // the cameras go first
    m_aboutButton = new QToolButton;
    m_aboutButton->setIcon(theme::icon(QStringLiteral("about"), m_aboutButton));
    m_aboutButton->setToolTip(tr("About ReoStation"));
    m_aboutButton->setAccessibleName(m_aboutButton->toolTip());
    m_aboutButton->setCheckable(true);
    m_aboutButton->setIconSize({18, 18});
    m_aboutButton->setFocusPolicy(Qt::TabFocus);
    connect(m_aboutButton, &QToolButton::clicked, this, &MainWindow::showAbout);
    m_helpButton = new QToolButton;
    m_helpButton->setObjectName(QStringLiteral("helpButton"));
    m_helpButton->setIcon(theme::icon(QStringLiteral("help"), m_helpButton));
    m_helpButton->setToolTip(tr("Help with this screen (F1)"));
    m_helpButton->setAccessibleName(m_helpButton->toolTip());
    m_helpButton->setCheckable(true);
    m_helpButton->setIconSize({18, 18});
    m_helpButton->setFocusPolicy(Qt::TabFocus);
    connect(m_helpButton, &QToolButton::clicked, this, &MainWindow::setHelp);
    m_look = new QAction(tr("Theme"), this);
    auto *themes = new QMenu(this);
    auto *group = new QActionGroup(this);
    const std::pair<QString, QString> modes[] = {{QStringLiteral("system"), tr("Match system")}, {QStringLiteral("light"), tr("Light")}, {QStringLiteral("dark"), tr("Dark")}};
    for (const auto &[key, text] : modes) {
        auto *a = themes->addAction(theme::icon(key), text, this, [this, key] {
            setTheme(key);
            m_settings.save();
        });
        a->setCheckable(true);
        a->setData(key);
        group->addAction(a);
    }
    m_look->setMenu(themes);
    m_look->setObjectName(QStringLiteral("look"));
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, &MainWindow::showLook, Qt::QueuedConnection); // once the theme has changed

    auto *side = new QWidget;
    side->setObjectName(QStringLiteral("sidebar"));
    auto *box = new QVBoxLayout(side);
    box->setContentsMargins(12, 14, 12, 12);
    box->setSpacing(4);
    auto *head = new QHBoxLayout;
    head->setContentsMargins(0, 0, 0, 8);
    auto *brand = new QHBoxLayout;
    brand->setContentsMargins(6, 0, 0, 0);
    brand->setSpacing(9);
    auto *logo = new QLabel;
    logo->setPixmap(QIcon(QStringLiteral(":/packaging/icon-64.png")).pixmap(QSize(24, 24), devicePixelRatioF()));
    brand->addWidget(logo);
    auto *name = new QLabel(tr("ReoStation"));
    name->setObjectName(QStringLiteral("title"));
    brand->addWidget(name, 1);
    head->addLayout(brand, 1);
    box->addLayout(head);
    box->addWidget(m_liveButton);
    box->addWidget(m_playbackButton);
    box->addWidget(m_eventsButton);
    box->addWidget(m_cutButton);
    auto *section = m_section = new QLabel(tr("Cameras"));
    section->setObjectName(QStringLiteral("section"));
    section->setContentsMargins(10, 12, 0, 2);
    box->addWidget(section);
    box->addWidget(scroll, 1);
    box->addLayout(m_cardBox);
    auto *foot = new QHBoxLayout;
    foot->setContentsMargins(0, 4, 0, 0);
    foot->addWidget(m_setupButton);
    foot->addStretch();
    foot->addWidget(m_helpButton);
    foot->addWidget(m_aboutButton);
    box->addLayout(foot);

    auto *middle = new Middle;
    middle->setObjectName(QStringLiteral("page"));
    middle->setAttribute(Qt::WA_StyledBackground);
    auto *all = new QHBoxLayout(middle);
    all->setContentsMargins(0, 0, 0, 0);
    all->setSpacing(0);
    all->addWidget(side);
    auto *content = new QVBoxLayout;
    content->setContentsMargins(kGap, kGap, kGap, kGap);
    content->addWidget(m_pages);
    all->addLayout(content, 1);
    setCentralWidget(middle);

    m_help = new HelpPanel(middle);
    m_help->hide();
    connect(m_help, &HelpPanel::closed, this, [this] { setHelp(false); });
    connect(m_help, &HelpPanel::allRequested, this, &MainWindow::showHelp);
    m_helpTimer = new QTimer(this); // pages change in many ways, and looking is simpler than being told of each
    m_helpTimer->setInterval(300);
    connect(m_helpTimer, &QTimer::timeout, this, [this] {
        if (const QString t = helpTopic(); t != m_helpFor) {
            m_helpFor = t;
            m_help->showTopic(t);
        }
        placeHelp();
    });

    m_toast = new QWidget(middle);
    m_toast->setObjectName(QStringLiteral("toast"));
    m_toast->setAttribute(Qt::WA_StyledBackground);
    auto *toast = new QHBoxLayout(m_toast);
    toast->setContentsMargins(16, 8, 10, 8);
    m_toastText = new QLabel;
    m_toastText->setTextFormat(Qt::PlainText);
    m_toastAction = new QPushButton;
    m_toastAction->setFocusPolicy(Qt::TabFocus);
    connect(m_toastAction, &QPushButton::clicked, this, [this] {
        m_toast->hide();
        if (m_toastRun)
            m_toastRun();
    });
    toast->addWidget(m_toastText);
    toast->addWidget(m_toastAction);
    m_toast->hide();
    m_toastTimer = new QTimer(this);
    m_toastTimer->setSingleShot(true);
    connect(m_toastTimer, &QTimer::timeout, m_toast, &QWidget::hide);

    m_awake = new KeepAwake(this);
    m_awake->watch(this);
    auto *full = new QAction(this);
    full->setShortcuts({QKeySequence(Qt::Key_F11), QKeySequence(Qt::Key_F)});
    connect(full, &QAction::triggered, this, [this] { setFull(!m_full); });
    connect(m_live, &LiveView::fullScreenRequested, this, [this] { setFull(true); });
    connect(m_playback, &PlaybackView::fullScreenRequested, this, [this] { setFull(true); });
    m_content = content;
    m_nav = m_kept = new Sidebar(side, head, tr("Show the sidebar (Ctrl+B)"), tr("Hide the sidebar (Ctrl+B)"), middle);
    connect(m_nav, &Sidebar::wanted, this, [this](bool on) {
        setSidebar(on);
        m_settings.save();
    });
    middle->spare = [this] {
        const int help = m_helpRoom ? m_helpRoom - qMax(0, m_pages->minimumSizeHint().width() - m_pages->minimumWidth()) : 0; // but no less than without it
        return (m_alerts ? std::min(m_nav->width(), m_alerts->width()) : 0) + qMax(0, help);
    };
    middle->installEventFilter(this);
    m_leaveFull = new QPushButton(tr("Exit full screen"), middle);
    m_leaveFull->setIcon(theme::icon(QStringLiteral("full"), m_leaveFull));
    m_leaveFull->setToolTip(tr("Esc or F"));
    m_leaveFull->setFocusPolicy(Qt::NoFocus);
    m_leaveFull->hide();
    connect(m_leaveFull, &QPushButton::clicked, this, [this] { setFull(false); });
    // The button and the pointer go away while the mouse rests. Looking at the pointer now and
    // then is simpler than having every picture report its movements.
    m_mouseTimer = new QTimer(this);
    m_mouseTimer->setInterval(150);
    connect(m_mouseTimer, &QTimer::timeout, this, [this] {
        const QPoint at = QCursor::pos();
        if (at != m_mouse) {
            m_mouse = at;
            m_still = 0;
            setIdle(false);
        } else if (++m_still == 17 && !m_leaveFull->underMouse() && !m_nav->underMouse() && !m_alerts->underMouse() && inFront()) {
            setIdle(true);
        }
    });
    addAction(full);
    auto *help = new QAction(this);
    help->setShortcut(QKeySequence(Qt::Key_F1));
    connect(help, &QAction::triggered, this, [this] { setHelp(m_help->isHidden()); });
    addAction(help);
    auto *bar = new QAction(this);
    bar->setShortcut(QKeySequence(QStringLiteral("Ctrl+B")));
    connect(bar, &QAction::triggered, this, [this] {
        setSidebar(!m_nav->open());
        m_settings.save();
    });
    addAction(bar);
    auto *leave = new QAction(this);
    leave->setShortcut(QKeySequence(QStringLiteral("Ctrl+Q")));
    connect(leave, &QAction::triggered, this, &MainWindow::quit);
    addAction(leave);
    pressWith(this, m_liveButton, QStringLiteral("Ctrl+1"));
    pressWith(this, m_playbackButton, QStringLiteral("Ctrl+2"));
    auto *details = new QAction(this);
    details->setShortcut(QKeySequence(QStringLiteral("Ctrl+3")));
    connect(details, &QAction::triggered, this, [this] { showRecorder(); });
    addAction(details);
    pressWith(this, m_cutButton, QStringLiteral("Ctrl+4"));
    pressWith(this, m_eventsButton, QStringLiteral("Ctrl+5"));
    pressWith(this, m_setupButton, QStringLiteral("Ctrl+,"));
    auto *back = new QAction(this);
    back->setShortcut(Qt::Key_Escape);
    connect(back, &QAction::triggered, this, [this] {
        if (!m_help->isHidden())
            return setHelp(false);
        if (m_pages->currentWidget() == m_playback && m_playback->escape())
            return;
        if (m_pages->currentWidget() == m_live && m_live->escape())
            return;
        if (m_pages->currentWidget() == m_events && m_events->escape())
            return;
        if (m_full)
            setFull(false);
    });
    addAction(back);
    connect(m_playback, &PlaybackView::saveRequested, this, &MainWindow::openSave);
    connect(m_playback, &PlaybackView::channelsChanged, this, &MainWindow::updateList);
    connect(m_playback, &PlaybackView::boxesChanged, this, &MainWindow::setBoxes);
    connect(m_live, &LiveView::boxesChanged, this, &MainWindow::setBoxes);
    connect(m_live, &LiveView::message, this, [this](const QString &t) { note(t); });
    connect(m_playback, &PlaybackView::message, this, [this](const QString &t) { note(t); });
    connect(m_recorder, &RecorderPage::message, this, [this](const QString &t) { note(t); });
    m_names = new QAction(tr("Camera names"), this);
    m_names->setShortcut(Qt::Key_T);
    m_names->setCheckable(true);
    connect(m_names, &QAction::triggered, this, [this](bool on) {
        setNames(on);
        m_settings.save();
    });
    addAction(m_names);
    m_clock = new QAction(tr("Date and time"), this);
    m_clock->setShortcut(Qt::Key_D);
    m_clock->setCheckable(true);
    connect(m_clock, &QAction::triggered, this, [this](bool on) {
        setClock(on);
        m_settings.save();
    });
    addAction(m_clock);
    m_labels = new QAction(theme::icon(QStringLiteral("names")), tr("Video labels"), this);
    m_labels->setToolTip(tr("Names (T), date and time (D)"));
    m_labels->setCheckable(true); // lit while any of them is on
    auto *labels = new QMenu(this);
    labels->addAction(m_names);
    labels->addAction(m_clock);
    labels->addSeparator();
    m_camerasWrite = labels->addAction(QString());
    m_camerasWrite->setEnabled(false);
    labels->addAction(tr("Edit permanent camera labels…"), this, [this] {
        const int open = m_pages->currentWidget() == m_live ? m_live->maximised() : m_playback->channels().size() == 1 ? m_playback->channels().first() : -1;
        showSettings();
        if (m_pages->currentWidget() == m_setup && !m_cams.isEmpty())
            m_setup->open(devices::firstLens(open >= 0 ? open : m_cams.first().channel));
    });
    m_labels->setMenu(labels);
    auto *picture = new QAction(theme::icon(QStringLiteral("camera")), tr("Save snapshot"), this);
    picture->setObjectName(QStringLiteral("picture"));
    picture->setToolTip(tr("Save what's on screen as a picture (Ctrl+P)"));
    picture->setShortcut(QKeySequence(QStringLiteral("Ctrl+P")));
    connect(picture, &QAction::triggered, this, &MainWindow::takePicture);
    addAction(picture);
    for (QAction *a : {picture, m_labels, m_look}) {
        m_live->addTool(a);
        m_playback->addTool(a);
    }
    m_recentOn = new QAction(tr("Recent alerts"), this);
    m_recentOn->setObjectName(QStringLiteral("recentOn"));
    m_recentOn->setShortcut(Qt::Key_E);
    m_recentOn->setCheckable(true);
    connect(m_recentOn, &QAction::triggered, this, &MainWindow::setRecent);
    m_live->addAction(m_recentOn); // only there
    m_recent = new RecentAlerts(m_events->shared());
    m_recent->setButtons(m_settings.recentKinds);
    m_recent->setGrouping(m_settings.grouping);
    m_events->setGrouping(m_settings.grouping);
    m_recent->choose(m_settings.recentOnScreen, m_settings.recentCameras);
    m_live->setBeside(m_recent);
    m_alerts = new Sidebar(m_recent, m_recent->head(), tr("Show recent alerts (E)"), tr("Hide recent alerts (E)"), middle);
    connect(m_alerts, &Sidebar::wanted, this, &MainWindow::setRecent);
    m_dayColumn = new Sidebar(m_playback->side(), m_playback->sideHead(), tr("Show the calendar and detections (E)"), tr("Hide the calendar and detections (E)"), middle, false);
    connect(m_dayColumn, &Sidebar::wanted, this, [this](bool on) {
        m_settings.dayColumn = on;
        m_settings.save();
        applySidebars();
    });
    connect(m_playback, &PlaybackView::sideWanted, this, [this] { emit m_dayColumn->wanted(!m_dayColumn->open()); });
    m_swap = new QAction(tr("Swap the sidebars"), this);
    m_swap->setObjectName(QStringLiteral("swap"));
    m_swap->setCheckable(true);
    connect(m_swap, &QAction::triggered, this, [this](bool on) {
        setSwapped(on);
        m_settings.save();
    });
    for (QWidget *x : std::initializer_list<QWidget *>{side, m_nav->handle(), m_recent, m_alerts->handle(), m_dayColumn->handle()}) { // with the right button
        x->addAction(m_swap);
        x->setContextMenuPolicy(Qt::ActionsContextMenu);
    }
    setSwapped(m_settings.swapped);
    m_recent->loading = [this] { return m_live->playing() < m_live->shown(); };
    m_recent->talking = [this] { return m_live->talker()->state() != Talker::State::Quiet; };
    m_recent->awake = [this](int channel) { return m_live->showsNow(channel) && !m_live->asleep(channel); };
    connect(m_live, &LiveView::aroundChanged, this, &MainWindow::feedRecent);
    connect(m_recent, &RecentAlerts::choiceChanged, this, [this](bool onScreen, const QSet<int> &channels) {
        m_settings.recentOnScreen = onScreen;
        m_settings.recentCameras = channels;
        m_settings.save();
    });
    connect(m_recent, &RecentAlerts::groupWanted, this, &MainWindow::saveGroup);
    connect(m_recent, &RecentAlerts::groupsWanted, this, &MainWindow::editGroups);
    connect(m_recent, &RecentAlerts::buttonsChanged, this, [this](int kinds) {
        m_settings.recentKinds = kinds;
        m_settings.save();
    });
    connect(m_recent, &RecentAlerts::picked, this, [this](const EventList::Item &event) {
        m_events->openEvent(event); // before the page asks for anything else
        showEvents();
    });
    connect(m_pages, &QStackedWidget::currentChanged, this, [this] {
        applySidebars();
        applyNight();
    });
    m_setup = new SettingsPage(programSettings());
    m_pages->addWidget(m_setup);
    m_setup->setPin(m_settings.pin);
    m_setup->lock();
    connect(m_live, &LiveView::labelsMoved, this, &MainWindow::redrawNames);
    connect(m_setup, &SettingsPage::message, this, [this](const QString &t) { note(t); });
    connect(m_setup, &SettingsPage::renamed, this, [this](int channel, const QString &name) {
        for (Camera &c : m_links[devices::numberOf(channel)].cams)
            if (c.channel == channel)
                c.name = name;
        gather();
        m_list->setCameras(m_cams);
        m_alertSettings->setCameras(firstLenses(m_cams), m_able);
        m_groupingSettings->setCameras(firstLenses(m_cams), m_able);
        m_recorder->setDevice(devices::get(m_recorder->number()), firstLenses(m_cams));
        m_live->setCameras(m_cams);
        m_playback->setCameras(m_cams);
        m_events->setCameras(firstLenses(m_cams));
        m_recent->setCameras(firstLenses(m_cams));
        m_setup->setCameras(firstLenses(m_cams));
        updateList();
    });
    connect(m_setup, &SettingsPage::restartRequested, this, &MainWindow::restartCamera);
    connect(m_setup, &SettingsPage::labelsChanged, this, &MainWindow::readLabels);
    connect(m_setup, &SettingsPage::clockChanged, this, [this](int number) {
        m_clockLooks.remove(number);
        askClock(number);
        QTimer::singleShot(15'000, this, [this, number] { askClock(number); }); // a time server may need a moment
    });
    auto *clocks = new QTimer(this); // they drift, and not every device knows when summer time begins
    connect(clocks, &QTimer::timeout, this, [this] {
        for (const Device &d : devices::all())
            if (const Link l = m_links.value(d.number); l.ready && !(d.single && std::ranges::any_of(l.cams, &Camera::battery))) // those should sleep
                askClock(d.number);
    });
    clocks->start(3'600'000);
    connect(m_setup, &SettingsPage::picturesChanged, this, [this] { m_recorder->setDevice(devices::get(m_recorder->number()), firstLenses(m_cams)); });
    m_settle = new QTimer(this);
    m_settle->setSingleShot(true);
    connect(m_settle, &QTimer::timeout, this, [this] { settle(true); });
    m_retry = new QTimer(this);
    m_retry->setInterval(20000);
    connect(m_retry, &QTimer::timeout, this, &MainWindow::retry);
    connect(m_live, &LiveView::followChanged, this, &MainWindow::updateWatch);
    connect(m_live, &LiveView::windowRequested, this, &MainWindow::openWindow);
    connect(m_live, &LiveView::recordingRequested, this, [this](int channel, const QDateTime &at) {
        showPlayback(channel);
        m_playback->goTo(at);
    });
    connect(m_live, &LiveView::lastRequested, this, &MainWindow::saveLast);
    m_live->setReturn(m_settings.returnAfter);
    m_live->besideFull = [this] { return (m_settings.sidebarFull ? Sidebar::Width : 0) + (m_settings.recentFull ? Sidebar::Width : 0); };
    m_live->withPin = [this](const QString &why, const std::function<void()> &run) { askPin(why, run); };
    applyButtons();
    connect(m_live, &LiveView::deterrentsKnown, this, &MainWindow::fillDeterrents);
    connect(m_live, &LiveView::maximisedChanged, this, &MainWindow::placeToast); // the buttons on the picture stay free
    connect(m_pages, &QStackedWidget::currentChanged, this, &MainWindow::placeToast);
    connect(m_live, &LiveView::refused, this, [this](int channel) { refusedBy(devices::numberOf(channel)); });
    m_presence = new QTimer(this);
    connect(m_presence, &QTimer::timeout, this, &MainWindow::lookAround);
    setTray(m_settings.tray);
#ifndef Q_OS_WIN
    QDBusConnection::sessionBus().connect(QStringLiteral("org.freedesktop.Notifications"), QStringLiteral("/org/freedesktop/Notifications"),
                                          QStringLiteral("org.freedesktop.Notifications"), QStringLiteral("ActionInvoked"), this, SLOT(notified(uint, QString)));
    QDBusConnection::sessionBus().connect(QStringLiteral("org.freedesktop.Notifications"), QStringLiteral("/org/freedesktop/Notifications"),
                                          QStringLiteral("org.freedesktop.Notifications"), QStringLiteral("ActivationToken"), this, SLOT(allowed(uint, QString)));
    QDBusConnection::sessionBus().connect(QStringLiteral("org.freedesktop.Notifications"), QStringLiteral("/org/freedesktop/Notifications"),
                                          QStringLiteral("org.freedesktop.Notifications"), QStringLiteral("NotificationClosed"), this, SLOT(closed(uint, uint)));
#endif
    tellLabels(0, 0, -1);
    setNames(m_settings.names);
    setClock(m_settings.clock);
    setTheme(m_settings.theme);
    m_live->setBoxes(m_settings.boxes);
    m_playback->setBoxes(m_settings.boxes);
    m_playback->preview()->setOn(m_settings.previews);
    m_live->preview()->setOn(m_settings.previews);
    m_events->setBoxes(m_settings.boxes);
    setGroups(m_settings.groups);
    m_events->choose(m_settings.eventCameras);
    m_events->setOrder(m_settings.eventsOrder);
    m_events->setByCamera(m_settings.eventsByCamera, EventList::Shape(m_settings.eventsShape));
    updateList();
}

MainWindow::~MainWindow()
{
    for (const auto &w : std::as_const(m_windows))
        delete w.data();
}

// The part of the settings page that is about this program.
QWidget *MainWindow::programSettings()
{
    auto *body = new QWidget;
    body->setObjectName(QStringLiteral("scrollBody"));
    auto *all = new QVBoxLayout(body);
    all->setContentsMargins(4, 4, 12, 12);
    all->setSpacing(14);
    const auto label = [](const QString &t, const char *kind) {
        auto *l = new QLabel(t);
        l->setTextFormat(Qt::PlainText);
        l->setObjectName(QString::fromLatin1(kind));
        return l;
    };
    all->addWidget(label(tr("ReoStation"), "heading"));
    const auto card = [&](const QString &title) {
        auto *f = new QFrame;
        f->setObjectName(QStringLiteral("card"));
        auto *box = new QVBoxLayout(f);
        box->setContentsMargins(18, 16, 18, 18);
        box->setSpacing(10);
        box->addWidget(label(title, "title"));
        all->addWidget(f);
        return box;
    };
    const auto row = [](QVBoxLayout *box, QLabel *what, const QString &does) {
        auto *b = new QPushButton(does);
        auto *line = new QHBoxLayout;
        what->setWordWrap(true);
        line->addWidget(what, 1);
        line->addWidget(b);
        box->addLayout(line);
        return b;
    };
    m_folder = label(m_settings.clipFolder, "muted");
    connect(row(card(tr("Clip folder")), m_folder, tr("Change…")), &QPushButton::clicked, this, [this] {
        const QString d = QFileDialog::getExistingDirectory(this, tr("Choose a folder for clips"), m_settings.clipFolder);
        if (d.isEmpty())
            return;
        m_settings.clipFolder = d;
        logbook::names(d);
        m_settings.save();
        m_folder->setText(d);
    });
    auto *recorders = card(tr("Recorders and cameras"));
    m_recorderRows = new QVBoxLayout;
    m_recorderRows->setSpacing(8);
    recorders->addLayout(m_recorderRows);
    auto *addRecorder = new QPushButton(tr("Add recorder or camera…"));
    addRecorder->setObjectName(QStringLiteral("addRecorder"));
    connect(addRecorder, &QPushButton::clicked, this, [this] {
        Settings::Recorder r;
        r.number = m_settings.freeNumber();
        askForDevice(r, {});
    });
    recorders->addWidget(addRecorder, 0, Qt::AlignLeft);
    auto *together = label(tr("You can also add a Reolink camera that isn't connected to a recorder. All your cameras appear together, and you can mix them in layouts, recordings and cuts. Cameras on a recorder are added automatically."), "muted");
    together->setWordWrap(true);
    recorders->addWidget(together);
    fillRecorders();
    auto *look = new QPushButton(tr("Choose…"));
    look->setMenu(m_look->menu());
    auto *lookLine = new QHBoxLayout;
    lookLine->addWidget(label(tr("Light, dark, or match system"), "muted"), 1);
    lookLine->addWidget(look);
    auto *looks = card(tr("Appearance"));
    looks->addLayout(lookLine);
    auto *swap = new QCheckBox(m_swap->text());
    swap->setObjectName(QStringLiteral("swapBox"));
    swap->setChecked(m_settings.swapped);
    connect(swap, &QCheckBox::toggled, m_swap, [this](bool on) {
        if (on != m_swap->isChecked())
            m_swap->trigger();
    });
    connect(m_swap, &QAction::toggled, swap, &QCheckBox::setChecked);
    looks->addWidget(swap);
    auto *swapNote = label(tr("Puts the navigation on the right and recent alerts on the left."), "muted");
    swapNote->setWordWrap(true);
    looks->addWidget(swapNote);
    auto *livePage = card(tr("Live page"));
    auto *back = new QCheckBox(tr("Return to all cameras after no activity for"));
    back->setObjectName(QStringLiteral("return"));
    auto *after = new QComboBox;
    after->setObjectName(QStringLiteral("returnAfter"));
    after->setAccessibleName(tr("Return to all cameras after"));
    after->setFocusPolicy(Qt::StrongFocus);
    for (int m : {1, 2, 5, 10, 30, 60})
        after->addItem(m == 1 ? tr("1 minute") : m == 60 ? tr("1 hour") : tr("%1 minutes").arg(m), m);
    if (after->findData(m_settings.returnAfter) < 0 && m_settings.returnAfter)
        after->addItem(tr("%1 minutes").arg(m_settings.returnAfter), m_settings.returnAfter);
    after->setCurrentIndex(after->findData(m_settings.returnAfter ? m_settings.returnAfter : 5));
    back->setChecked(m_settings.returnAfter > 0);
    after->setEnabled(back->isChecked());
    const auto keepReturn = [=, this] {
        after->setEnabled(back->isChecked());
        m_settings.returnAfter = back->isChecked() ? after->currentData().toInt() : 0;
        m_settings.save();
        m_live->setReturn(m_settings.returnAfter);
    };
    connect(back, &QCheckBox::clicked, this, keepReturn);
    connect(after, &QComboBox::activated, this, keepReturn);
    auto *backLine = new QHBoxLayout;
    backLine->addWidget(back);
    backLine->addWidget(after);
    backLine->addStretch();
    livePage->addLayout(backLine);
    auto *backNote = label(tr("This won't interrupt you while you're listening or talking. Cameras in separate windows stay open."), "muted");
    backNote->setWordWrap(true);
    livePage->addWidget(backNote);
    auto *volume = new QCheckBox(tr("Separate volume for each camera"));
    volume->setObjectName(QStringLiteral("ownVolume"));
    volume->setChecked(m_settings.ownVolume);
    connect(volume, &QCheckBox::clicked, this, [](bool on) { Volumes::all().setOn(on); });
    auto *previews = new QCheckBox(tr("Show a picture at the pointer"));
    previews->setObjectName(QStringLiteral("previews"));
    previews->setChecked(m_settings.previews);
    connect(previews, &QCheckBox::clicked, this, [this](bool on) {
        m_settings.previews = on;
        m_settings.save();
        m_playback->preview()->setOn(on);
        m_live->preview()->setOn(on);
    });
    auto *recorded = card(tr("Timeline"));
    recorded->addWidget(previews);
    auto *previewNote = label(tr("Move the pointer along the timeline to see what the camera recorded at that time. For a whole row of pictures, click the small arrow above the timeline."), "muted");
    previewNote->setWordWrap(true);
    recorded->addWidget(previewNote);
    auto *sounds = card(tr("Sound"));
    sounds->addWidget(volume);
    auto *soundNote = label(tr("Adds a volume slider next to the speaker icon, both live and in recordings. ReoStation remembers the level for each camera. When off, only your system volume applies."), "muted");
    soundNote->setWordWrap(true);
    sounds->addWidget(soundNote);
    auto *names = new QCheckBox(tr("Show camera names (T)"));
    names->setChecked(m_settings.names);
    connect(names, &QCheckBox::toggled, m_names, [this](bool on) {
        if (on != m_names->isChecked())
            m_names->trigger();
    });
    connect(m_names, &QAction::toggled, names, &QCheckBox::setChecked);
    auto *clock = new QCheckBox(tr("Show date and time (D)"));
    clock->setChecked(m_settings.clock);
    connect(clock, &QCheckBox::toggled, m_clock, [this](bool on) {
        if (on != m_clock->isChecked())
            m_clock->trigger();
    });
    connect(m_clock, &QAction::toggled, clock, &QCheckBox::setChecked);
    auto *pictures = card(tr("Video labels"));
    pictures->addWidget(names);
    pictures->addWidget(clock);
    m_labelNote = label({}, "muted");
    m_labelNote->setWordWrap(true);
    pictures->addWidget(m_labelNote);
    auto *places = label(tr("ReoStation's labels appear only on this screen, never in recordings. To move them, use Customize on the Live page. In live view they show this computer's time, which can be a second or two ahead of the video.\n\nCamera labels are permanent. They appear in every recording and saved clip on every device, so they're better for evidence. To set them up, select a camera on the left and find Name and on-screen text."), "muted");
    places->setWordWrap(true);
    pictures->addWidget(places);
    auto *ring = new QCheckBox(tr("Alert me when the doorbell rings"));
    ring->setChecked(m_settings.doorbell);
    connect(ring, &QCheckBox::clicked, this, [this](bool on) {
        m_settings.doorbell = on;
        m_settings.save();
        updateWatch();
    });
    card(tr("Doorbell"))->addWidget(ring);
    m_alertSettings = new AlertSettings(m_settings.alerts);
    connect(m_alertSettings, &AlertSettings::changed, this, [this](const alerts::Rules &r) {
        m_settings.alerts = r;
        m_settings.save();
        updateWatch();
    });
    connect(m_alertSettings, &AlertSettings::tryRequested, this, [this] {
        const int ch = m_cams.isEmpty() ? -1 : m_cams.first().channel;
        notifySeen(ch, ch, Detection::Person, tr("Person"), ch < 0 ? tr("Front door") : cameraName(ch), tr("Live"), freshMs, -1, [this, ch] { this->look(ch); }); // not the menu of that name here
    });
    auto *alertCard = card(tr("Alerts"));
    alertCard->addWidget(m_alertSettings);
    auto *when = label(tr("Alerts appear as desktop notifications while ReoStation is running. To get them with the window closed, turn on the tray option below."), "muted");
    when->setWordWrap(true);
    alertCard->addWidget(when);
    auto *withPicture = new QCheckBox(tr("Include a picture in alerts"));
    withPicture->setObjectName(QStringLiteral("alertPictures"));
    withPicture->setToolTip(tr("Your desktop may also show alerts on the lock screen"));
    withPicture->setChecked(m_settings.alertPictures);
    connect(withPicture, &QCheckBox::clicked, this, [this](bool on) {
        m_settings.alertPictures = on;
        m_settings.save();
    });
    alertCard->addWidget(withPicture);
    auto *offline = new QCheckBox(tr("Alert me when a camera or recorder goes offline or comes back online"));
    offline->setChecked(m_settings.offline);
    connect(offline, &QCheckBox::clicked, this, [this](bool on) {
        m_settings.offline = on;
        m_settings.save();
    });
    alertCard->addWidget(offline);
    auto *grouped = card(tr("Grouped alerts"));
    m_groupingSettings = new GroupingSettings(m_settings.grouping);
    connect(m_groupingSettings, &GroupingSettings::changed, this, [this](const alerts::Grouping &how) {
        m_settings.grouping = how;
        m_settings.save();
        m_recent->setGrouping(how);
        m_events->setGrouping(how);
    });
    grouped->addWidget(m_groupingSettings);
    auto *groupNote = label(tr("When a camera keeps seeing the same kind of activity, that's one row beside live video and on the Events page. Open it to see each one. The doorbell, packages, lines and zones always have their own rows. This doesn't change your desktop notifications."), "muted");
    groupNote->setWordWrap(true);
    grouped->addWidget(groupNote);
    m_trayBox = new QCheckBox(tr("Keep ReoStation running in the tray when I close the window"));
    connect(m_trayBox, &QCheckBox::clicked, this, [this](bool on) {
        setTray(on);
        if (!on && autostart::on() && !m_settings.startFull) // it would start without a trace
            setAutostart(false);
        m_settings.save();
    });
    auto *background = card(tr("Background"));
    background->addWidget(m_trayBox);
    m_autoBox = new QCheckBox(tr("Start ReoStation when I sign in"));
    m_autoBox->setChecked(autostart::on());
    connect(m_autoBox, &QCheckBox::clicked, this, &MainWindow::setAutostart);
    background->addWidget(m_autoBox);
    m_fullBox = new QCheckBox(tr("Open in full screen"));
    m_fullBox->setObjectName(QStringLiteral("startFull"));
    m_fullBox->setChecked(m_settings.startFull);
    connect(m_fullBox, &QCheckBox::clicked, this, [this](bool on) {
        m_settings.startFull = on;
        if (!on && autostart::on()) // back to the tray at sign-in
            setTray(true);
        m_settings.save();
    });
    background->addWidget(m_fullBox);
    auto *startNote = label(tr("When you sign in, ReoStation starts in the tray. If it opens in full screen, it shows your cameras instead, for a computer that does nothing else."), "muted");
    startNote->setWordWrap(true);
    background->addWidget(startNote);
    auto *trayNote = label(QSystemTrayIcon::isSystemTrayAvailable() ? tr("In the tray, ReoStation only watches for alerts and doesn't load video. To quit, use the tray icon or press Ctrl+Q.")
                                                                    : tr("Your desktop doesn't have a tray, so closing the window quits ReoStation. On GNOME, the AppIndicator extension adds one."), "muted");
    trayNote->setWordWrap(true);
    background->addWidget(trayNote);
    auto *fresh = card(tr("Updates"));
    auto *daily = new QCheckBox(tr("Check for a new version of ReoStation once a day"));
    daily->setObjectName(QStringLiteral("dailyUpdates"));
    daily->setChecked(m_settings.checkUpdates);
    connect(daily, &QCheckBox::clicked, this, [this](bool on) {
        m_settings.checkUpdates = on;
        m_settings.save();
        m_about->setDaily(on);
        if (on)
            lookForUpdate();
    });
    fresh->addWidget(daily);
    auto *freshNote = label(tr("This asks GitHub for the latest version and sends nothing about you or your cameras. Nothing is installed. You can also check by hand on the About page."), "muted");
    freshNote->setWordWrap(true);
    fresh->addWidget(freshNote);
    auto *lock = card(tr("Settings PIN"));
    auto *state = label({}, "muted");
    auto *set = row(lock, state, {});
    auto *remove = new QPushButton(tr("Remove PIN"));
    qobject_cast<QHBoxLayout *>(lock->itemAt(lock->count() - 1)->layout())->insertWidget(1, remove);
    const auto tell = [=, this] {
        const bool on = !m_settings.pin.isEmpty();
        state->setText(on ? tr("On. ReoStation asks for it whenever you open the settings, and again after five minutes of inactivity.") : tr("Off. Anyone using this computer can change the settings."));
        set->setText(on ? tr("Change PIN…") : tr("Set PIN…"));
        remove->setVisible(on);
    };
    tell();
    auto *buttons = card(tr("Floodlights and sirens"));
    auto *grid = new QGridLayout;
    grid->setHorizontalSpacing(28);
    grid->setColumnStretch(2, 1);
    buttons->addLayout(grid);
    const auto box = [&](const QString &text, const char *name, int at, int column) {
        auto *b = new QCheckBox(text);
        b->setObjectName(QString::fromLatin1(name));
        grid->addWidget(b, at, column);
        return b;
    };
    struct One {
        QCheckBox *on, *pin;
        bool Settings::*allowed, Settings::*wantsPin;
    };
    const auto one = [&](const QString &text, const char *on, const char *pin, int at, bool Settings::*allowed, bool Settings::*wantsPin) {
        One o{box(text, on, at, 0), box(tr("Require PIN"), pin, at, 1), allowed, wantsPin};
        o.pin->setAccessibleName(tr("%1: require PIN").arg(text));
        return o;
    };
    const QList<One> all4{one(tr("Floodlight button for one camera"), "allowLight", "lightPin", 0, &Settings::light, &Settings::lightPin),
                          one(tr("Siren button for one camera"), "allowSiren", "sirenPin", 1, &Settings::siren, &Settings::sirenPin),
                          one(tr("All floodlights button"), "allowAllLights", "allLightsPin", 2, &Settings::allLights, &Settings::allLightsPin),
                          one(tr("All sirens button"), "allowAllSirens", "allSirensPin", 3, &Settings::allSirens, &Settings::allSirensPin)};
    m_deterBox = new QVBoxLayout;
    buttons->addLayout(m_deterBox);
    auto *about = label(tr("If no PIN is required, ReoStation asks you to confirm before it sounds a siren or turns on all floodlights. Turning off a single-camera button, or requiring a PIN for it, also applies to the matching “all” button.\n\nThese settings only affect the buttons on the Live page. They don't change what the cameras do automatically or what other apps can do."), "muted");
    about->setWordWrap(true);
    buttons->addWidget(about);
    const auto showButtons = [=, this] {
        for (int i = 0; i < all4.size(); ++i) {
            const One &o = all4[i];
            const One &single = all4[i % 2]; // what holds for one camera holds for all of them
            o.on->setChecked(m_settings.*o.allowed && m_settings.*single.allowed);
            o.on->setEnabled(i < 2 || m_settings.*single.allowed);
            o.pin->setChecked(m_settings.*o.wantsPin || m_settings.*single.wantsPin);
            o.pin->setEnabled(m_settings.*o.allowed && m_settings.*single.allowed && (i < 2 || !(m_settings.*single.wantsPin)));
        }
        applyButtons();
    };
    const auto keep = [=, this](const QString &sealed) {
        m_settings.pin = sealed;
        if (sealed.isEmpty())
            for (const One &o : all4)
                m_settings.*o.wantsPin = false;
        m_settings.save();
        m_setup->setPin(sealed);
        tell();
        showButtons();
    };
    for (const One &o : all4) {
        connect(o.on, &QCheckBox::clicked, this, [=, this](bool on) {
            m_settings.*o.allowed = on;
            m_settings.save();
            showButtons();
        });
        connect(o.pin, &QCheckBox::clicked, this, [=, this](bool on) {
            if (on && m_settings.pin.isEmpty()) { // there has to be one first
                showButtons();
                askForPin([=, this](const QString &sealed) {
                    m_settings.*o.wantsPin = true;
                    keep(sealed);
                });
                return;
            }
            m_settings.*o.wantsPin = on;
            m_settings.save();
            showButtons();
        });
    }
    QMetaObject::invokeMethod(this, showButtons, Qt::QueuedConnection); // once the window is complete
    connect(set, &QPushButton::clicked, this, [=, this] { askForPin(keep); });
    connect(remove, &QPushButton::clicked, this, [=] { keep({}); });
    all->addStretch();
    return body;
}

void MainWindow::setTheme(const QString &name)
{
    const theme::Mode m = theme::fromName(name);
    m_settings.theme = theme::name(m);
    if (theme::mode() != m)
        theme::setMode(m);
    showLook();
    for (QAction *a : m_look->menu()->actions())
        a->setChecked(a->data().toString() == m_settings.theme);
}

// A moon while it is dark and a sun while it is light, whoever decided that.
void MainWindow::showLook() { m_look->setIcon(theme::icon(theme::now().dark ? QStringLiteral("dark") : QStringLiteral("light"))); }

void MainWindow::setNames(bool on)
{
    m_settings.names = MpvWidget::titles = on;
    m_names->setChecked(on);
    m_labels->setChecked(m_settings.names || m_settings.clock);
    m_live->updateLabels();
    redrawNames();
}

void MainWindow::setClock(bool on)
{
    m_settings.clock = MpvWidget::clock = on;
    m_clock->setChecked(on);
    m_labels->setChecked(m_settings.names || m_settings.clock);
    m_live->updateLabels();
    redrawNames();
}

// Which cameras already write their name and the time.
void MainWindow::readLabels()
{
    struct Count {
        int names = 0, times = 0, of = 0;
    };
    runAsync(this, [cams = firstLenses(m_cams)] {
        Count n;
        for (const Camera &c : cams) {
            const Device d = devices::of(c.channel);
            if (!c.online || !d.valid())
                continue;
            try {
                NvrHttp http(d.ep, d.cert);
                const QJsonObject o = http.read(QStringLiteral("GetOsd"), {{"channel", c.channel}}).value["Osd"].toObject();
                n.names += o["osdChannel"]["enable"].toInt() != 0;
                n.times += o["osdTime"]["enable"].toInt() != 0;
                ++n.of;
            } catch (const bc::Error &) { // this camera doesn't say
            }
        }
        return n;
    }, [this, count = m_cams.size()](const Count &n) {
        if (count == m_cams.size())
            tellLabels(n.names, n.times, n.of ? n.of : -1);
    }, [](const QString &) {});
}

void MainWindow::tellLabels(int names, int times, int of)
{
    const auto part = [&](int n) { return n == of ? tr("on all %1").arg(of) : n == 0 ? tr("on none") : tr("on %1 of %2").arg(n).arg(of); };
    const QString t = of < 0 ? QString() : tr("Permanent camera labels: name %1, date and time %2").arg(part(names), part(times));
    m_camerasWrite->setText(t);
    m_camerasWrite->setVisible(!t.isEmpty());
    m_labelNote->setText(t.isEmpty() ? QString() : t + u'.');
    m_labelNote->setVisible(!t.isEmpty());
}

void MainWindow::redrawNames()
{
    auto all = findChildren<MpvWidget *>();
    for (const auto &w : std::as_const(m_windows))
        if (w)
            all += w->findChildren<MpvWidget *>();
    for (auto *v : std::as_const(all))
        for (auto *w : v->findChildren<QWidget *>())
            w->update();
}

void MainWindow::setBoxes(bool on)
{
    m_settings.boxes = on;
    m_settings.save();
    m_live->setBoxes(on);
    m_playback->setBoxes(on);
    m_events->setBoxes(on);
}

QString MainWindow::loadText() const { return m_cards.first()->loadText(); }

void MainWindow::updateList()
{
    const QWidget *page = m_pages->currentWidget();
    m_liveButton->setChecked(page == m_live);
    m_playbackButton->setChecked(page == m_playback);
    m_eventsButton->setChecked(page == m_events);
    for (RecorderCard *c : std::as_const(m_cards))
        c->setChecked(page == m_recorder && c->number() == m_recorder->number());
    m_cutButton->setChecked(page == m_cut || page == m_editorStart);
    m_setupButton->setChecked(page == m_setup);
    m_aboutButton->setChecked(page == m_about);
    m_helpButton->setChecked(page == m_helpPage || !m_help->isHidden());
    placeHelp();
    m_list->setPicking(page == m_playback ? CameraList::Pick::Split : page == m_events ? CameraList::Pick::Events : CameraList::Pick::None);
    m_list->setSelected(page == m_events ? m_events->chosen().values() : page == m_playback ? m_playback->channels() : page == m_live && m_live->maximised() >= 0 ? QList<int>{m_live->maximised()} : QList<int>());
}

QString MainWindow::cameraName(int channel) const
{
    for (const Camera &c : m_cams)
        if (c.channel == channel)
            return c.name;
    return tr("Camera %1").arg(channel + 1);
}

void MainWindow::doorbell(int channel)
{
    if (!m_settings.doorbell)
        return;
    const QString name = cameraName(channel);
    note(tr("Someone is at the door: %1").arg(name), tr("Answer"), [this, channel] { answer(channel); });
    m_toastTimer->start(60000);
    QApplication::alert(this);
    if (!inFront())
        notifySeen(1'000'000 + channel, channel, Detection::Visitor, tr("Someone is at the door"), name, tr("Answer"), 2 * freshMs, 60000, [this, channel] { answer(channel); });
}

void MainWindow::noticed(const alerts::Seen &what)
{
    m_live->see(what);
    m_recent->notice(what);
    const int kinds = m_judge.due(what, m_settings.alerts, QDateTime::currentDateTime());
    if (kinds && !((what.kinds & Detection::Visitor) && m_settings.doorbell)) // ringing says it all
        tell(what.channel, kinds);
}

void MainWindow::tell(int channel, int kinds)
{
    const QString what = Timeline::names(kinds), name = cameraName(channel);
    if (!inFront()) {
        notifySeen(channel, channel, kinds, what, name, tr("Live"), freshMs, -1, [this, channel] { look(channel); });
        return;
    }
    // Whoever is looking at the live picture sees it for themselves. And someone at the door goes first.
    const bool inView = m_pages->currentWidget() == m_live && m_live->showsNow(channel);
    if (!inView && !(m_toast->isVisible() && m_toastRun))
        note(QStringLiteral("%1: %2").arg(name, what), tr("Show"), [this, channel] { look(channel); });
}

void MainWindow::notify(int key, const QString &title, const QString &text, const QString &button, int milliseconds, const std::function<void()> &run)
{
    Notice &n = m_notices[key];
    n = {n.id, title, text, {{QStringLiteral("show"), button, run}}, run, milliseconds, ++m_serial, false};
    send(key, {});
}

void MainWindow::notifySeen(int key, int channel, int kinds, const QString &title, const QString &text, const QString &live, int fresh, int milliseconds, const std::function<void()> &run)
{
    const QDateTime when = QDateTime::currentDateTime();
    const auto recording = [this, channel, there = devices::now(channel)] { showMoment(channel, there); };
    Notice &n = m_notices[key];
    n = {n.id, title, text, {{QStringLiteral("live"), live, run}, {QStringLiteral("recording"), tr("Recording"), recording}},
         [=] { when.msecsTo(QDateTime::currentDateTime()) > fresh ? recording() : run(); }, milliseconds, ++m_serial, false};
    send(key, {});
    // The picture takes a moment, and the news shouldn't wait for it.
    const Camera *cam = nullptr;
    for (const Camera &c : std::as_const(m_cams))
        if (c.channel == channel && c.online)
            cam = &c;
    if (!m_settings.alertPictures || !cam)
        return;
    runAsync(this, [cam = *cam, kinds] {
        bc::Session s(devices::of(cam.channel).ep);
        s.login();
        return EventStore::image(eventpictures::glance(s, cam, 480, kinds));
    }, [this, key, serial = n.serial, when](const QImage &i) {
        const Notice now = m_notices.value(key);
        // Not if it was clicked or closed meanwhile: it would come up again.
        if (now.serial == serial && now.id && !now.closed && !i.isNull() && when.secsTo(QDateTime::currentDateTime()) < 10)
            send(key, i);
    }, [](const QString &) {}); // then there is none
}

void MainWindow::send(int key, const QImage &picture)
{
    const Notice &n = m_notices[key];
    m_lastNotice = n.title;
#ifdef Q_OS_WIN
    // One at a time, from the icon in the corner; clicking it does what the first button would.
    if (!picture.isNull()) // which these can't show
        return;
    m_shownNotice = key;
    QSystemTrayIcon *icon = m_tray && m_tray->isVisible() ? m_tray : m_noticeIcon;
    if (!icon) { // Windows shows none without an icon, so there is one for as long as it takes
        icon = m_noticeIcon = new QSystemTrayIcon(QApplication::windowIcon(), this);
        icon->setToolTip(tr("ReoStation"));
        connect(icon, &QSystemTrayIcon::messageClicked, this, &MainWindow::noticeClicked);
        connect(icon, &QSystemTrayIcon::activated, this, &MainWindow::noticeClicked);
        m_noticeGone = new QTimer(this);
        m_noticeGone->setSingleShot(true);
        connect(m_noticeGone, &QTimer::timeout, icon, &QSystemTrayIcon::hide);
    }
    if (icon == m_noticeIcon) {
        icon->show();
        m_noticeGone->start(60'000);
    }
    icon->showMessage(n.title, n.text, QApplication::windowIcon(), n.milliseconds > 0 ? n.milliseconds : 10000);
#else
    QStringList buttons{QStringLiteral("default"), n.buttons.first().text};
    for (const auto &b : n.buttons)
        buttons << b.key << b.text;
    QVariantMap hints{{QStringLiteral("desktop-entry"), QGuiApplication::desktopFileName()}};
    if (!picture.isNull()) {
        hints[QStringLiteral("image-data")] = QVariant::fromValue(NoticePicture{picture.convertToFormat(QImage::Format_RGB888)});
        hints[QStringLiteral("suppress-sound")] = true;
    }
    QDBusMessage m = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.Notifications"), QStringLiteral("/org/freedesktop/Notifications"),
                                                    QStringLiteral("org.freedesktop.Notifications"), QStringLiteral("Notify"));
    m << QStringLiteral("ReoStation") << n.id << QGuiApplication::desktopFileName() << n.title << n.text.toHtmlEscaped() << buttons << hints << n.milliseconds;
    auto *w = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(m), this);
    connect(w, &QDBusPendingCallWatcher::finished, this, [this, w, key, serial = n.serial] {
        const QDBusPendingReply<uint> r = *w;
        if (Notice &n = m_notices[key]; n.serial == serial)
            n.id = r.isValid() ? r.value() : 0;
        w->deleteLater();
    });
#endif
}

void MainWindow::noticeClicked()
{
    if (m_noticeIcon)
        m_noticeIcon->hide();
    if (const auto run = m_notices.value(m_shownNotice).run)
        run();
}

void MainWindow::allowed(uint id, const QString &token) { m_tokens[id] = token; }

void MainWindow::closed(uint id, uint)
{
    m_tokens.remove(id);
    for (Notice &n : m_notices)
        if (id && n.id == id)
            n.closed = true;
}

void MainWindow::notified(uint id, const QString &action)
{
    if (const QString token = m_tokens.take(id); !token.isEmpty()) // comes just before the click
        qputenv("XDG_ACTIVATION_TOKEN", token.toUtf8());
    for (Notice &n : m_notices)
        if (id && n.id == id && n.run) {
            n.closed = true;
            auto run = n.run; // it may change the list
            for (const auto &b : std::as_const(n.buttons))
                if (b.key == action)
                    run = b.run;
            run();
            return;
        }
}

void MainWindow::showMoment(int channel, const QDateTime &at)
{
    m_toast->hide();
    toFront();
    showPlayback(channel);
    if (m_pages->currentWidget() == m_playback)
        m_playback->goTo(at.addSecs(-5));
}

CameraWindow *MainWindow::openWindow(int channel)
{
    for (const Camera &c : std::as_const(m_cams)) {
        if (c.channel != channel)
            continue;
        if (CameraWindow *there = m_windows.value(channel); there && there->isVisible()) {
            there->raise();
            there->activateWindow();
            return there;
        }
        auto *w = new CameraWindow(c);
        m_windows[channel] = w;
        w->live()->withPin = m_live->withPin;
        connect(w->live(), &LiveView::message, this, [this](const QString &t) { note(t); });
        connect(w->live(), &LiveView::refused, this, [this](int ch) { refusedBy(devices::numberOf(ch)); });
        applyButtons();
        m_awake->watch(w);
        w->show();
        return w;
    }
    return nullptr;
}

void MainWindow::toFront()
{
    wake();
    setWindowState(windowState() & ~Qt::WindowMinimized);
    raise();
    activateWindow();
}

void MainWindow::answer(int channel)
{
    m_toast->hide();
    toFront();
    showLive();
    if (m_pages->currentWidget() == m_live)
        m_live->answer(channel);
}

void MainWindow::look(int channel)
{
    m_toast->hide();
    toFront();
    showLive();
    if (m_pages->currentWidget() == m_live && channel >= 0) {
        m_live->maximise(channel);
        updateList();
    }
}

// A window that was just closed to the tray can still count as active.
bool MainWindow::inFront() const { return isVisible() && isActiveWindow(); }

bool MainWindow::toastShown() const { return m_toast->isVisible(); }
QString MainWindow::toastText() const { return m_toastText->text(); }

void MainWindow::updateWatch()
{
    const bool wanted = m_settings.doorbell || m_settings.alerts.on || ((m_live->following() || recentOn()) && !m_resting);
    for (auto i = m_links.cbegin(); i != m_links.cend(); ++i) {
        DoorWatch *&door = m_doors[i.key()];
        if (!door) {
            door = new DoorWatch(this);
            door->setNumber(i.key());
            connect(door, &DoorWatch::rang, this, &MainWindow::doorbell);
            connect(door, &DoorWatch::seen, this, &MainWindow::noticed);
        }
        if (const bool on = wanted && i->ready; on != door->running()) {
            m_judge.reset();
            on ? door->start(devices::get(i.key()).ep) : door->stop();
        }
    }
}

// The tray

void MainWindow::setTray(bool on)
{
    m_settings.tray = on;
    m_trayBox->setChecked(on);
    QApplication::setQuitOnLastWindowClosed(!on);
    if (on && !m_tray) {
        m_tray = new QSystemTrayIcon(windowIcon().isNull() ? QApplication::windowIcon() : windowIcon(), this);
        m_tray->setToolTip(tr("ReoStation"));
#ifdef Q_OS_WIN
        connect(m_tray, &QSystemTrayIcon::messageClicked, this, &MainWindow::noticeClicked);
#endif
        auto *menu = new QMenu(this);
        menu->addAction(tr("Open ReoStation"), this, &MainWindow::toFront);
        menu->addAction(tr("Quit"), this, &MainWindow::quit);
        m_tray->setContextMenu(menu);
        connect(m_tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason r) {
            if (r == QSystemTrayIcon::Trigger || r == QSystemTrayIcon::DoubleClick)
                toFront();
        });
    }
    if (m_tray)
        m_tray->setVisible(on);
}

void MainWindow::quit()
{
    if (m_pages->currentWidget() == m_setup && isVisible() && !leaveSettings())
        return;
    m_quitting = true;
    QApplication::quit();
}

void MainWindow::closeEvent(QCloseEvent *e)
{
    if (!m_quitting && isVisible() && !leaveSettings()) { // there are changes to save first
        e->ignore();
        return;
    }
    if (m_quitting || !m_settings.tray || !connected() || !QSystemTrayIcon::isSystemTrayAvailable()) {
        QMainWindow::closeEvent(e);
        if (e->isAccepted() && !m_quitting) {
            m_quitting = true;
            QApplication::quit(); // with the tray on but missing it would stay, without a window
        }
        return;
    }
    e->ignore();
    rest();
    hide();
    if (!m_settings.trayTold) {
        m_settings.trayTold = true;
        m_settings.save();
        notify(2'000'000, tr("ReoStation is still running"), tr("It's in the tray, watching for alerts. You can quit from there."), tr("Open"), -1, [this] { toFront(); });
    }
}

void MainWindow::rest()
{
    m_resting = true;
    m_toast->hide();
    m_cut->leave();
    m_events->leave();
    m_events->shared()->rest();
    m_playback->leave();
    m_live->setActive(false);
    for (RecorderCard *c : std::as_const(m_cards))
        c->run(false);
    updateWatch();
}

void MainWindow::wake()
{
    if (!m_resting) {
        show();
        return;
    }
    m_resting = false;
    show();
    for (RecorderCard *c : std::as_const(m_cards))
        c->run(true);
    updateWatch();
    tellClocks();
    if (std::none_of(m_links.cbegin(), m_links.cend(), [](const Link &l) { return l.ready; })) {
        m_settings.recorders.isEmpty() ? askForDevice({}, {}) : settle(false);
        return;
    }
    // Go on with the page that was open.
    if (m_pages->currentWidget() == m_playback)
        showPlayback(-1);
    else if (m_pages->currentWidget() == m_events)
        m_events->enter();
    else if (m_pages->currentWidget() == m_recorder)
        showRecorder(m_recorder->number());
    else if (m_pages->currentWidget() == m_live || m_pages->currentWidget() == m_setup)
        showLive();
    else if (m_pages->currentWidget() == m_cut && !m_cut->isOpen()) // put away meanwhile
        showCut();
}

void MainWindow::startHidden()
{
    m_hidden = m_resting = true;
    // At login the tray may come up after us.
    QTimer::singleShot(10000, this, [this] {
        if (m_resting && m_tray && m_tray->isVisible()) {
            m_tray->hide();
            m_tray->show();
        }
    });
}

void MainWindow::startFull()
{
    m_alone = m_openedFull = true;
    setFull(true);
    show();
}

void MainWindow::startedAgain(const QByteArray &how)
{
    if (how == "-") // by the desktop
        return;
    const bool full = how.startsWith('+');
    if (const QByteArray token = how.mid(full); !token.isEmpty())
        qputenv("XDG_ACTIVATION_TOKEN", token);
    toFront();
    if (full && connected())
        setFull(true);
}

void MainWindow::setAutostart(bool on)
{
    if (autostart::sandboxed()) {
        m_autoBox->setEnabled(false); // until the desktop has answered
        new AutostartRequest(on, this, [this, on](bool ok) {
            m_autoBox->setEnabled(true);
            if (!ok)
                note(on ? tr("Your desktop didn't allow ReoStation to start when you sign in") : tr("Your desktop didn't turn this off. Try its own autostart settings."));
            autostartChanged(on);
        });
        return;
    }
    if (!autostart::set(on))
        note(tr("Couldn't save %1. Check your free disk space and folder permissions.").arg(autostart::path()));
    autostartChanged(on);
}

void MainWindow::autostartChanged(bool on)
{
    m_autoBox->setChecked(autostart::on());
    if (on && autostart::on() && !m_settings.tray && !m_settings.startFull) {
        setTray(true);
        m_settings.save();
    }
}

// Pictures

void MainWindow::takePicture()
{
    const QString dir = m_settings.clipFolder + QStringLiteral("/Pictures");
    if (!QDir().mkpath(dir)) {
        note(tr("Couldn't create the folder %1. Check your free disk space and folder permissions.").arg(dir));
        return;
    }
    const auto name = [dir](const QString &camera, const QDateTime &when) {
        const QFileInfo f(dir + u'/' + SaveDialog::pictureName(camera, when));
        QString path = f.filePath();
        for (int i = 2; QFile::exists(path); ++i)
            path = dir + u'/' + f.completeBaseName() + QStringLiteral(" (%1).jpg").arg(i);
        return path;
    };
    const auto done = [this, dir](int saved, int wanted) {
        note(!wanted ? tr("There's no video on screen to save. Wait for it to load, then try again.") : !saved ? tr("Couldn't save the picture. Check your clip folder and free disk space.") : saved == 1 && wanted == 1 ? tr("Picture saved")
                                                                                                      : saved < wanted ? tr("%1 of %2 pictures saved").arg(saved).arg(wanted) : tr("%1 pictures saved").arg(saved),
             saved ? tr("Open folder") : QString(), [dir] { QDesktopServices::openUrl(QUrl::fromLocalFile(dir)); });
    };
    QList<PlaybackView::Still> stills;
    const QWidget *page = m_pages->currentWidget();
    if (page == m_playback) {
        stills = m_playback->stills();
    } else if (page == m_events) {
        if (m_events->video()->hasPicture())
            stills << PlaybackView::Still{m_events->video(), m_events->cameraShown(), m_events->now()};
    } else if (page == m_live && m_live->maximised() >= 0 && m_live->clear()) {
        if (auto *v = m_live->view(m_live->maximised()); v->hasPicture())
            stills << PlaybackView::Still{v, cameraName(m_live->maximised()), QDateTime::currentDateTime()};
    } else if (page == m_live) {
        // Small pictures come from the light streams; these are asked for in full.
        const auto cams = m_live->onScreen();
        note(tr("Saving pictures…"));
        runAsync(this, [cams, name] {
            int saved = 0;
            std::map<int, std::unique_ptr<bc::Session>> sessions;
            for (const Camera &c : cams)
                try {
                    auto &s = sessions[devices::numberOf(c.channel)];
                    if (!s) {
                        s = std::make_unique<bc::Session>(devices::of(c.channel).ep);
                        s->login();
                    }
                    const QImage i = EventStore::image(eventpictures::glance(*s, c, 20000));
                    saved += !i.isNull() && i.save(name(c.name, QDateTime::currentDateTime()), "JPG", 93);
                    s.reset(); // ending a stream ends its connection
                } catch (const std::exception &) {
                    sessions.erase(devices::numberOf(c.channel));
                }
            return saved;
        }, [done, wanted = int(cams.size())](int saved) { done(saved, wanted); }, [this](const QString &e) { note(e); });
        return;
    } else {
        return;
    }
    int saved = 0;
    for (const auto &s : std::as_const(stills))
        saved += s.view->saveSnapshot(name(s.name, s.when));
    done(saved, int(stills.size()));
}

// Who is there

void MainWindow::lookAround()
{
    if (m_resting && !m_settings.offline)
        return;
    for (auto i = m_links.cbegin(); i != m_links.cend(); ++i) {
        const Device d = devices::get(i.key());
        if (!i->ready || !d.valid())
            continue;
        runAsync(this, [d] { return NvrHttp(d.ep, d.cert).online(); }, [this, number = i.key()](const QHash<int, bool> &on) { heard(number, on); },
                 [this, number = i.key()](const QString &) { missed(number); });
    }
}

void MainWindow::heard(int number, const QHash<int, bool> &online)
{
    if (!m_links.contains(number))
        return;
    Link &l = m_links[number];
    const QString device = devices::get(number).name;
    if (l.misses) { // after a power cut its clock may be anywhere, and needs a moment to be right again
        m_clockLooks.remove(number);
        QTimer::singleShot(30'000, this, [this, number] { askClock(number); });
    }
    if (std::exchange(l.away, false))
        tellPresence(3'000'000 + number, tr("%1 is back online").arg(device), tr("It's responding again."));
    l.misses = 0;
    QList<std::pair<int, bool>> changed;
    for (Camera &c : l.cams) {
        const int wire = devices::wire(c.channel);
        if (!online.contains(wire))
            continue;
        const bool on = online.value(wire);
        if (c.online != on) {
            c.online = on;
            changed.append({c.channel, on});
        }
        if (devices::secondLens(c.channel))
            continue;
        int &gone = l.gone[c.channel];
        if (on) {
            if (std::exchange(gone, 0) == -1)
                tellPresence(4'000'000 + c.channel, tr("%1 is back online").arg(cameraName(c.channel)), tr("The recorder can reach the camera again."));
        } else if (gone >= 0 && ++gone == 3) { // not for a short restart
            gone = -1;
            tellPresence(4'000'000 + c.channel, tr("%1 is offline").arg(cameraName(c.channel)), tr("The recorder can't reach the camera."));
        }
    }
    if (changed.isEmpty())
        return;
    gather();
    m_list->setCameras(m_cams);
    m_alertSettings->setCameras(firstLenses(m_cams), m_able);
    m_groupingSettings->setCameras(firstLenses(m_cams), m_able);
    for (const auto &[channel, on] : std::as_const(changed)) {
        m_live->setOnline(channel, on);
        if (CameraWindow *w = m_windows.value(channel))
            w->live()->setOnline(channel, on);
        m_events->setOnline(channel, on);
        m_recent->setOnline(channel, on);
        m_setup->setOnline(channel, on);
    }
    updateList();
}

void MainWindow::missed(int number)
{
    if (!m_links.contains(number))
        return;
    if (bc::rejected(devices::get(number).ep)) {
        refusedBy(number);
        return;
    }
    Link &l = m_links[number];
    if (++l.misses == 3 && !l.away) {
        l.away = true;
        tellPresence(3'000'000 + number, tr("%1 is offline").arg(devices::get(number).name), l.single ? tr("The camera isn't responding.") : tr("The recorder isn't responding, so its cameras aren't available."));
    }
}

void MainWindow::tellPresence(int key, const QString &title, const QString &text)
{
    if (!m_settings.offline)
        return;
    m_lastTold = title;
    inFront() ? note(title + QStringLiteral(". ") + text) : notify(key, title, text, tr("Open"), -1, [this] { toFront(); });
}

void MainWindow::refusedBy(int number)
{
    const auto *r = m_settings.recorder(number);
    if (!r || !m_links.contains(number) || m_links[number].needsUser)
        return;
    m_links[number].needsUser = true;
    const QString name = r->name.isEmpty() ? r->host : r->name;
    const auto change = [this, r = *r] {
        toFront();
        askForDevice(r, tr("The device rejected the saved password. Enter the current one."));
    };
    m_lastTold = tr("%1 rejected the password").arg(name);
    inFront() ? note(tr("%1 rejected the saved password.").arg(name), tr("Enter password…"), change)
                     : notify(3'000'000 + number, tr("%1 rejected the password").arg(name), tr("ReoStation stopped trying so you don't get locked out."), tr("Enter password"), -1, change);
}

bool MainWindow::helpOpen() const { return m_help && !m_help->isHidden(); }

void MainWindow::placeToast()
{
    // Between what is at the edges, whose own buttons stay free.
    const int beyond = helpOpen() ? HelpPanel::Width : m_alerts->width();
    const int from = m_nav->edge() == Qt::LeftEdge ? m_nav->width() : beyond, to = centralWidget()->width() - (m_nav->width() + beyond - from);
    m_toast->setMaximumWidth(qMax(200, to - from - 40));
    m_toast->adjustSize();
    const bool talk = m_pages->currentWidget() == m_live && m_live->maximised() >= 0; // leave its button free
    m_toast->move((from + to - m_toast->width()) / 2, centralWidget()->height() - m_toast->height() - (talk ? 96 : 26));
    m_toast->raise();
    m_leaveFull->adjustSize();
    m_leaveFull->move(to - m_leaveFull->width() - 16, 16);
    m_leaveFull->raise();
    m_nav->place(m_full);
    m_alerts->place(m_full);
    if (m_dayColumn)
        m_dayColumn->place(m_full);
}

void MainWindow::setFull(bool on)
{
    m_leaving = !on;
    setWindowState(windowState().setFlag(Qt::WindowFullScreen, on)); // and stays maximised if it was
}

void MainWindow::changeEvent(QEvent *e)
{
    QMainWindow::changeEvent(e);
    if (e->type() == QEvent::WindowStateChange) // the desktop can change it as well
        applyFull();
}

void MainWindow::setSidebar(bool on)
{
    (m_full ? m_settings.sidebarFull : m_settings.sidebar) = on;
    if (on)
        m_kept = m_nav;
    applySidebars();
}

void MainWindow::setSwapped(bool on)
{
    m_settings.swapped = on;
    m_swap->setChecked(on);
    m_nav->setEdge(on ? Qt::RightEdge : Qt::LeftEdge);
    m_alerts->setEdge(on ? Qt::LeftEdge : Qt::RightEdge);
    m_dayColumn->setEdge(m_alerts->edge());
    m_playback->setSideEdge(m_alerts->edge());
    auto *all = static_cast<QHBoxLayout *>(centralWidget()->layout());
    for (const Sidebar *s : {m_nav, m_alerts}) {
        all->removeWidget(s->panel());
        all->insertWidget(s->edge() == Qt::LeftEdge ? 0 : -1, s->panel());
    }
    applySidebars();
    placeHelp();
}

void MainWindow::applySidebars()
{
    const QWidget *page = m_pages->currentWidget();
    const bool live = page == m_live;
    bool nav = sidebar(), list = recentOn() && live;
    // Without room for both the one opened last stays. The other comes back with its handle, or once there is room again.
    if (nav && list && width() < 2 * Sidebar::Width + 2 * (m_full ? 0 : kGap) + m_live->minimumSizeHint().width())
        (m_kept == m_nav ? list : nav) = false;
    list = list && !helpOpen(); // which has its place meanwhile
    const bool one = m_nav->show(nav, !nav && !m_idle), other = m_alerts->show(list, live && !list && !m_idle && !helpOpen());
    m_recentOn->setChecked(list);
    if (m_dayColumn) { // inside of the page, so it is never short of room
        const bool here = page == m_playback && !m_full;
        m_dayColumn->show(here && m_settings.dayColumn, here && !m_settings.dayColumn && !helpOpen());
    }
    const Sidebar *right = m_nav->edge() == Qt::RightEdge ? m_nav : m_alerts;
    const int free = m_full && !right->open() && (right == m_nav || live) ? Sidebar::HandleFull : 0; // also while it is away with the pointer
    m_live->setFree(free);
    m_playback->setFree(free);
    if (other)
        feedRecent();
    if (one || other)
        placeHelp();
    placeToast();
}

// Around video in full screen all is dark, whatever the theme is.
void MainWindow::applyNight()
{
    const QWidget *page = m_pages->currentWidget();
    theme::setNight(centralWidget(), m_full && (page == m_live || page == m_playback));
}

bool MainWindow::eventFilter(QObject *o, QEvent *e)
{
    if (o == centralWidget() && e->type() == QEvent::LayoutRequest && m_alerts) // the page may need more room now, or less
        applySidebars();
    return QMainWindow::eventFilter(o, e);
}

// From the left edge to the right one, whichever sidebar is there and whatever came later.
bool MainWindow::focusNextPrevChild(bool next)
{
    const auto place = [this](const QWidget *w) {
        for (const Sidebar *s : {m_nav, m_alerts, m_dayColumn})
            if (w == s->handle() || s->panel()->isAncestorOf(w))
                return s->edge() == Qt::LeftEdge ? 0 : 2;
        if (m_help->isAncestorOf(w))
            return m_alerts->edge() == Qt::LeftEdge ? 0 : 2;
        return 1;
    };
    QWidget *now = focusWidget();
    QList<QWidget *> all;
    for (QWidget *w = nextInFocusChain(); w != this; w = w->nextInFocusChain())
        if (w == now || ((w->focusPolicy() & Qt::TabFocus) && !w->focusProxy() && w->isVisible() && w->isEnabled() && w->window() == this))
            all << w;
    std::ranges::stable_sort(all, {}, place);
    if (all.isEmpty() || all == QList{now})
        return false;
    const qsizetype at = all.indexOf(now), n = all.size();
    all[at < 0 ? (next ? 0 : n - 1) : (at + (next ? 1 : n - 1)) % n]->setFocus(next ? Qt::TabFocusReason : Qt::BacktabFocusReason);
    return true;
}

void MainWindow::setRecent(bool on)
{
    (m_full ? m_settings.recentFull : m_settings.recent) = on;
    m_settings.save();
    if (on) {
        m_kept = m_alerts;
        setHelp(false); // it is in the same place
    }
    applySidebars();
    updateWatch();
}

void MainWindow::feedRecent()
{
    const bool on = m_alerts->open() && m_live->active();
    if (!on)
        m_recent->setActive(false); // before it asks for anything else
    m_recent->follow(m_live->around());
    m_recent->setActive(on);
}

// Out of full screen for the first time after it had started in it.
void MainWindow::firstWindow()
{
    if (isFullScreen() || !std::exchange(m_openedFull, false) || isMaximized())
        return;
    // On Wayland a window has no say in where it is. This one has no place yet, and GNOME leaves it in the corner, with
    // its title under the bar at the top, where nobody can take hold of it. A new one gets a place.
    const bool again = QGuiApplication::platformName() == u"wayland" && isVisible();
    if (again)
        hide();
    resize(QSize(1440, 880).boundedTo(screen()->availableSize() * 9 / 10)); // it has never had another size
    if (again) {
        show();
        activateWindow();
    }
}

void MainWindow::applyFull()
{
    if (m_full == isFullScreen())
        return;
    m_full = isFullScreen();
    m_live->hold();
    applyNight();
    applySidebars();
    updateWatch();
    if (m_full)
        setHelp(false);
    placeHelp();
    m_live->setBarVisible(!m_full);
    m_playback->setLargeOnly(m_full);
    m_leaveFull->setVisible(m_full);
    m_still = 0;
    if (m_full) {
        m_toast->hide();
        m_mouse = QCursor::pos();
        m_mouseTimer->start();
    } else {
        m_mouseTimer->stop();
        setIdle(false);
        // While it opens, GNOME says for a moment that it isn't in full screen.
        if (m_openedFull)
            QTimer::singleShot(m_leaving ? 0 : 5000, this, &MainWindow::firstWindow);
    }
    placeToast();
}

void MainWindow::setIdle(bool on)
{
    m_live->setResting(on);
    if (m_idle == on)
        return;
    m_idle = on;
    m_leaveFull->setVisible(m_full && !on);
    applySidebars();
    on ? QApplication::setOverrideCursor(Qt::BlankCursor) : QApplication::restoreOverrideCursor();
}

void MainWindow::resizeEvent(QResizeEvent *e)
{
    QMainWindow::resizeEvent(e);
    applySidebars();
    placeHelp();
}

void MainWindow::note(const QString &text, const QString &action, const std::function<void()> &run)
{
    logbook::add(QStringLiteral("said"), text);
    m_toastText->setText(text);
    m_toastAction->setText(action);
    m_toastAction->setVisible(!action.isEmpty());
    m_toastRun = run;
    m_toast->show();
    placeToast();
    m_toastTimer->start(action.isEmpty() ? 6000 : 20000);
}

void MainWindow::start()
{
    if (m_settings.recorders.isEmpty()) {
        askForDevice({}, {});
        return;
    }
    note(m_settings.recorders.size() == 1 ? tr("Connecting to %1…").arg(m_settings.recorders.first().host) : tr("Connecting to %1 devices…").arg(m_settings.recorders.size()));
    const auto all = m_settings.recorders;
    for (const auto &r : all)
        m_links[r.number].waiting = true;
    for (const auto &r : all)
        unlock(r);
}

bool MainWindow::isCurrent(int number, int attempt) const
{
    const auto l = m_links.constFind(number);
    return l != m_links.constEnd() && l->attempt == attempt && m_settings.recorder(number);
}

void MainWindow::unlock(const Settings::Recorder &r)
{
    const int attempt = ++m_attempts;
    m_links[r.number].waiting = true;
    m_links[r.number].needsUser = false;
    m_links[r.number].attempt = attempt;
    // For the pretend recorder on this computer. A real password belongs in the keyring, never in here.
    if (const QString p = qEnvironmentVariable("REOSTATION_DEMO_PASSWORD"); !p.isEmpty() && (r.host == u"127.0.0.1" || r.host == u"localhost")) {
        connectTo(r, p, false, attempt);
        return;
    }
    runAsync(this, [entry = r.keyringEntry()] {
        QString error;
        const QString p = secrets::lookup(entry, &error);
        if (p.isEmpty())
            throw bc::Error(error.isEmpty() ? QStringLiteral("No password is saved for this device. Enter it to connect.") : error);
        return p;
    }, [this, r, attempt](const QString &p) {
        if (isCurrent(r.number, attempt))
            connectTo(r, p, false, attempt);
    }, [this, number = r.number, attempt](const QString &e) {
        if (!isCurrent(number, attempt))
            return;
        m_links[number].waiting = false;
        m_links[number].error = e;
        // The keyring may only open after the desktop has started; apart from that, don't keep asking for it.
        m_links[number].needsUser = !((m_hidden || m_alone) && ++m_links[number].misses < 15);
        settle(false);
    });
}

void MainWindow::applyButtons()
{
    const bool pin = !m_settings.pin.isEmpty();
    const LiveView::Buttons b{m_settings.light, m_settings.siren, m_settings.lightPin && pin, m_settings.sirenPin && pin,
                        m_settings.allLights, m_settings.allSirens, m_settings.allLightsPin && pin, m_settings.allSirensPin && pin, m_settings.noLight, m_settings.noSiren};
    m_live->setButtons(b);
    for (const auto &w : std::as_const(m_windows))
        if (w)
            w->live()->setButtons(b);
}

// Which cameras the buttons for all of them are about.
void MainWindow::fillDeterrents()
{
    while (QLayoutItem *i = m_deterBox->takeAt(0)) {
        delete i->widget();
        delete i;
    }
    auto *table = new QWidget;
    auto *grid = new QGridLayout(table);
    grid->setContentsMargins(0, 8, 0, 4);
    grid->setHorizontalSpacing(28);
    grid->setVerticalSpacing(8);
    const auto text = [](const QString &t, const char *kind) {
        auto *l = new QLabel(t);
        l->setTextFormat(Qt::PlainText);
        l->setObjectName(QString::fromLatin1(kind));
        return l;
    };
    int row = 1;
    const auto &able = m_live->deterrents();
    for (const Camera &c : firstLenses(m_cams)) {
        const deter::Able a = able.value(c.channel);
        if (!a.light && !a.siren)
            continue;
        grid->addWidget(text(c.name, "name"), row, 0);
        const auto put = [&](int column, bool can, QSet<int> Settings::*left, const char *name, const QString &what) {
            if (!can) {
                grid->addWidget(text(QStringLiteral("–"), "muted"), row, column, Qt::AlignHCenter);
                return;
            }
            auto *b = new QCheckBox;
            b->setObjectName(QStringLiteral("%1%2").arg(QLatin1StringView(name)).arg(c.channel));
            b->setAccessibleName(QStringLiteral("%1: %2").arg(c.name, what));
            b->setChecked(!(m_settings.*left).contains(c.channel));
            connect(b, &QCheckBox::clicked, this, [this, left, ch = c.channel](bool on) {
                on ? void((m_settings.*left).remove(ch)) : void((m_settings.*left) << ch);
                m_settings.save();
                applyButtons();
            });
            grid->addWidget(b, row, column, Qt::AlignHCenter);
        };
        put(1, a.light, &Settings::noLight, "inLights", tr("All floodlights"));
        put(2, a.siren, &Settings::noSiren, "inSirens", tr("All sirens"));
        ++row;
    }
    if (row == 1) {
        delete table;
        return;
    }
    grid->addWidget(text(tr("Camera"), "muted"), 0, 0);
    grid->addWidget(text(tr("All floodlights"), "muted"), 0, 1, Qt::AlignHCenter);
    grid->addWidget(text(tr("All sirens"), "muted"), 0, 2, Qt::AlignHCenter);
    grid->setColumnStretch(3, 1);
    m_deterBox->addWidget(table);
}

void MainWindow::askPin(const QString &why, const std::function<void()> &run)
{
    if (!m_pinDialog) { // always the same one, so that it remembers how many wrong ones there were
        m_pinDialog = new QDialog(this);
        m_pinDialog->setObjectName(QStringLiteral("pinDialog"));
        m_pinDialog->setModal(true);
        auto *lock = new PinLock;
        auto *box = new QVBoxLayout(m_pinDialog);
        box->setContentsMargins(24, 18, 24, 18);
        box->addWidget(lock);
        m_pinDialog->resize(380, 230);
        connect(lock, &PinLock::opened, this, [this] {
            m_pinDialog->hide();
            if (const auto after = std::exchange(m_afterPin, {}))
                after();
        });
        connect(m_pinDialog, &QDialog::rejected, this, [this] { m_afterPin = {}; });
    }
    auto *lock = m_pinDialog->findChild<PinLock *>();
    lock->setTitle(why);
    m_pinDialog->setWindowTitle(why);
    lock->setSealed(m_settings.pin);
    lock->setPassword(devices::all().value(0).ep.password);
    lock->reset();
    m_afterPin = run;
    m_pinDialog->show();
    lock->setFocus();
}

void MainWindow::askForPin(const std::function<void(const QString &)> &keep)
{
    auto *d = new QDialog(this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setWindowTitle(tr("Settings PIN"));
    auto *form = new QFormLayout(d);
    auto *one = new QLineEdit, *two = new QLineEdit;
    for (QLineEdit *e : {one, two}) {
        e->setEchoMode(QLineEdit::Password);
        e->setMaxLength(pin::Longest);
        e->setMinimumWidth(220);
    }
    form->addRow(tr("&New PIN"), one);
    form->addRow(tr("&Confirm"), two);
    auto *hint = new QLabel(tr("Use %1 to %2 digits. If you forget your PIN, the password of the first device in your list also works.").arg(pin::Shortest).arg(pin::Longest));
    hint->setWordWrap(true);
    form->addRow(hint);
    auto *b = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto *go = b->addButton(tr("Set PIN"), QDialogButtonBox::AcceptRole);
    go->setEnabled(false);
    go->setDefault(true);
    form->addRow(b);
    const auto look = [=] { go->setEnabled(pin::valid(one->text()) && one->text() == two->text()); };
    connect(one, &QLineEdit::textChanged, d, look);
    connect(two, &QLineEdit::textChanged, d, look);
    connect(b, &QDialogButtonBox::rejected, d, &QDialog::reject);
    connect(b, &QDialogButtonBox::accepted, d, [=] {
        keep(pin::seal(one->text()));
        d->accept();
    });
    d->open();
}

void MainWindow::askForDevice(const Settings::Recorder &r, const QString &problem)
{
    m_error = problem;
    const bool isNew = !m_settings.recorder(r.number);
    auto *d = new QDialog(this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setObjectName(QStringLiteral("recorderDialog"));
    d->setWindowTitle(isNew ? tr("Add recorder or camera") : tr("Recorder or camera"));
    auto *form = new QFormLayout(d);
    if (!problem.isEmpty()) {
        auto *p = new QLabel(problem);
        p->setTextFormat(Qt::PlainText);
        p->setWordWrap(true);
        form->addRow(p);
    }
    auto *host = addAddress(form, d, r.host), *user = new QLineEdit(r.user), *password = new QLineEdit, *name = new QLineEdit(r.name);
    name->setPlaceholderText(tr("Leave empty to use its own name"));
    name->setMaxLength(40);
    password->setEchoMode(QLineEdit::Password);
    if (!isNew)
        password->setPlaceholderText(tr("Leave empty to keep the current one"));
    form->addRow(tr("&Username"), user);
    form->addRow(tr("&Password"), password);
    form->addRow(tr("&Name"), name);
    auto *trust = new QCheckBox(tr("I reset or replaced this device and trust its new certificate"));
    trust->setVisible(problem.contains(QStringLiteral("security certificate")));
    form->addRow(trust);
    auto *hint = new QLabel(inKeyring(tr("Your password is stored in your desktop's keyring."), tr("Your password is stored in Windows Credential Manager.")));
    form->addRow(hint);
    auto *b = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto *go = b->addButton(tr("Connect"), QDialogButtonBox::AcceptRole);
    go->setDefault(true);
    form->addRow(b);
    connect(b, &QDialogButtonBox::rejected, d, &QDialog::reject);
    connect(b, &QDialogButtonBox::accepted, d, [=, this] {
        const QString where = host->text().trimmed(), who = user->text().trimmed();
        if (where.isEmpty() || who.isEmpty())
            return;
        for (const auto &other : std::as_const(m_settings.recorders))
            if (other.number != r.number && !other.host.compare(where, Qt::CaseInsensitive) && other.port == r.port) {
                hint->setText(tr("%1 is already in your list.").arg(where));
                return;
            }
        Settings::Recorder n = r;
        n.name = name->text().trimmed();
        const bool same = !isNew && n.host == where && n.user == who;
        if (n.host != where || trust->isChecked())
            n.certificate.clear();
        n.host = where;
        n.user = who;
        const QString typed = password->text();
        const Device now = devices::get(r.number);
        if (typed.isEmpty() && same && now.valid() && !bc::rejected(now.ep)) { // only its name, or nothing at all
            m_settings.put(n);
            m_settings.save();
            d->accept();
            apply();
            return;
        }
        if (typed.isEmpty()) {
            if (!same || (now.valid() && bc::rejected(now.ep))) {
                hint->setText(tr("Enter the password as well."));
                return;
            }
            d->accept();
            m_settings.put(n);
            unlock(n);
            return;
        }
        n.keyring.clear();
        note(tr("Connecting to %1…").arg(n.host));
        connectTo(n, typed, true);
        d->accept();
    });
    d->open();
}

QLineEdit *MainWindow::addAddress(QFormLayout *form, QDialog *d, const QString &address)
{
    auto *host = new QLineEdit(address);
    host->setPlaceholderText(QStringLiteral("192.168.1.20"));
    host->setMinimumWidth(260);
    host->setObjectName(QStringLiteral("address"));
    auto *search = new QPushButton(tr("Find…"));
    search->setObjectName(QStringLiteral("find"));
    search->setAutoDefault(false);
    search->setToolTip(tr("Find Reolink devices on your network. Your password isn't sent"));
    connect(search, &QPushButton::clicked, this, [this, d] { findDevices(d); });
    auto *where = new QHBoxLayout;
    where->addWidget(host, 1);
    where->addWidget(search);
    auto *addressLabel = new QLabel(tr("&Address"));
    addressLabel->setBuddy(host);
    form->addRow(addressLabel, where);
    auto *found = new QListWidget;
    found->setObjectName(QStringLiteral("found"));
    found->setFixedHeight(120);
    found->setAccessibleName(tr("Devices found"));
    auto *foundText = new QLabel;
    foundText->setObjectName(QStringLiteral("foundText"));
    foundText->setWordWrap(true);
    form->addRow(found);
    form->addRow(foundText);
    form->setRowVisible(found, false);
    form->setRowVisible(foundText, false);
    connect(found, &QListWidget::itemClicked, host, [host](const QListWidgetItem *i) { host->setText(i->data(Qt::UserRole).toString()); });
    connect(found, &QListWidget::itemActivated, host, [host](const QListWidgetItem *i) { host->setText(i->data(Qt::UserRole).toString()); });
    return host;
}

// Restarting one camera

void MainWindow::restartCamera(int channel)
{
    const auto c = std::find_if(m_cams.cbegin(), m_cams.cend(), [channel](const Camera &x) { return x.channel == channel; });
    const Device d = devices::of(channel);
    if (c == m_cams.cend() || !d.valid())
        return;
    runAsync(this, [d, channel] { return care::passesRestartOn(d.ep, channel); }, [this, cam = *c, d](bool offered) {
        if (!offered) {
            restartItself(cam);
            return;
        }
        auto *box = new QMessageBox(QMessageBox::Question, tr("Restart %1?").arg(cam.name), tr("%1 will be offline and won't record for a minute or two. Your other cameras aren't affected.").arg(cam.name), QMessageBox::Cancel, this);
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->setObjectName(QStringLiteral("restartBox"));
        box->setTextFormat(Qt::PlainText);
        auto *yes = box->addButton(tr("Restart"), QMessageBox::AcceptRole);
        box->setDefaultButton(QMessageBox::Cancel);
        connect(box, &QMessageBox::buttonClicked, this, [this, yes, cam, d](QAbstractButton *b) {
            if (b != yes)
                return;
            runAsync(this, [d, ch = cam.channel] {
                care::restartCamera(d.ep, ch);
                return true;
            }, [this, cam](bool) { note(tr("%1 is restarting. It should be back in a minute or two.").arg(cam.name)); }, [this](const QString &e) { note(tr("That didn't work. %1").arg(e)); });
        });
        box->open();
    }, [this](const QString &e) { note(e); });
}

void MainWindow::restartItself(const Camera &c)
{
    const Settings::Way before = m_settings.direct.value(c.channel, {{}, QStringLiteral("admin")});
    auto *d = new QDialog(this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setObjectName(QStringLiteral("restartDialog"));
    d->setWindowTitle(tr("Restart %1").arg(c.name));
    auto *form = new QFormLayout(d);
    auto *what = new QLabel(tr("Your recorder can't restart its cameras, so ReoStation has to contact %1 directly. Enter the camera's own address and password. The password may be different from the recorder's.\n\n%1 will be offline and won't record for a minute or two.").arg(c.name));
    what->setTextFormat(Qt::PlainText);
    what->setWordWrap(true);
    what->setMinimumWidth(440);
    what->setMinimumHeight(what->heightForWidth(440)); // a form gives a label too little otherwise
    form->addRow(what);
    auto *host = addAddress(form, d, before.host), *user = new QLineEdit(before.user), *password = new QLineEdit;
    d->setProperty("which", c.name);
    password->setEchoMode(QLineEdit::Password);
    if (!before.host.isEmpty())
        password->setPlaceholderText(tr("Leave empty to use the saved one"));
    form->addRow(tr("&Username"), user);
    form->addRow(tr("&Password"), password);
    auto *keep = new QCheckBox(inKeyring(tr("Remember these (the password goes in your desktop's keyring)"), tr("Remember these (the password goes in Windows Credential Manager)")));
    keep->setChecked(true);
    form->addRow(keep);
    auto *hint = new QLabel;
    hint->setObjectName(QStringLiteral("restartHint"));
    hint->setTextFormat(Qt::PlainText);
    hint->setWordWrap(true);
    form->addRow(hint);
    auto *b = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto *go = b->addButton(tr("Restart"), QDialogButtonBox::AcceptRole);
    go->setObjectName(QStringLiteral("restartGo"));
    go->setAutoDefault(false);
    form->addRow(b);
    connect(b, &QDialogButtonBox::rejected, d, &QDialog::reject);
    connect(b, &QDialogButtonBox::accepted, d, [=, this] {
        const QString address = host->text().trimmed(), who = user->text().trimmed(), typed = password->text();
        if (address.isEmpty() || who.isEmpty() || (typed.isEmpty() && (address != before.host || who != before.user))) {
            hint->setText(tr("Enter the address, username and password."));
            return;
        }
        for (const auto &r : std::as_const(m_settings.recorders))
            if (!r.host.compare(address, Qt::CaseInsensitive) && devices::numberOf(c.channel) == r.number) {
                hint->setText(tr("That's the recorder's address. Enter the camera's own address."));
                return;
            }
        go->setEnabled(false);
        hint->setText(tr("Contacting the camera…"));
        runAsync(d, [=, uid = c.uid, save = keep->isChecked()] {
            bc::Endpoint ep;
            ep.host = address.section(u':', 0, 0);
            if (const int port = address.section(u':', 1).toInt(); port > 0 && port < 65536)
                ep.port = quint16(port);
            ep.user = who;
            QString error;
            const auto entry = secrets::forDevice(address, who);
            ep.password = typed.isEmpty() ? secrets::lookup(entry, &error) : typed;
            if (ep.password.isEmpty())
                throw bc::Error(error.isEmpty() ? QStringLiteral("No password is saved for this camera. Enter it to restart the camera.") : error);
            if (!typed.isEmpty())
                bc::setRejected(ep, false); // it gets one try
            care::restartDirectly(ep, uid);
            if (save && !typed.isEmpty() && !Settings::readOnly)
                secrets::store(entry, QStringLiteral("ReoStation: ") + address, typed, &error);
            return true;
        }, [=, this](bool) {
            if (keep->isChecked()) {
                m_settings.direct[c.channel] = {address, who};
                m_settings.save();
            }
            note(tr("%1 is restarting. It should be back in a minute or two.").arg(c.name));
            d->accept();
        }, [=](const QString &e) {
            go->setEnabled(true);
            hint->setText(e);
        });
    });
    d->open();
}

void MainWindow::findDevices(QWidget *d)
{
    auto *host = d->findChild<QLineEdit *>(QStringLiteral("address"));
    auto *list = d->findChild<QListWidget *>(QStringLiteral("found"));
    auto *text = d->findChild<QLabel *>(QStringLiteral("foundText"));
    auto *button = d->findChild<QPushButton *>(QStringLiteral("find"));
    auto *form = qobject_cast<QFormLayout *>(d->layout());
    QStringList known;
    for (const auto &r : std::as_const(m_settings.recorders))
        known << r.host;
    known << host->text();
    const QStringList nets = find::networks(known);
    form->setRowVisible(list, false);
    form->setRowVisible(text, true);
    if (nets.isEmpty()) {
        text->setText(tr("ReoStation couldn't find a home network to search. Enter the address instead."));
        return;
    }
    QStringList names;
    for (const QString &n : nets)
        names << n + QStringLiteral(".x");
    button->setEnabled(false);
    text->setText(tr("Searching %1…").arg(names.join(QStringLiteral(", "))));
    QPointer<QWidget> open(d);
    auto gone = std::make_shared<std::atomic<bool>>(false);
    connect(d, &QObject::destroyed, this, [gone] { *gone = true; });
    runAsync(d, [nets, gone] { return find::devices(nets, [gone](double) { return !*gone && !NvrHttp::closing; }); }, [=](const QStringList &all) {
        button->setEnabled(true);
        list->clear();
        for (const QString &a : all) {
            auto *i = new QListWidgetItem(known.mid(0, known.size() - 1).contains(a) ? tr("%1  (already added)").arg(a) : a, list);
            i->setData(Qt::UserRole, a);
        }
        form->setRowVisible(list, !all.isEmpty());
        text->setText((all.isEmpty() ? tr("No Reolink devices found on %1.") : d->property("which").isValid() ? tr("Found on %1. Devices don't show their names here, but ReoStation makes sure it's %2 before restarting it.").arg(QStringLiteral("%1"), d->property("which").toString()) : tr("Found on %1. Click one to use its address. You don't need to add cameras that are connected to a recorder.")).arg(names.join(QStringLiteral(", ")))
                      + u' ' + tr("Not listed? If it's on another network, enter the start of its address, such as 192.168.20, and click Find again."));
    }, [=](const QString &e) {
        button->setEnabled(true);
        text->setText(e);
    });
}

static const QString kWebOff = QStringLiteral("web access is off");

void MainWindow::askForWeb(const Settings::Recorder &r, const QString &password)
{
    auto *box = new QMessageBox(QMessageBox::Question, tr("Turn on web access?"),
                                tr("ReoStation connected to %1, but its web access is turned off. That's normal for new Reolink cameras. ReoStation needs encrypted web access (HTTPS) for settings and the calendar.\n\nTurn it on? Nothing else on the device changes, and you can turn it off again in the Reolink app.").arg(r.host),
                                QMessageBox::Cancel, this);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setObjectName(QStringLiteral("webOff"));
    box->setTextFormat(Qt::PlainText);
    auto *yes = box->addButton(tr("Turn on HTTPS"), QMessageBox::AcceptRole);
    connect(box, &QMessageBox::buttonClicked, this, [=, this](QAbstractButton *b) {
        if (b != yes) {
            askForDevice(r, {});
            return;
        }
        note(tr("Turning on web access…"));
        runAsync(this, [ep = r.endpoint(password)] {
            NvrHttp::openWeb(ep);
            QThread::sleep(4); // its web server needs a moment
            return true;
        }, [=, this](bool) { connectTo(r, password, true); }, [=, this](const QString &e) { askForDevice(r, e); });
    });
    box->open();
}

void MainWindow::connectTo(Settings::Recorder r, const QString &password, bool asked, int attempt)
{
    const bc::Endpoint ep = r.endpoint(password);
    if (asked) {
        bc::setRejected(ep, false); // typed just now, so it gets one try
        attempt = ++m_attempts;
        if (m_links.contains(r.number))
            m_links[r.number].attempt = attempt;
    }
    struct Found {
        QList<Camera> cams;
        QByteArray cert;
        QString model, warning;
        bool single = false;
    };
    if (!asked)
        m_links[r.number].waiting = true;
    runAsync(this, [ep, r, asked] {
        NvrHttp http(ep, r.certificate);
        Found f;
        try {
            const auto a = http.about();
            f.single = a.single;
            f.model = a.single && !a.name.isEmpty() ? a.name : a.model;
        } catch (const NvrHttp::Refused &) {
            throw;
        } catch (const NvrHttp::CertificateChanged &) { // something answers, but not what was there before
            throw;
        } catch (const bc::Rejected &) {
            throw;
        } catch (const bc::Outdated &) {
            throw;
        } catch (const bc::Error &) {
            // Perhaps only the web access is off, as it is on new cameras.
            if (asked) {
                bool there = false;
                try {
                    bc::Session s(ep);
                    s.login();
                    there = true;
                } catch (const bc::Outdated &) {
                    throw;
                } catch (const std::exception &) {
                }
                if (there)
                    throw bc::Error(kWebOff);
            }
            throw;
        }
        f.cams = http.cameras();
        f.cert = http.certificate();
        if (asked && !secrets::store(r.keyringEntry(), QStringLiteral("ReoStation: ") + r.host, ep.password, &f.warning) && f.warning.isEmpty())
            f.warning = QStringLiteral("Couldn't save the password.");
        return f;
    }, [=, this](const Found &f) mutable {
        if (asked ? m_links.contains(r.number) && m_links[r.number].attempt != attempt : !isCurrent(r.number, attempt)) // taken out, or changed, meanwhile
            return;
        m_error.clear();
        const auto *before = m_settings.recorder(r.number);
        if (before && before->host != r.host) { // those were other cameras
            m_settings.alerts.kinds.removeIf([&](const auto &i) { return devices::numberOf(i.key()) == r.number; });
            m_alertSettings->setRules(m_settings.alerts);
        }
        // Only what is about the recorder: the rest may have changed while connecting.
        r.certificate = f.cert;
        m_settings.put(r);
        m_settings.save();
        Link &l = m_links[r.number];
        l = {};
        l.attempt = attempt;
        l.ready = true;
        l.model = f.model;
        l.single = f.single;
        l.cams = f.cams;
        for (Camera &c : l.cams)
            c.channel += devices::base(r.number);
        if (DoorWatch *door = m_doors.value(r.number))
            door->stop(); // it may have listened to another one
        if (const bc::Endpoint old = devices::get(r.number).ep; old.host != ep.host || old.port != ep.port || old.user != ep.user || old.password != ep.password)
            liveline::hurry(old);
        devices::set({r.number, ep, f.cert, r.name.isEmpty() ? f.model : r.name, f.single});
        if (f.single && !r.name.isEmpty() && l.cams.size() == 1)
            l.cams.first().name = r.name;
        if (!f.warning.isEmpty())
            note(f.warning);
        settle(asked);
    }, [=, this](const QString &e) {
        if (asked && e == kWebOff) {
            askForWeb(r, password);
            return;
        }
        if (asked) {
            if (m_links.contains(r.number))
                m_links[r.number].waiting = false;
            askForDevice(r, e);
            return;
        }
        if (!isCurrent(r.number, attempt))
            return;
        Link &l = m_links[r.number];
        l.waiting = l.ready = false;
        l.needsUser = bc::rejected(ep);
        l.error = e;
        logbook::add(QStringLiteral("connect"), e);
        settle(false);
    });
}

QStringList MainWindow::unreachable() const
{
    QStringList out;
    for (auto i = m_links.cbegin(); i != m_links.cend(); ++i)
        if (!i->ready && !i->waiting)
            if (const auto *r = m_settings.recorder(i.key()))
                out << (r->name.isEmpty() ? r->host : r->name);
    return out;
}

void MainWindow::settle(bool now)
{
    fillRecorders();
    bool waiting = false, ready = false;
    for (const Link &l : std::as_const(m_links)) {
        waiting |= l.waiting;
        ready |= l.ready;
    }
    if (waiting && !now) {
        // The others need not wait long for one that is off.
        if (ready && !m_settle->isActive())
            m_settle->start(4000);
        return;
    }
    if (!ready) {
        if (waiting)
            return;
        if (m_alone && std::none_of(m_links.cbegin(), m_links.cend(), [](const Link &l) { return l.needsUser || l.error.contains(QStringLiteral("security certificate")) || l.error.contains(QStringLiteral("outdated encryption")); })) {
            // After a power cut the recorder may need longer than this computer, and nobody may be there for a question.
            note(tr("Can't reach %1. ReoStation will keep trying.").arg(unreachable().join(QStringLiteral(", "))));
            m_retry->start();
            return;
        }
        const auto open = findChildren<QDialog *>(QStringLiteral("recorderDialog"));
        for (auto i = m_links.cbegin(); i != m_links.cend(); ++i)
            if (const auto *r = m_settings.recorder(i.key()); r && !m_shown && !m_resting && std::none_of(open.begin(), open.end(), [](QDialog *d) { return d->isVisible(); })) {
                askForDevice(*r, i->error);
                break;
            }
        m_retry->start();
        return;
    }
    m_settle->stop();
    QSet<int> there;
    for (auto i = m_links.cbegin(); i != m_links.cend(); ++i)
        if (i->ready)
            there << i.key();
    if (now || !m_shown || there != m_applied) { // or nothing is new, and what is open stays as it is
        // A recorder that turns up late must not take away what someone is looking at, or typing.
        const bool busy = m_pages->currentWidget() == m_setup ? m_setup->changes() > 0 || QApplication::activeModalWidget() : m_pages->currentWidget() != m_live;
        if (m_shown && !now && busy && !m_resting) {
            m_applyLater = true;
            return;
        }
        apply();
    }
    const QStringList gone = waiting ? QStringList() : unreachable();
    if (gone.isEmpty())
        m_missing.clear();
    else
        m_retry->start();
    if (!gone.isEmpty() && gone != m_missing) {
        m_missing = gone;
        note(tr("Can't reach %1. ReoStation will keep trying.").arg(gone.join(QStringLiteral(", "))));
    }
}

void MainWindow::retry()
{
    bool any = false;
    const auto all = m_settings.recorders;
    for (const auto &r : all)
        if (const Link l = m_links.value(r.number); !l.ready && !l.waiting && !l.needsUser) {
            any = true;
            unlock(r);
        }
    if (!any)
        m_retry->stop();
}

void MainWindow::gather()
{
    m_cams.clear();
    QStringList names;
    for (const Link &l : std::as_const(m_links))
        if (l.ready) {
            m_cams += l.cams;
            for (const Camera &c : l.cams)
                names << c.name;
        }
    for (const auto &r : std::as_const(m_settings.recorders))
        names << r.name;
    if (!std::ranges::all_of(names, [this](const QString &n) { return n.trimmed().isEmpty() || m_settings.reportNames.contains(n); })) {
        m_settings.remember(names);
        m_settings.save();
    }
    // Two front doors: in lists, alerts and file names it has to be clear which.
    QHash<QString, QSet<int>> on;
    for (const Camera &c : std::as_const(m_cams))
        on[c.name] << devices::numberOf(c.channel);
    for (Camera &c : m_cams)
        if (const Device d = devices::of(c.channel); on.value(c.name).size() > 1)
            c.name += QStringLiteral(" (%1)").arg(d.single ? d.ep.host : d.name);
}

static QString addressOf(const Device &d) { return QStringLiteral("%1:%2").arg(d.ep.host).arg(d.ep.port); }

// Shows what the recorders in reach have.
void MainWindow::apply()
{
    m_applyLater = false;
    QStringList names;
    for (auto i = m_links.cbegin(); i != m_links.cend(); ++i) {
        if (!i->ready)
            continue;
        // Two of the same model need telling apart.
        Device d = devices::get(i.key());
        const auto *r = m_settings.recorder(i.key());
        d.name = r && !r->name.isEmpty() ? r->name : i->model;
        if (names.contains(d.name))
            d.name += QStringLiteral(" (%1)").arg(d.ep.host);
        names << d.name;
        devices::set(d);
    }
    gather();
    m_applied.clear();
    for (auto i = m_links.cbegin(); i != m_links.cend(); ++i)
        if (i->ready)
            m_applied << i.key();
    m_presence->start(presenceMs);
    const auto all = devices::all();
    const int shown = all.isEmpty() || devices::get(m_recorder->number()).valid() ? m_recorder->number() : all.first().number;
    m_section->setVisible(all.size() < 2); // their names are headings enough
    for (RecorderCard *c : std::as_const(m_cards)) {
        c->run(false); // before the new ones ask
        c->deleteLater();
    }
    m_cards.clear();
    for (const Device &d : all) {
        auto *c = new RecorderCard(d.number, all.size() > 2);
        c->setName(d.name, d.single);
        connect(c, &QPushButton::clicked, this, [this, number = d.number] { showRecorder(number); });
        connect(c, &RecorderCard::loaded, this, [this, number = d.number](const RecorderLoad &l) {
            if (m_recorder->number() == number)
                m_recorder->setLoad(l);
        });
        m_cards << c;
    }
    if (m_cards.isEmpty()) {
        m_cards << new RecorderCard(-1, false);
        connect(m_cards.first(), &QPushButton::clicked, this, [this] { showRecorder(); });
    }
    for (RecorderCard *c : std::as_const(m_cards)) {
        m_cardBox->addWidget(c);
        c->run(!m_resting);
    }
    m_list->setCameras(m_cams);
    m_folder->setText(m_settings.clipFolder);
    m_setup->setCameras(firstLenses(m_cams));
    updateWatch();
    m_able.clear();
    m_alertSettings->setCameras(firstLenses(m_cams), {});
    m_groupingSettings->setCameras(firstLenses(m_cams), {});
    tellLabels(0, 0, -1);
    for (const Device &d : all) // the page about the recorder asks for that of the first one anyway
        if (const QString at = addressOf(d); d.number != shown && !m_clocksAsked.contains(at)) {
            m_clocksAsked << at;
            askClock(d.number);
        }
    runAsync(this, [all] {
        QHash<int, int> able;
        for (const Device &d : all)
            try {
                const auto one = NvrHttp(d.ep, d.cert).recognises();
                for (auto i = one.begin(); i != one.end(); ++i)
                    able[i.key() + devices::base(d.number)] = *i;
            } catch (const bc::Error &) { // then every camera on it is taken to know everything
            }
        return able;
    }, [this, count = m_cams.size()](const QHash<int, int> &able) {
        if (count != m_cams.size())
            return;
        m_able = able;
        m_alertSettings->setCameras(firstLenses(m_cams), able);
        m_groupingSettings->setCameras(firstLenses(m_cams), able);
        m_events->setRecognises(able);
        readLabels();
    }, [](const QString &) {});
    if (!all.isEmpty())
        m_recorder->setDevice(devices::get(shown), firstLenses(m_cams));
    m_live->setCameras(m_cams);
    m_playback->setCameras(m_cams);
    m_events->setCameras(firstLenses(m_cams));
    m_recent->setCameras(firstLenses(m_cams));
    for (auto i = m_windows.cbegin(); i != m_windows.cend(); ++i) {
        const auto c = std::find_if(m_cams.cbegin(), m_cams.cend(), [&](const Camera &x) { return x.channel == i.key(); });
        if (*i)
            c == m_cams.cend() ? void((*i)->close()) : (*i)->setCamera(*c);
    }
    fillRecorders();
    if (m_resting) // in the tray: no video
        m_pages->setCurrentWidget(m_live);
    else if (m_pages->currentWidget() == m_setup && m_shown)
        updateList();
    else
        showLive();
    m_shown = true;
    if (!m_toastRun)
        m_toast->hide();
}

void MainWindow::askClock(int number)
{
    const Device d = devices::get(number);
    if (d.valid())
        runAsync(this, [d] { return NvrHttp(d.ep, d.cert).ahead(); }, [this, number](qint64 ahead) { clockSeen(number, ahead); },
                 [this, at = addressOf(d)](const QString &) { m_clocksAsked.remove(at); }); // its page says why, once opened
}

// Its times are shown as they come. What happens "now" is looked for by its clock, see devices::now().
void MainWindow::clockSeen(int number, qint64 ahead)
{
    const Device d = devices::get(number);
    if (!d.valid())
        return;
    const bool back = ahead < devices::ahead(devices::base(number)) - 5;
    devices::setAhead(number, ahead);
    if (back)
        m_events->clockSetBack(number);
    if (qAbs(ahead) <= 30) { // or is right again
        m_clocks.remove(number);
        m_clocksTold.remove(addressOf(d));
        m_clockLooks.remove(number);
        return;
    }
    if (int &looks = m_clockLooks[number]; looks < 2) // a time server may be about to put it right
        QTimer::singleShot(looks++ ? 300'000 : 60'000, this, [this, number] { askClock(number); });
    if (m_clocksTold.contains(addressOf(d)))
        return;
    m_clocksTold << addressOf(d);
    m_clocks[number] = ahead;
    tellClocks();
}

void MainWindow::tellClocks()
{
    m_clocks.removeIf([](const auto &i) { return !devices::get(i.key()).valid(); });
    if (m_clocks.isEmpty() || m_resting)
        return;
    if (m_toast->isVisible()) { // after what is there to read now
        QTimer::singleShot(1000, this, &MainWindow::tellClocks);
        return;
    }
    const auto off = std::exchange(m_clocks, {});
    QStringList names;
    for (auto i = off.begin(); i != off.end(); ++i)
        names << devices::get(i.key()).name;
    names.sort();
    note(names.size() == 1 ? tr("The clock of %1 is %2, so times may not match. Check it in Settings, under Clock.").arg(names.first(), clockText(*off.begin()))
                           : tr("The clocks of %1 don't match this computer, so times may be off. Check them in Settings, under Clock.").arg(names.join(QStringLiteral(", "))),
         tr("Open settings"), [this, number = *std::min_element(off.keyBegin(), off.keyEnd())] {
             showSettings();
             if (m_pages->currentWidget() == m_setup)
                 m_setup->open(SettingsPage::recorder(number));
         });
}

void MainWindow::setGroups(const QList<CameraGroup> &all)
{
    m_settings.groups = all;
    m_live->setGroups(all);
    m_playback->setGroups(all);
    m_events->setGroups(all);
    m_recent->setGroups(all);
}

void MainWindow::saveGroup(const QSet<int> &cameras, const QString &name)
{
    QStringList names;
    for (const Camera &c : std::as_const(m_cams))
        if (cameras.contains(c.channel))
            names << c.name;
    groups::ask(this, m_settings.groups, name, names, [this, cameras](const QString &name) {
        auto all = m_settings.groups;
        groups::put(all, name, cameras);
        setGroups(all);
        m_settings.save();
        note(tr("Saved the group “%1”. You can pick it on the other pages, too").arg(name));
    });
}

void MainWindow::editGroups()
{
    groups::edit(this, m_settings.groups, firstLenses(m_cams), [this](const QList<CameraGroup> &all) {
        setGroups(all);
        m_settings.save();
    });
}

void MainWindow::removeDevice(int number)
{
    m_settings.remove(number);
    groups::forget(m_settings.groups, number);
    setGroups(m_settings.groups);
    m_settings.alerts.kinds.removeIf([number](const auto &i) { return devices::numberOf(i.key()) == number; });
    m_alertSettings->setRules(m_settings.alerts);
    m_settings.save();
    if (DoorWatch *door = m_doors.take(number))
        delete door;
    m_links.remove(number);
    m_playback->leave();
    m_events->leave();
    m_live->setActive(false);
    for (auto i = m_windows.cbegin(); i != m_windows.cend(); ++i)
        if (*i && devices::numberOf(i.key()) == number)
            delete *i;
    liveline::hurry(devices::get(number).ep);
    m_clocksAsked.remove(addressOf(devices::get(number)));
    devices::remove(number);
    apply();
}

// The list of recorders in the settings.
void MainWindow::fillRecorders()
{
    while (QLayoutItem *i = m_recorderRows->takeAt(0)) {
        if (QWidget *w = i->widget())
            w->deleteLater();
        delete i;
    }
    for (const auto &r : std::as_const(m_settings.recorders)) {
        const Link l = m_links.value(r.number);
        auto *w = new QWidget;
        auto *row = new QHBoxLayout(w);
        row->setContentsMargins(0, 0, 0, 0);
        const auto text = [](const QString &t, const char *kind) {
            auto *x = new QLabel(t);
            x->setTextFormat(Qt::PlainText);
            x->setObjectName(QString::fromLatin1(kind));
            return x;
        };
        int online = 0;
        for (const Camera &c : firstLenses(l.cams))
            online += c.online;
        row->addWidget(text(!r.name.isEmpty() ? r.name : l.model.isEmpty() ? tr("Recorder") : l.model, "name"));
        row->addWidget(text(QStringLiteral("%1  ·  %2").arg(r.host, l.ready ? l.single ? tr("Standalone camera") : tr("%1 cameras").arg(online) : l.waiting ? tr("Connecting…") : tr("Not reachable")), "muted"), 1);
        if (!l.ready && !l.error.isEmpty())
            w->setToolTip(theme::tip(l.error));
        auto *edit = new QPushButton(tr("Change…")), *gone = new QPushButton(tr("Remove…"));
        edit->setProperty("recorder", r.number);
        gone->setProperty("removeRecorder", r.number);
        connect(edit, &QPushButton::clicked, this, [this, r] { askForDevice(r, {}); });
        connect(gone, &QPushButton::clicked, this, [this, r, l] {
            auto *box = new QMessageBox(QMessageBox::Question, l.single ? tr("Remove this camera?") : tr("Remove this recorder?"),
                                        (l.single ? tr("This removes %1 from ReoStation. Nothing changes on the camera, and its password stays saved.") : tr("This removes %1 and its cameras from ReoStation. Nothing changes on the recorder, and its password stays saved.")).arg(r.host), QMessageBox::Cancel, this);
            box->setAttribute(Qt::WA_DeleteOnClose);
            box->setTextFormat(Qt::PlainText);
            auto *yes = box->addButton(tr("Remove"), QMessageBox::AcceptRole);
            box->setDefaultButton(QMessageBox::Cancel);
            connect(box, &QMessageBox::buttonClicked, this, [this, yes, number = r.number](QAbstractButton *b) {
                if (b == yes)
                    removeDevice(number);
            });
            box->open();
        });
        row->addWidget(edit);
        row->addWidget(gone);
        m_recorderRows->addWidget(w);
    }
    if (m_settings.recorders.isEmpty()) {
        auto *none = new QLabel(tr("None yet"));
        none->setObjectName(QStringLiteral("muted"));
        m_recorderRows->addWidget(none);
    }
}

void MainWindow::openCut(const QList<int> &channels, const QDateTime &from, const QDateTime &to)
{
    if ((m_cut->isOpen() ? m_cut->changed() : CutPage::hasSaved())
        && QMessageBox::question(this, tr("Start a new cut?"), tr("This replaces the cut you were working on. Videos and clips you've already saved aren't affected."),
                                 QMessageBox::Ok | QMessageBox::Cancel) != QMessageBox::Ok)
        return;
    QList<Camera> cams;
    for (int ch : channels)
        for (const Camera &c : std::as_const(m_cams))
            if (c.channel == ch)
                cams << c;
    m_events->leave();
    m_playback->leave(); // its places at the recorder are needed
    if (const QString problem = m_cut->open(cams, from, to); !problem.isEmpty()) {
        note(problem);
        showPlayback(-1);
        return;
    }
    showCut();
}

void MainWindow::resumeCut()
{
    CutPage::touch();
    if (!m_cut->restore())
        note(tr("Your last cut can no longer be opened."));
    showCut();
}

void MainWindow::showCut()
{
    if (!leaveSettings())
        return;
    // One that is being fetched isn't on disk yet. What nobody touched for a day doesn't come up by itself any more.
    const auto saved = CutPage::saved();
    if (m_cut->isOpen() && m_cut->ready() && saved && !saved->fresh())
        m_cut->putAway();
    if (!m_cut->isOpen() && saved && saved->fresh())
        m_cut->restore();
    m_events->leave();
    m_live->setActive(false);
    m_playback->leave();
    if (!m_cut->isOpen())
        m_editorStart->refresh();
    m_pages->setCurrentWidget(m_cut->isOpen() ? static_cast<QWidget *>(m_cut) : m_editorStart);
    m_pages->currentWidget()->setFocus();
    updateList();
}

void MainWindow::showLive()
{
    if (!leaveSettings())
        return;
    if (m_applyLater) {
        m_events->leave();
        m_cut->leave();
        m_playback->leave();
        m_pages->setCurrentWidget(m_live);
        apply(); // comes back here
        return;
    }
    m_events->leave();
    m_cut->leave();
    m_playback->leave();
    m_pages->setCurrentWidget(m_live);
    m_live->setActive(true);
    m_pages->setFocus();
    updateList();
}

void MainWindow::showPlayback(int channel)
{
    if (m_cams.isEmpty())
        return;
    if (!leaveSettings())
        return;
    m_events->leave();
    m_cut->leave();
    m_live->setActive(false);
    m_pages->setCurrentWidget(m_playback);
    QList<int> cams = m_playback->channels(); // come back to what was on screen
    if (channel >= 0)
        cams = {channel};
    else if (cams.isEmpty())
        cams = {m_cams.first().channel};
    m_playback->showCameras(cams);
    m_playback->setFocus();
    updateList();
}

void MainWindow::showEvents()
{
    if (m_cams.isEmpty() || m_pages->currentWidget() == m_events || !leaveSettings()) {
        updateList();
        return;
    }
    m_cut->leave();
    m_live->setActive(false);
    m_playback->leave();
    m_pages->setCurrentWidget(m_events);
    m_events->enter();
    m_events->list()->setFocus();
    updateList();
}

void MainWindow::showRecorder(int number)
{
    if (!leaveSettings())
        return;
    m_events->leave();
    m_cut->leave();
    if (!m_cams.isEmpty()) {
        m_live->setActive(false);
        m_playback->leave();
        m_pages->setCurrentWidget(m_recorder);
        const Device d = number < 0 ? devices::all().value(0) : devices::get(number);
        if (d.valid() && d.number != m_recorder->number())
            m_recorder->setDevice(d, firstLenses(m_cams));
        for (const RecorderCard *c : std::as_const(m_cards))
            if (c->number() == m_recorder->number())
                m_recorder->setLoad(c->load());
        m_recorder->refresh();
    }
    updateList();
}

void MainWindow::showSettings()
{
    m_events->leave();
    m_cut->leave();
    m_live->setActive(false);
    m_playback->leave();
    if (m_pages->currentWidget() != m_setup) {
        m_pages->setCurrentWidget(m_setup);
        const int open = m_live->maximised();
        m_setup->lock();
        m_setup->open(open >= 0 ? devices::firstLens(open) : int(SettingsPage::Program));
    }
    updateList();
}

void MainWindow::report()
{
    diagnostics::State s;
    s.settings = m_settings;
    // Not m_cams: there, some have their recorder's name behind their own.
    for (const Link &l : std::as_const(m_links))
        s.cameras += l.cams;
    s.facts << m_live->describe();
    for (const Link &l : std::as_const(m_links))
        if (!l.ready && !l.error.isEmpty())
            s.problems << l.error;
    auto *d = new ReportDialog(s, this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->open();
}

// Once a day, and only if that is turned on. What goes wrong is not worth a message.
void MainWindow::lookForUpdate()
{
    const QDateTime now = QDateTime::currentDateTime();
    if (!m_settings.checkUpdates || (m_settings.checkedUpdates.isValid() && m_settings.checkedUpdates <= now && m_settings.checkedUpdates.secsTo(now) < 86400))
        return;
    m_settings.checkedUpdates = now;
    m_settings.save();
    runAsync(this, [] { return updates::latest(); }, [this](const updates::Release &r) {
        if (!updates::newer(r.version, QStringLiteral(REOSTATION_VERSION)))
            return;
        m_about->show(r);
        if (m_settings.toldUpdate == r.version)
            return;
        m_settings.toldUpdate = r.version;
        m_settings.save();
        const QString text = tr("ReoStation %1 is available").arg(r.version);
        const auto open = [this] {
            toFront();
            showAbout();
        };
        inFront() ? note(text, tr("Show"), open) : notify(5'000'000, text, tr("Open the About page to see how to update."), tr("Show"), -1, open);
    }, [](const QString &) {});
}

QString MainWindow::helpTopic() const
{
    const QWidget *page = m_pages->currentWidget();
    if (m_settings.recorders.isEmpty())
        return QStringLiteral("connect");
    if (page == m_live)
        return m_live->editor() && m_live->editor()->isVisible() ? QStringLiteral("layouts") : m_live->maximised() >= 0 ? QStringLiteral("talk") : QStringLiteral("live");
    if (page == m_playback)
        return QStringLiteral("recordings");
    if (page == m_events)
        return QStringLiteral("events");
    if (page == m_cut || page == m_editorStart)
        return QStringLiteral("cutting");
    if (page == m_recorder)
        return QStringLiteral("recorder");
    if (page == m_setup)
        return m_setup->opened() == SettingsPage::Program ? QStringLiteral("settings") : m_setup->opened() < 0 ? QStringLiteral("recorder") : QStringLiteral("camera-settings"); // every recorder has a number below 0
    return QStringLiteral("overview");
}

void MainWindow::setHelp(bool on)
{
    if (on && m_pages->currentWidget() == m_helpPage) // it is all there already
        on = false;
    if (on) {
        if (m_full)
            setFull(false);
        m_helpFor = helpTopic();
        m_help->showTopic(m_helpFor);
        m_helpTimer->start();
    } else {
        m_helpTimer->stop();
    }
    m_help->setVisible(on);
    m_helpButton->setChecked(on || m_pages->currentWidget() == m_helpPage);
    applySidebars();
    placeHelp();
}

// In the place of recent alerts, opposite the navigation. The page makes room as far as it can; the rest of it is covered.
void MainWindow::placeHelp()
{
    const int gap = m_full ? 0 : kGap;
    const Qt::Edge edge = m_alerts->edge();
    int page = 0;
    m_helpRoom = 0;
    if (helpOpen()) {
        const QWidget *all = centralWidget();
        Sidebar::style(m_help, "side", edge);
        m_help->setGeometry(edge == Qt::LeftEdge ? 0 : all->width() - HelpPanel::Width, 0, HelpPanel::Width, all->height());
        m_help->raise();
        page = qMax(560, m_pages->currentWidget()->minimumSizeHint().width());
        m_helpRoom = qBound(0, all->width() - m_nav->width() - 2 * gap - page, HelpPanel::Width);
        if (m_toast->isVisible())
            m_toast->raise();
    }
    m_pages->setMinimumWidth(page); // of this page only, or the widest of them would make the window grow
    if (const QMargins m(gap + (edge == Qt::LeftEdge ? m_helpRoom : 0), gap, gap + (edge == Qt::RightEdge ? m_helpRoom : 0), gap); m_content->contentsMargins() != m)
        m_content->setContentsMargins(m);
}

void MainWindow::showHelp(const QString &topic)
{
    if (!leaveSettings())
        return;
    setHelp(false);
    m_events->leave();
    m_cut->leave();
    m_live->setActive(false);
    m_playback->leave();
    m_helpPage->open(topic);
    m_pages->setCurrentWidget(m_helpPage);
    m_helpPage->searchBox()->setFocus();
    updateList();
}

void MainWindow::showAbout()
{
    if (!leaveSettings())
        return;
    m_events->leave();
    m_cut->leave();
    m_live->setActive(false);
    m_playback->leave();
    m_pages->setCurrentWidget(m_about);
    updateList();
}

bool MainWindow::leaveSettings()
{
    if (m_pages->currentWidget() != m_setup)
        return true;
    if (m_setup->leave()) {
        m_setup->lock();
        return true;
    }
    updateList(); // the button just pressed goes back up
    return false;
}

void MainWindow::openSave(const QList<int> &channels, const QDateTime &from, const QDateTime &to)
{
    offerSave(m_cams, channels, from, to, QDeadlineTimer(0), {});
}

// What was recorded up to this moment. The device finds it by its own clock, which may be off by any amount.
void MainWindow::saveLast(int channel, int seconds)
{
    const QDateTime now = QDateTime::currentDateTime();
    const QDeadlineTimer ready(5000); // the newest video isn't always there at once
    runAsync(this, [d = devices::of(channel)] { return NvrHttp(d.ep, d.cert).ahead(); }, [=, this](qint64 ahead) {
        QList<Camera> same; // another recorder's clock can say something else
        for (const Camera &c : std::as_const(m_cams))
            if (devices::numberOf(c.channel) == devices::numberOf(channel))
                same << c;
        const QDateTime to = devices::moved(now, ahead);
        offerSave(same, {channel}, to.addSecs(-seconds), to, ready, cameraName(channel));
    }, [this](const QString &e) { note(e); });
}

void MainWindow::offerSave(const QList<Camera> &offered, const QList<int> &channels, const QDateTime &from, const QDateTime &to, const QDeadlineTimer &ready, const QString &name)
{
    auto *d = new SaveDialog(offered, channels, from, to, m_settings.clipFolder, this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setReady(ready);
    d->titleEdit()->setText(name); // so that Enter is enough
    d->titleEdit()->selectAll();
    connect(d, &SaveDialog::saved, this, [this](const QString &dir, const QString &warning) {
        if (!warning.isEmpty())
            QMessageBox::warning(this, tr("Some video is missing"),
                                 tr("The recorder sent less video than you selected. There may be a gap in the recording.\n\n%1").arg(warning));
        note(tr("Saved to %1").arg(dir), tr("Open folder"), [dir] { QDesktopServices::openUrl(QUrl::fromLocalFile(dir)); });
    });
    d->open();
}
