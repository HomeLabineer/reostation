#include "MainWindow.h"
#include "AboutPage.h"
#include "Async.h"
#include "CameraList.h"
#include "CutPage.h"
#include "CutSave.h"
#include "DoorWatch.h"
#include "LiveView.h"
#include "MpvWidget.h"
#include "PinLock.h"
#include "PlaybackView.h"
#include "RecorderPage.h"
#include "SaveDialog.h"
#include "SettingsPage.h"
#include "Theme.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QAction>
#include <QCheckBox>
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
#include <QProgressBar>
#include <QScrollArea>
#include <QTimer>
#include <QToolButton>
#include <QUrl>

static QPushButton *navButton(const QString &text, const QString &icon, const QString &tip, const QString &keys)
{
    auto *b = new QPushButton(text);
    b->setIcon(theme::icon(icon));
    b->setIconSize({18, 18});
    b->setToolTip(QStringLiteral("%1 (%2)").arg(tip, keys));
    b->setCheckable(true);
    b->setProperty("nav", true);
    b->setFocusPolicy(Qt::TabFocus);
    b->setShortcut(QKeySequence(keys));
    return b;
}

MainWindow::MainWindow()
{
    setWindowTitle(tr("ReoViewer"));
    resize(1440, 880);
    m_settings = Settings::load();
    m_live = new LiveView;
    m_playback = new PlaybackView;
    m_recorder = new RecorderPage;
    m_monitor = new RecorderMonitor(this);
    m_pages = new QStackedWidget;
    m_pages->setFocusPolicy(Qt::ClickFocus);
    m_pages->addWidget(m_live);
    m_pages->addWidget(m_playback);
    m_pages->addWidget(m_recorder);
    m_cut = new CutPage;
    m_pages->addWidget(m_cut);

    m_liveButton = navButton(tr("Live"), QStringLiteral("live"), tr("Watch the cameras now"), QStringLiteral("Ctrl+1"));
    m_playbackButton = navButton(tr("Recordings"), QStringLiteral("recordings"), tr("Look back and save clips"), QStringLiteral("Ctrl+2"));
    connect(m_liveButton, &QPushButton::clicked, this, &MainWindow::showLive);
    connect(m_playbackButton, &QPushButton::clicked, this, [this] {
        const int open = m_live->maximised();
        showPlayback(open >= 0 && m_pages->currentWidget() == m_live ? open : -1);
    });

    m_cutButton = navButton(tr("Last cut"), QStringLiteral("cut"), tr("Go on where you left off"), QStringLiteral("Ctrl+4"));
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
    connect(m_playback, &PlaybackView::cutRequested, this, &MainWindow::openCut);

    m_list = new CameraList;
    connect(m_list, &CameraList::clicked, this, [this](int ch) {
        if (m_pages->currentWidget() == m_playback) {
            m_playback->showCameras({ch});
        } else {
            if (m_pages->currentWidget() != m_live)
                showLive();
            m_live->maximise(m_live->maximised() == ch ? -1 : ch);
        }
        updateList();
    });
    connect(m_list, &CameraList::toggled, this, [this](int ch) {
        QList<int> all = m_playback->channels();
        if (!all.contains(ch))
            all << ch;
        else if (all.size() > 1)
            all.removeAll(ch);
        else
            return;
        m_playback->showCameras(all);
        updateList();
    });
    connect(m_live, &LiveView::maximisedChanged, this, &MainWindow::updateList);
    auto *scroll = new QScrollArea;
    scroll->setWidget(m_list);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->viewport()->setAutoFillBackground(false);

    // How the recorder is doing, always in view; a click opens the details.
    m_card = new QPushButton;
    m_card->setObjectName(QStringLiteral("cardButton"));
    m_card->setCheckable(true);
    m_card->setFocusPolicy(Qt::TabFocus);
    m_card->setAccessibleName(tr("Recorder details"));
    m_card->setToolTip(tr("Processor, disks and cameras (Ctrl+3)"));
    m_card->setShortcut(QKeySequence(QStringLiteral("Ctrl+3")));
    m_card->setMinimumHeight(86);
    connect(m_card, &QPushButton::clicked, this, &MainWindow::showRecorder);
    auto *cardBox = new QVBoxLayout(m_card);
    cardBox->setContentsMargins(12, 10, 12, 12);
    cardBox->setSpacing(5);
    m_cardTitle = new QLabel(tr("Not connected"));
    m_cardTitle->setObjectName(QStringLiteral("title"));
    m_cardText = new QLabel;
    m_cardText->setObjectName(QStringLiteral("muted"));
    m_cardBar = new QProgressBar;
    m_cardBar->setTextVisible(false);
    for (QWidget *w : std::initializer_list<QWidget *>{m_cardTitle, m_cardText, m_cardBar}) {
        w->setAttribute(Qt::WA_TransparentForMouseEvents);
        cardBox->addWidget(w);
    }
    connect(m_monitor, &RecorderMonitor::updated, this, [this](const RecorderLoad &l) {
        m_recorder->setLoad(l);
        if (l.cpu >= 0) {
            m_cardText->setText(tr("Processor %1%").arg(l.cpu));
            m_cardBar->setValue(l.cpu);
        }
    });
    connect(m_recorder, &RecorderPage::infoChanged, this, [this] {
        if (!m_recorder->info().model.isEmpty())
            m_cardTitle->setText(m_recorder->info().model);
        for (const Disk &d : m_recorder->info().disks)
            if (!d.ok)
                note(tr("Disk %1 in the recorder is not in use").arg(d.number));
    });

    m_setupButton = new QToolButton;
    m_setupButton->setIcon(theme::icon(QStringLiteral("settings")));
    m_setupButton->setText(tr("Settings"));
    m_setupButton->setToolTip(tr("ReoViewer, the recorder and the cameras (Ctrl+,)"));
    m_setupButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_setupButton->setCheckable(true);
    m_setupButton->setShortcut(QKeySequence(QStringLiteral("Ctrl+,")));
    m_setupButton->setIconSize({18, 18});
    m_setupButton->setFocusPolicy(Qt::TabFocus);
    connect(m_setupButton, &QToolButton::clicked, this, &MainWindow::showSettings);
    m_about = new AboutPage;
    m_pages->addWidget(m_about);
    m_aboutButton = new QToolButton;
    m_aboutButton->setIcon(theme::icon(QStringLiteral("about")));
    m_aboutButton->setToolTip(tr("About ReoViewer"));
    m_aboutButton->setAccessibleName(m_aboutButton->toolTip());
    m_aboutButton->setCheckable(true);
    m_aboutButton->setIconSize({18, 18});
    m_aboutButton->setFocusPolicy(Qt::TabFocus);
    connect(m_aboutButton, &QToolButton::clicked, this, &MainWindow::showAbout);
    m_look = new QAction(tr("Light or dark"), this);
    auto *themes = new QMenu(this);
    auto *group = new QActionGroup(this);
    const std::pair<QString, QString> modes[] = {{QStringLiteral("system"), tr("Same as the desktop")}, {QStringLiteral("light"), tr("Light")}, {QStringLiteral("dark"), tr("Dark")}};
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

    auto *side = new QWidget;
    side->setObjectName(QStringLiteral("sidebar"));
    side->setAttribute(Qt::WA_StyledBackground);
    side->setFixedWidth(256);
    auto *box = new QVBoxLayout(side);
    box->setContentsMargins(12, 14, 12, 12);
    box->setSpacing(4);
    auto *brand = new QHBoxLayout;
    brand->setContentsMargins(6, 0, 0, 8);
    brand->setSpacing(9);
    auto *logo = new QLabel;
    logo->setPixmap(QIcon(QStringLiteral(":/packaging/icon-64.png")).pixmap(QSize(24, 24), devicePixelRatioF()));
    brand->addWidget(logo);
    auto *name = new QLabel(tr("ReoViewer"));
    name->setObjectName(QStringLiteral("title"));
    brand->addWidget(name, 1);
    box->addLayout(brand);
    box->addWidget(m_liveButton);
    box->addWidget(m_playbackButton);
    box->addWidget(m_cutButton);
    auto *section = new QLabel(tr("Cameras"));
    section->setObjectName(QStringLiteral("section"));
    section->setContentsMargins(10, 12, 0, 2);
    box->addWidget(section);
    box->addWidget(scroll, 1);
    box->addWidget(m_card);
    auto *foot = new QHBoxLayout;
    foot->setContentsMargins(0, 4, 0, 0);
    foot->addWidget(m_setupButton);
    foot->addStretch();
    foot->addWidget(m_aboutButton);
    box->addLayout(foot);

    auto *middle = new QWidget;
    middle->setObjectName(QStringLiteral("page"));
    middle->setAttribute(Qt::WA_StyledBackground);
    auto *all = new QHBoxLayout(middle);
    all->setContentsMargins(0, 0, 0, 0);
    all->setSpacing(0);
    all->addWidget(side);
    auto *content = new QVBoxLayout;
    content->setContentsMargins(14, 14, 14, 14);
    content->addWidget(m_pages);
    all->addLayout(content, 1);
    setCentralWidget(middle);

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

    auto *full = new QAction(this);
    full->setShortcuts({QKeySequence(Qt::Key_F11), QKeySequence(Qt::Key_F)});
    connect(full, &QAction::triggered, this, [this] { setFull(!m_full); });
    connect(m_live, &LiveView::fullScreenRequested, this, [this] { setFull(true); });
    connect(m_playback, &PlaybackView::fullScreenRequested, this, [this] { setFull(true); });
    m_side = side;
    m_content = content;
    m_leaveFull = new QPushButton(tr("Leave full screen"), middle);
    m_leaveFull->setIcon(theme::icon(QStringLiteral("full")));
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
        } else if (++m_still == 17 && !m_leaveFull->underMouse() && isActiveWindow()) {
            setIdle(true);
        }
    });
    addAction(full);
    auto *back = new QAction(this);
    back->setShortcut(Qt::Key_Escape);
    connect(back, &QAction::triggered, this, [this] {
        if (m_pages->currentWidget() == m_playback && m_playback->escape())
            return;
        if (m_pages->currentWidget() == m_live && m_live->escape())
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
    m_names = new QAction(theme::icon(QStringLiteral("names")), tr("Camera names"), this);
    m_names->setToolTip(tr("Show the cameras' names (T)"));
    m_names->setShortcut(Qt::Key_T);
    m_names->setCheckable(true);
    connect(m_names, &QAction::triggered, this, [this](bool on) {
        setNames(on);
        m_settings.save();
    });
    addAction(m_names);
    for (QAction *a : {m_names, m_look}) {
        m_live->addTool(a);
        m_playback->addTool(a);
    }
    m_setup = new SettingsPage(programSettings());
    m_pages->addWidget(m_setup);
    m_setup->setPin(m_settings.pin);
    m_setup->lock();
    connect(m_live, &LiveView::labelsMoved, this, &MainWindow::redrawNames);
    connect(m_setup, &SettingsPage::message, this, [this](const QString &t) { note(t); });
    connect(m_setup, &SettingsPage::renamed, this, [this](int channel, const QString &name) {
        for (Camera &c : m_cams)
            if (c.channel == channel)
                c.name = name;
        m_list->setCameras(m_cams);
        m_recorder->setDevice(m_ep, m_certificate, m_cams);
        m_live->setCameras(m_ep, m_cams, m_certificate);
        m_playback->setDevice(m_ep, m_cams);
        m_setup->setDevice(m_ep, m_certificate, m_cams);
        updateList();
    });
    connect(m_setup, &SettingsPage::picturesChanged, this, [this] { m_recorder->setDevice(m_ep, m_certificate, m_cams); });
    m_door = new DoorWatch(this);
    connect(m_door, &DoorWatch::rang, this, &MainWindow::doorbell);
    QDBusConnection::sessionBus().connect(QStringLiteral("org.freedesktop.Notifications"), QStringLiteral("/org/freedesktop/Notifications"),
                                          QStringLiteral("org.freedesktop.Notifications"), QStringLiteral("ActionInvoked"), this, SLOT(notified(uint, QString)));
    setNames(m_settings.names);
    setTheme(m_settings.theme);
    m_live->setBoxes(m_settings.boxes);
    m_playback->setBoxes(m_settings.boxes);
    updateList();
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
    all->addWidget(label(tr("ReoViewer"), "heading"));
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
    connect(row(card(tr("Folder for clips")), m_folder, tr("Change…")), &QPushButton::clicked, this, [this] {
        const QString d = QFileDialog::getExistingDirectory(this, tr("Where should clips go?"), m_settings.clipFolder);
        if (d.isEmpty())
            return;
        m_settings.clipFolder = d;
        m_settings.save();
        m_folder->setText(d);
    });
    m_device = label(tr("Not connected"), "muted");
    auto *recorder = card(tr("Recorder"));
    connect(row(recorder, m_device, tr("Recorder config…")), &QPushButton::clicked, this, [this] { askForDevice({}); });
    auto *one = label(tr("Address, user and password. ReoViewer shows one recorder at a time: connecting to a different one replaces this one."), "muted");
    one->setWordWrap(true);
    recorder->addWidget(one);
    auto *look = new QPushButton(tr("Choose…"));
    look->setMenu(m_look->menu());
    auto *lookLine = new QHBoxLayout;
    lookLine->addWidget(label(tr("Light, dark or the same as the desktop"), "muted"), 1);
    lookLine->addWidget(look);
    card(tr("Look"))->addLayout(lookLine);
    auto *names = new QCheckBox(tr("Show the cameras' names (T)"));
    names->setChecked(m_settings.names);
    connect(names, &QCheckBox::toggled, m_names, [this](bool on) {
        if (on != m_names->isChecked())
            m_names->trigger();
    });
    connect(m_names, &QAction::toggled, names, &QCheckBox::setChecked);
    auto *pictures = card(tr("Pictures"));
    pictures->addWidget(names);
    auto *note = label(tr("ReoViewer's own labels. The ones the cameras write into the picture are in each camera's settings."), "muted");
    note->setWordWrap(true);
    pictures->addWidget(note);
    auto *ring = new QCheckBox(tr("Tell me when someone rings the doorbell"));
    ring->setChecked(m_settings.doorbell);
    connect(ring, &QCheckBox::clicked, this, [this](bool on) {
        m_settings.doorbell = on;
        m_settings.save();
        on && connected() ? m_door->start(m_ep) : m_door->stop();
    });
    card(tr("Doorbell"))->addWidget(ring);
    auto *lock = card(tr("PIN for the settings"));
    auto *state = label({}, "muted");
    auto *set = row(lock, state, {});
    auto *remove = new QPushButton(tr("Remove PIN"));
    qobject_cast<QHBoxLayout *>(lock->itemAt(lock->count() - 1)->layout())->insertWidget(1, remove);
    const auto tell = [=, this] {
        const bool on = !m_settings.pin.isEmpty();
        state->setText(on ? tr("Asked for every time the settings are opened, and after five minutes without use.") : tr("Off. Anyone at this computer can change the settings."));
        set->setText(on ? tr("Change PIN…") : tr("Set PIN…"));
        remove->setVisible(on);
    };
    tell();
    const auto keep = [=, this](const QString &sealed) {
        m_settings.pin = sealed;
        m_settings.save();
        m_setup->setPin(sealed);
        tell();
    };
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
    m_look->setIcon(theme::icon(m_settings.theme));
    for (QAction *a : m_look->menu()->actions())
        a->setChecked(a->data().toString() == m_settings.theme);
}

void MainWindow::setNames(bool on)
{
    m_settings.names = MpvWidget::titles = on;
    m_names->setChecked(on);
    redrawNames();
}

void MainWindow::redrawNames()
{
    for (auto *v : findChildren<MpvWidget *>())
        for (auto *w : v->findChildren<QWidget *>())
            w->update();
}

void MainWindow::setBoxes(bool on)
{
    m_settings.boxes = on;
    m_settings.save();
    m_live->setBoxes(on);
    m_playback->setBoxes(on);
}

QString MainWindow::loadText() const { return m_cardText->text(); }

void MainWindow::updateList()
{
    const QWidget *page = m_pages->currentWidget();
    m_liveButton->setChecked(page == m_live);
    m_playbackButton->setChecked(page == m_playback);
    m_card->setChecked(page == m_recorder);
    m_cutButton->setChecked(page == m_cut);
    m_setupButton->setChecked(page == m_setup);
    m_aboutButton->setChecked(page == m_about);
    m_cutButton->setVisible(m_cut->isOpen() || CutPage::hasSaved()); // new cuts start in Recordings
    m_list->setPicking(page == m_playback);
    m_list->setSelected(page == m_playback ? m_playback->channels() : page == m_live && m_live->maximised() >= 0 ? QList<int>{m_live->maximised()} : QList<int>());
}

void MainWindow::doorbell(int channel)
{
    QString name = tr("the door");
    for (const Camera &c : m_cams)
        if (c.channel == channel)
            name = c.name;
    note(tr("Someone is ringing at %1").arg(name), tr("Answer"), [this, channel] { answer(channel); });
    m_toastTimer->start(60000);
    QApplication::alert(this);
    if (isActiveWindow())
        return;
    QDBusMessage m = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.Notifications"), QStringLiteral("/org/freedesktop/Notifications"),
                                                    QStringLiteral("org.freedesktop.Notifications"), QStringLiteral("Notify"));
    const QString words = tr("Answer");
    m << QStringLiteral("ReoViewer") << m_notice << QGuiApplication::desktopFileName() << tr("Someone is ringing") << name
      << QStringList{QStringLiteral("default"), words, QStringLiteral("answer"), words}
      << QVariantMap{{QStringLiteral("desktop-entry"), QGuiApplication::desktopFileName()}} << 60000;
    m_noticeChannel = channel;
    auto *w = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(m), this);
    connect(w, &QDBusPendingCallWatcher::finished, this, [this, w] {
        const QDBusPendingReply<uint> r = *w;
        m_notice = r.isValid() ? r.value() : 0;
        w->deleteLater();
    });
}

void MainWindow::notified(uint id, const QString &)
{
    if (id && id == m_notice)
        answer(m_noticeChannel);
}

void MainWindow::answer(int channel)
{
    m_toast->hide();
    setWindowState(windowState() & ~Qt::WindowMinimized);
    raise();
    activateWindow();
    showLive();
    if (m_pages->currentWidget() == m_live)
        m_live->answer(channel);
}

void MainWindow::placeToast()
{
    m_toast->setMaximumWidth(qMax(200, centralWidget()->width() - 40));
    m_toast->adjustSize();
    const bool talk = m_pages->currentWidget() == m_live && m_live->maximised() >= 0; // leave its button free
    m_toast->move((centralWidget()->width() - m_toast->width()) / 2, centralWidget()->height() - m_toast->height() - (talk ? 96 : 26));
    m_toast->raise();
    m_leaveFull->adjustSize();
    m_leaveFull->move(centralWidget()->width() - m_leaveFull->width() - 16, 16);
    m_leaveFull->raise();
}

void MainWindow::setFull(bool on)
{
    setWindowState(windowState().setFlag(Qt::WindowFullScreen, on)); // and stays maximised if it was
}

void MainWindow::changeEvent(QEvent *e)
{
    QMainWindow::changeEvent(e);
    if (e->type() == QEvent::WindowStateChange) // the desktop can change it as well
        applyFull();
}

void MainWindow::applyFull()
{
    if (m_full == isFullScreen())
        return;
    m_full = isFullScreen();
    m_side->setVisible(!m_full);
    const int gap = m_full ? 0 : 14;
    m_content->setContentsMargins(gap, gap, gap, gap);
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
    on ? QApplication::setOverrideCursor(Qt::BlankCursor) : QApplication::restoreOverrideCursor();
}

void MainWindow::resizeEvent(QResizeEvent *e)
{
    QMainWindow::resizeEvent(e);
    placeToast();
}

void MainWindow::note(const QString &text, const QString &action, const std::function<void()> &run)
{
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
    m_settings = Settings::load();
    if (m_settings.host.isEmpty()) {
        askForDevice({});
        return;
    }
    note(tr("Unlocking the password…"));
    const auto entry = m_settings.keyringEntry();
    runAsync(this, [entry] {
        QString error;
        const QString p = secrets::lookup(entry, &error);
        if (p.isEmpty())
            throw bc::Error(error.isEmpty() ? QStringLiteral("There is no saved password for this recorder.") : error);
        return p;
    }, [this](const QString &p) { connectTo(m_settings, p, false); }, [this](const QString &e) { askForDevice(e); });
}

void MainWindow::askForPin(const std::function<void(const QString &)> &keep)
{
    auto *d = new QDialog(this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setWindowTitle(tr("PIN for the settings"));
    auto *form = new QFormLayout(d);
    auto *one = new QLineEdit, *two = new QLineEdit;
    for (QLineEdit *e : {one, two}) {
        e->setEchoMode(QLineEdit::Password);
        e->setMaxLength(pin::Longest);
        e->setMinimumWidth(220);
    }
    form->addRow(tr("&New PIN"), one);
    form->addRow(tr("&Again"), two);
    auto *hint = new QLabel(tr("%1 to %2 digits. The recorder's password opens the settings too, in case you forget it.").arg(pin::Shortest).arg(pin::Longest));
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

void MainWindow::askForDevice(const QString &problem)
{
    m_error = problem;
    auto *d = new QDialog(this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setWindowTitle(tr("Recorder config"));
    auto *form = new QFormLayout(d);
    if (!problem.isEmpty()) {
        auto *p = new QLabel(problem);
        p->setTextFormat(Qt::PlainText);
        p->setWordWrap(true);
        form->addRow(p);
    }
    auto *host = new QLineEdit(m_settings.host), *user = new QLineEdit(m_settings.user), *password = new QLineEdit;
    host->setPlaceholderText(QStringLiteral("192.168.1.20"));
    host->setMinimumWidth(260);
    password->setEchoMode(QLineEdit::Password);
    form->addRow(tr("&Address"), host);
    form->addRow(tr("&User"), user);
    form->addRow(tr("&Password"), password);
    auto *hint = new QLabel(tr("The password is kept in your desktop's keyring."));
    form->addRow(hint);
    auto *b = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto *go = b->addButton(tr("Connect"), QDialogButtonBox::AcceptRole);
    go->setDefault(true);
    form->addRow(b);
    connect(b, &QDialogButtonBox::rejected, d, &QDialog::reject);
    connect(b, &QDialogButtonBox::accepted, d, [=, this] {
        if (host->text().trimmed().isEmpty())
            return;
        Settings s = m_settings;
        if (s.host != host->text().trimmed())
            s.certificate.clear();
        s.host = host->text().trimmed();
        s.user = user->text().trimmed();
        s.keyring.clear();
        connectTo(s, password->text(), true);
        d->accept();
    });
    d->open();
}

void MainWindow::connectTo(const Settings &s, const QString &password, bool remember)
{
    const bc::Endpoint ep{s.host, 9000, s.user, password};
    note(tr("Connecting to %1…").arg(s.host));
    struct Found {
        QList<Camera> cams;
        QByteArray cert;
        QString model, warning;
    };
    runAsync(this, [=] {
        NvrHttp http(ep, s.certificate);
        Found f;
        f.cams = http.cameras();
        f.model = http.model();
        f.cert = http.certificate();
        if (remember && !secrets::store(s.keyringEntry(), QStringLiteral("ReoViewer: ") + s.host, ep.password, &f.warning) && f.warning.isEmpty())
            f.warning = QStringLiteral("The password could not be saved.");
        return f;
    }, [=, this](const Found &f) {
        m_error.clear();
        const QString pin = m_settings.pin;
        const bool ring = m_settings.doorbell;
        m_settings = s;
        m_settings.names = MpvWidget::titles; // these may have changed while connecting
        m_settings.pin = pin;
        m_settings.doorbell = ring;
        m_settings.certificate = f.cert;
        m_settings.save();
        m_ep = ep;
        m_cams = f.cams;
        m_list->setCameras(m_cams);
        m_cardTitle->setText(f.model);
        m_certificate = f.cert;
        m_folder->setText(m_settings.clipFolder);
        m_device->setText(QStringLiteral("%1, %2").arg(f.model, s.host));
        m_setup->setDevice(ep, f.cert, m_cams);
        m_monitor->start(ep);
        if (ring)
            m_door->start(ep);
        m_recorder->setDevice(ep, f.cert, m_cams);
        m_live->setCameras(ep, m_cams, f.cert);
        m_playback->setDevice(ep, m_cams);
        showLive();
        f.warning.isEmpty() ? m_toast->hide() : note(f.warning);
    }, [this](const QString &e) { askForDevice(e); });
}

void MainWindow::openCut(const QList<int> &channels, const QDateTime &from, const QDateTime &to)
{
    if (m_cut->isOpen() && m_cut->changed()
        && QMessageBox::question(this, tr("Start a new cut?"), tr("The cut you were working on is replaced. Videos and clips you saved stay."),
                                 QMessageBox::Ok | QMessageBox::Cancel) != QMessageBox::Ok)
        return;
    QList<Camera> cams;
    for (int ch : channels)
        for (const Camera &c : std::as_const(m_cams))
            if (c.channel == ch)
                cams << c;
    m_playback->leave(); // its places at the recorder are needed
    if (const QString problem = m_cut->open(m_ep, cams, from, to); !problem.isEmpty()) {
        note(problem);
        showPlayback(-1);
        return;
    }
    showCut();
}

void MainWindow::showCut()
{
    if (!leaveSettings())
        return;
    if (!m_cut->isOpen() && !m_cut->restore()) {
        note(tr("The last cut can't be opened any more. Pick a stretch in Recordings and press Cut."));
        updateList();
        return;
    }
    m_live->setActive(false);
    m_playback->leave();
    m_pages->setCurrentWidget(m_cut);
    m_cut->setFocus();
    updateList();
}

void MainWindow::showLive()
{
    if (!leaveSettings())
        return;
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

void MainWindow::showRecorder()
{
    if (!leaveSettings())
        return;
    m_cut->leave();
    if (!m_cams.isEmpty()) {
        m_live->setActive(false);
        m_playback->leave();
        m_pages->setCurrentWidget(m_recorder);
        m_recorder->refresh();
    }
    updateList();
}

void MainWindow::showSettings()
{
    m_cut->leave();
    m_live->setActive(false);
    m_playback->leave();
    if (m_pages->currentWidget() != m_setup) {
        m_pages->setCurrentWidget(m_setup);
        const int open = m_live->maximised();
        m_setup->lock();
        m_setup->open(open >= 0 ? open : SettingsPage::Program);
    }
    updateList();
}

void MainWindow::showAbout()
{
    if (!leaveSettings())
        return;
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
    auto *d = new SaveDialog(m_ep, m_cams, channels, from, to, m_settings.clipFolder, this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    connect(d, &SaveDialog::saved, this, [this](const QString &dir, const QString &warning) {
        if (!warning.isEmpty())
            QMessageBox::warning(this, tr("Clip is shorter than you asked for"),
                                 tr("The recorder sent less video than the time you picked. There may be a gap in the recording.\n\n%1").arg(warning));
        note(tr("Saved to %1").arg(dir), tr("Open folder"), [dir] { QDesktopServices::openUrl(QUrl::fromLocalFile(dir)); });
    });
    d->open();
}
