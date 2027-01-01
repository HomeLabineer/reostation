// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "PlaybackView.h"
#include "CameraPick.h"
#include "DayCalendar.h"
#include "Async.h"
#include "Devices.h"
#include "Layouts.h"
#include "MpvWidget.h"
#include "RecordingFeed.h"
#include "Theme.h"
#include "Filmstrip.h"
#include "Timeline.h"
#include "Volumes.h"

#include <QSlider>
#include <QMenu>
#include <QWidgetAction>
#include <QButtonGroup>
#include <QComboBox>
#include <QGridLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QMutex>
#include <QPainter>
#include <QPushButton>
#include <QTextCharFormat>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

static constexpr int kPicturesFirst = 12000; // how long everything else waits for the row above the timeline

struct PlaybackView::Pane {
    Camera cam;
    MpvWidget *view = nullptr;
    RecordingFeed *feed = nullptr;
    QWidget *bar = nullptr;
    QToolButton *speaker = nullptr, *large = nullptr;
    QSlider *volume = nullptr;
    QDateTime now;
    bool muted = false, hover = false;
    bool waiting = false; // ahead of the others, so standing still
    bool later = false;   // nothing recorded now; it has its next recording ready
    bool over = false;    // failed, or out of footage
    QString error;        // why it failed
    bool stalled = false; // no new picture for a while
    qint64 movedAt = 0;
};

struct PlaybackView::Search {
    QMutex mutex;
    bc::Session *session = nullptr;
    bool cancelled = false;
};

PlaybackView::PlaybackView(QWidget *parent) : QWidget(parent)
{
    setFocusPolicy(Qt::StrongFocus);
    m_canvas = new QWidget;
    m_canvas->setMinimumSize(320, 180);
    m_canvas->setAutoFillBackground(true);
    m_canvas->setObjectName(QStringLiteral("stage"));
    m_canvas->setAttribute(Qt::WA_StyledBackground);
    m_canvas->setStyleSheet(QStringLiteral("#stage{background:#0b0c0f}"));
    m_canvas->installEventFilter(this);
    m_empty = new QLabel(tr("Click a time on the timeline or a detection in the list"), m_canvas);
    m_empty->setStyleSheet(QStringLiteral("color:#aab1bd"));
    m_empty->setAlignment(Qt::AlignCenter);
    m_timeline = new Timeline;
    m_sync = new QTimer(this);
    m_sync->setInterval(200);
    connect(m_sync, &QTimer::timeout, this, &PlaybackView::keepTogether);

    const auto button = [this](const QString &icon, const QString &tip, auto fn) {
        auto *b = new QToolButton;
        b->setIcon(theme::icon(icon));
        b->setToolTip(tip);
        b->setAccessibleName(tip);
        b->setIconSize({20, 20});
        b->setFocusPolicy(Qt::TabFocus);
        connect(b, &QToolButton::clicked, this, fn);
        return b;
    };
    m_controls = new QWidget;
    m_controls->setMinimumWidth(1); // it folds into two rows instead
    m_controls->installEventFilter(this);
    auto *rows = new QGridLayout(m_controls);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(4);
    rows->setColumnStretch(1, 1);
    const auto part = [](QWidget *&w) {
        w = new QWidget;
        auto *l = new QHBoxLayout(w);
        l->setContentsMargins(0, 0, 0, 0);
        l->setSpacing(4);
        return l;
    };
    QHBoxLayout *controls = part(m_transport), *options = part(m_options), *actions = part(m_actions);
    m_back = button(QStringLiteral("grid"), tr("Back to all selected cameras (Esc)"), [this] { enlarge(-1); });
    controls->addWidget(m_back);
    controls->addWidget(button(QStringLiteral("previous"), tr("Previous detection (P)"), [this] { jumpEvent(-1); }));
    controls->addWidget(button(QStringLiteral("back"), tr("Back 10 seconds (Left)"), [this] { step(-10); }));
    m_play = button(QStringLiteral("play"), tr("Play or pause (Space)"), [this] { setPaused(!m_paused); });
    m_play->setProperty("round", true);
    m_play->setIcon(theme::icon(QStringLiteral("play"), QColor(0x231500)));
    controls->addWidget(m_play);
    controls->addWidget(button(QStringLiteral("forward"), tr("Forward 10 seconds (Right)"), [this] { step(10); }));
    controls->addWidget(button(QStringLiteral("next"), tr("Next detection (N)"), [this] { jumpEvent(1); }));
    m_mute = button(QStringLiteral("sound"), tr("Mute or unmute all cameras (M)"), [this] {
        m_muted = !m_muted;
        applySound();
    });
    controls->addWidget(m_mute);
    m_clock = new QToolButton;
    m_clock->setObjectName(QStringLiteral("dayPick"));
    m_clock->setToolTip(tr("Pick another day"));
    m_clock->setPopupMode(QToolButton::InstantPopup);
    m_clock->setFocusPolicy(Qt::TabFocus);
    auto *days = new QMenu(this);
    auto *holder = new QWidgetAction(days);
    m_dayPick = new DayCalendar;
    m_dayPick->setMinimumWidth(300);
    holder->setDefaultWidget(m_dayPick);
    days->addAction(holder);
    m_clock->setMenu(days);
    connect(days, &QMenu::aboutToShow, this, [this] {
        m_dayPick->setCurrentPage(m_calendar->yearShown(), m_calendar->monthShown());
        QTimer::singleShot(0, m_dayPick, [this] { m_dayPick->setFocus(); }); // for the arrow keys
    });
    connect(m_dayPick, &QCalendarWidget::clicked, this, [this, days](const QDate &day) {
        days->hide();
        loadDay(day);
    });
    connect(m_dayPick, &QCalendarWidget::activated, this, [this, days](const QDate &day) { // with the keyboard
        days->hide();
        loadDay(day);
    });
    connect(m_dayPick, &QCalendarWidget::currentPageChanged, this, [this](int year, int month) { m_calendar->setCurrentPage(year, month); }); // which looks up its days
    QFont clock = m_clock->font();
    clock.setFeature("tnum", 1);
    clock.setWeight(QFont::DemiBold);
    m_clock->setFont(clock);
    controls->addSpacing(8);
    controls->addWidget(m_clock);
    m_pick = new CameraPick(QStringLiteral("recordingCameras"));
    m_pick->setExact();
    connect(m_pick, &CameraPick::chosen, this, &PlaybackView::choose);
    connect(m_pick, &CameraPick::toggleWanted, this, &PlaybackView::toggleCamera);
    connect(m_pick, &CameraPick::groupWanted, this, &PlaybackView::groupWanted);
    connect(m_pick, &CameraPick::groupsWanted, this, &PlaybackView::groupsWanted);
    options->addWidget(m_pick);
    m_speed = new QComboBox;
    m_speed->setAccessibleName(tr("Speed"));
    m_speed->setToolTip(tr("Speed"));
    for (double s : {0.25, 0.5, 1.0, 2.0, 4.0, 8.0, 16.0})
        m_speed->addItem(QStringLiteral("%1×").arg(s), s);
    m_speed->setCurrentIndex(2);
    connect(m_speed, &QComboBox::currentIndexChanged, this, &PlaybackView::applySpeed);
    options->addWidget(m_speed);
    m_boxButton = button(QStringLiteral("boxes"), tr("Show detection boxes (B)"), [this] {
        setBoxes(!m_boxes);
        emit boxesChanged(m_boxes);
    });
    m_boxButton->setCheckable(true);
    options->addWidget(m_boxButton);
    m_quality = new QWidget;
    m_quality->setObjectName(QStringLiteral("segment"));
    m_quality->setAttribute(Qt::WA_StyledBackground);
    auto *q = new QHBoxLayout(m_quality);
    q->setContentsMargins(0, 0, 0, 0);
    q->setSpacing(0);
    auto *group = new QButtonGroup(this);
    const auto choice = [&](const QString &text, const QString &tip, bool clear) {
        auto *b = new QToolButton;
        b->setText(text);
        b->setToolTip(tip);
        b->setCheckable(true);
        b->setFocusPolicy(Qt::TabFocus);
        group->addButton(b);
        q->addWidget(b);
        connect(b, &QToolButton::clicked, this, [this, clear] { setClear(clear); });
        return b;
    };
    m_fluentButton = choice(tr("Fluent"), tr("Lower quality, loads faster. Clips are always saved in Clear"), false);
    m_clearButton = choice(tr("Clear"), tr("Full quality"), true);
    options->addWidget(m_quality);
    options->addWidget(button(QStringLiteral("full"), tr("Full screen (F)"), [this] { emit fullScreenRequested(); }));
    m_save = new QPushButton(tr("Save clip"));
    m_save->setIcon(theme::icon(QStringLiteral("save"), QColor(0x231500)));
    m_save->setProperty("primary", true);
    m_save->setToolTip(tr("Save the selected range (S). To select one, Shift+drag on the timeline or press I and O"));
    m_cut = new QPushButton(tr("Cut"));
    m_cut->setIcon(theme::icon(QStringLiteral("cut")));
    m_cut->setToolTip(tr("Trim, remove parts and switch between cameras (C)"));
    const auto use = [this](auto signal) {
        QDateTime a, b;
        clipRange(a, b);
        if (a.isValid())
            emit(this->*signal)(m_single >= 0 ? QList<int>{m_single} : m_shown, a, b);
        else
            emit message(tr("Select a time first"));
    };
    connect(m_save, &QPushButton::clicked, this, [use] { use(&PlaybackView::saveRequested); });
    connect(m_cut, &QPushButton::clicked, this, [use] { use(&PlaybackView::cutRequested); });
    actions->addWidget(m_cut);
    actions->addWidget(m_save);
    rows->addWidget(m_transport, 0, 0);
    rows->addWidget(m_options, 0, 2);
    rows->addWidget(m_actions, 0, 3);

    m_timelineCard = new QFrame;
    m_timelineCard->setObjectName(QStringLiteral("card"));
    auto *t = new QVBoxLayout(m_timelineCard);
    t->setContentsMargins(10, 2, 10, 8);
    t->addWidget(m_timeline);
    auto *left = new QVBoxLayout;
    left->setSpacing(10);
    left->addWidget(m_canvas, 1);
    left->addWidget(m_controls);
    left->addWidget(m_timelineCard);

    m_calendar = new DayCalendar;
    // Wide enough for all seven days, whatever the desktop's font and style.
    const int sideWidth = qMax(280, qMax(m_calendar->sizeHint().width(), m_calendar->minimumSizeHint().width()));
    connect(m_calendar, &QCalendarWidget::clicked, this, &PlaybackView::loadDay);
    connect(m_calendar, &QCalendarWidget::currentPageChanged, this, [this] {
        paintMonth();
        lookUp();
    });
    m_lookLater = new QTimer(this);
    m_lookLater->setSingleShot(true);
    connect(m_lookLater, &QTimer::timeout, this, &PlaybackView::lookUp);
    auto *filters = new QGridLayout;
    filters->setSpacing(6);
    const std::pair<int, QString> kinds[] = {{Detection::Person, tr("People")}, {Detection::Vehicle, tr("Vehicles")},
                                             {Detection::Animal, tr("Animals")}, {Detection::Motion, tr("Motion")}, {Detection::Special, tr("Packages, lines and zones")}};
    for (const auto &[kind, name] : kinds) {
        auto *b = new QToolButton;
        b->setIcon(Timeline::toggleDot(Timeline::colour(kind)));
        b->setText(name);
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        b->setProperty("chip", true);
        b->setCheckable(true);
        b->setChecked(kind != Detection::Motion);
        b->setProperty("kind", kind);
        connect(b, &QToolButton::toggled, this, [this] { m_timeline->setKinds(kindMask()); fillEvents(); });
        filters->addWidget(b, int(m_filters.size()) / 2, int(m_filters.size()) % 2);
        m_filters << b;
    }
    m_eventTitle = new QLabel;
    m_eventTitle->setObjectName(QStringLiteral("muted"));
    m_list = new QListWidget;
    m_list->setAccessibleName(tr("Detections"));
    m_list->setUniformItemSizes(true);
    m_list->setTextElideMode(Qt::ElideRight);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem *i) {
        const Detection d = m_events.value(i->data(Qt::UserRole).toInt()).what;
        m_timeline->setSelection(d.start.addSecs(-5), d.end.addSecs(5));
        m_timeline->showAround(d.start, 1200);
        goTo(d.start.addSecs(-3));
        setFocus();
    });
    m_side = new QWidget;
    m_side->setObjectName(QStringLiteral("dayColumn"));
    m_side->setFixedWidth(sideWidth + 26);
    auto *right = new QVBoxLayout(m_side);
    right->setContentsMargins(0, 0, 0, 0);
    right->setSpacing(8);
    m_sideHead = new QHBoxLayout; // the button that puts it away joins it
    auto *sideTitle = new QLabel(tr("Calendar and detections"));
    sideTitle->setObjectName(QStringLiteral("muted"));
    m_sideHead->addWidget(sideTitle, 1);
    right->addLayout(m_sideHead);
    auto *dayCard = new QFrame;
    dayCard->setObjectName(QStringLiteral("card"));
    auto *dayBox = new QVBoxLayout(dayCard);
    dayBox->setContentsMargins(8, 8, 8, 8);
    dayBox->addWidget(m_calendar);
    right->addWidget(dayCard);
    auto *listCard = new QFrame;
    listCard->setObjectName(QStringLiteral("card"));
    auto *listBox = new QVBoxLayout(listCard);
    listBox->setContentsMargins(10, 10, 10, 10);
    listBox->setSpacing(8);
    listBox->addLayout(filters);
    listBox->addWidget(m_eventTitle);
    listBox->addWidget(m_list, 1);
    right->addWidget(listCard, 1);

    auto *box = new QHBoxLayout(this);
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(12);
    box->addLayout(left, 1);
    box->addWidget(m_side);

    m_preview = new TimelinePreview(m_timeline, this);
    m_preview->source = [this]() -> std::optional<TimelinePreview::Source> {
        const Pane *p = onScreen().value(0); // not the leader, which can be another one every second
        return p ? std::optional(TimelinePreview::Source{p->cam, m_footage.value(p->cam.channel)}) : std::nullopt;
    };
    m_film = new Filmstrip(m_timeline, m_preview);
    static_cast<QVBoxLayout *>(m_timelineCard->layout())->insertWidget(0, m_film);
    m_timelineCard->layout()->setSpacing(0);
    m_preview->setAbove(m_film);
    connect(m_film, &Filmstrip::picked, this, [this](const QDateTime &when) { goTo(when); setFocus(); });
    m_preview->ready = [this] {
        const auto all = onScreen();
        return std::none_of(all.begin(), all.end(), [](const Pane *p) { return !p->over && !p->view->hasPicture(); });
    };
    m_timeline->setKinds(kindMask());
    connect(m_timeline, &Timeline::timePicked, this, [this](const QDateTime &when) { goTo(when); setFocus(); });
    updateControls();
}

PlaybackView::~PlaybackView()
{
    cancelSearch();
    while (!m_panes.isEmpty())
        removePane(m_panes.first());
}

// Panes

PlaybackView::Pane *PlaybackView::pane(int channel) const
{
    for (Pane *p : m_panes)
        if (p->cam.channel == channel)
            return p;
    return nullptr;
}

QList<PlaybackView::Pane *> PlaybackView::onScreen() const
{
    QList<Pane *> out;
    for (int ch : m_shown)
        if (Pane *p = pane(ch); p && (m_single < 0 || m_single == ch))
            out << p;
    return out;
}

// The camera that is furthest behind; the others wait for it.
PlaybackView::Pane *PlaybackView::leader() const
{
    Pane *best = nullptr;
    for (Pane *p : onScreen())
        if (!p->over && !p->stalled && p->now.isValid() && p->view->hasPicture() && (!best || p->now < best->now))
            best = p;
    return best ? best : onScreen().value(0);
}

PlaybackView::Pane *PlaybackView::addPane(const Camera &cam)
{
    auto *p = new Pane;
    p->cam = cam;
    p->view = new MpvWidget(MpvWidget::Mode::Recording, m_canvas);
    p->view->setMinimumSize(0, 0);
    p->view->setTitle(cam.name, cam.channel);
    p->view->installEventFilter(this);
    p->feed = new RecordingFeed(p->view);
    p->bar = new QWidget(p->view);
    p->bar->setObjectName(QStringLiteral("tileBar"));
    p->bar->setAttribute(Qt::WA_StyledBackground);
    p->bar->setStyleSheet(QStringLiteral("#tileBar{background:rgba(0,0,0,165);border-radius:8px}"
                                         "QToolButton{color:white;background:transparent;border:1px solid transparent;border-radius:6px;padding:4px 7px}"
                                         "QToolButton:hover{background:rgba(255,255,255,45)}QToolButton:focus{border-color:#f2a83b}"));
    auto *row = new QHBoxLayout(p->bar);
    row->setContentsMargins(2, 2, 2, 2);
    row->setSpacing(0);
    p->large = new QToolButton;
    p->speaker = new QToolButton;
    p->volume = Volumes::slider(cam.channel);
    for (QWidget *b : std::initializer_list<QWidget *>{p->large, p->volume, p->speaker}) {
        b->setCursor(Qt::ArrowCursor);
        b->setFocusPolicy(Qt::TabFocus);
        row->addWidget(b);
    }
    connect(&Volumes::all(), &Volumes::changed, p->view, [this, p] { updateBar(p); });
    p->large->setText(tr("Open"));
    p->large->setToolTip(tr("Show only this camera, with Clear, zoom and detection boxes"));
    p->bar->hide();
    const int ch = cam.channel;
    connect(p->large, &QToolButton::clicked, this, [this, ch] { enlarge(ch); });
    connect(p->speaker, &QToolButton::clicked, this, [this, ch] {
        if (const Pane *q = pane(ch))
            setMuted(ch, !q->muted);
    });
    connect(p->view, &MpvWidget::clicked, this, [this] { setPaused(!m_paused); setFocus(); });
    connect(p->view, &MpvWidget::doubleClicked, this, [this, ch] {
        if (m_shown.size() > 1)
            QTimer::singleShot(0, this, [this, ch] { enlarge(m_single < 0 ? ch : -1); });
    });
    connect(p->view, &MpvWidget::positionChanged, this, [this, p](double s) { moved(p, s); });
    connect(p->view, &MpvWidget::videoSizeChanged, this, &PlaybackView::arrange);
    connect(p->view, &MpvWidget::soundTrackChanged, this, [this, p] { updateBar(p); });
    connect(p->view, &MpvWidget::started, this, [this, p] {
        p->over = false;
        updateBar(p);
        picturesFirst();
    });
    connect(p->view, &MpvWidget::ended, this, [this, p](const QString &) {
        p->over = true;
        picturesFirst();
    });
    connect(p->feed, &RecordingFeed::failed, this, [this, p](const QString &e) {
        p->over = true;
        p->error = e;
        p->view->stop();
        if (explain(p))
            emit message(tr("%1: %2").arg(p->cam.name, e));
        picturesFirst();
    });
    m_panes << p;
    return p;
}

// Why there is no picture. A refusal mostly means there is nothing for this camera at that time, unless we know better.
// Else the recorder has no place left: how many recordings it plays at once is its own secret, and others may be watching, too.
bool PlaybackView::explain(Pane *p)
{
    bool exists = false, crowded = false;
    for (const Span &s : m_footage.value(p->cam.channel))
        exists = exists || (m_now >= s.start && m_now < s.end);
    const bool refused = p->error.contains(QStringLiteral("refused the recording"));
    if (exists && (refused || p->error.contains(QStringLiteral("disconnected"))))
        for (const Pane *q : onScreen())
            crowded |= q != p && !q->over && devices::numberOf(q->cam.channel) == devices::numberOf(p->cam.channel);
    p->view->setMessage(crowded ? tr("Too many at once for the recorder")
                        : refused && !exists ? tr("No recording at this time") : tr("Couldn't play the recording. Try again in a moment"));
    return !crowded && (!refused || exists);
}

void PlaybackView::removePane(Pane *p)
{
    m_preview->drop();
    m_panes.removeOne(p);
    p->view->removeEventFilter(this);
    p->view->disconnect(this);
    p->feed->disconnect(this);
    p->feed->stop();
    delete p->view;
    delete p;
}

void PlaybackView::arrange()
{
    const auto panes = onScreen();
    m_empty->setGeometry(m_canvas->rect());
    m_empty->setVisible(!m_now.isValid());
    for (Pane *p : std::as_const(m_panes))
        p->view->setVisible(m_now.isValid() && panes.contains(p));
    QList<int> channels;
    QHash<int, double> shapes;
    for (Pane *p : panes) {
        channels << p->cam.channel;
        if (const QSize s = p->view->videoSize(); !s.isEmpty())
            shapes[p->cam.channel] = double(s.width()) / s.height();
    }
    if (channels.size() == 1) {
        panes.first()->view->setGeometry(m_canvas->rect());
        return;
    }
    for (const Placement &at : layouts::arrange(layouts::Preset::Fitted, channels, shapes, m_canvas->size())) {
        const QRectF r(at.rect.x() * m_canvas->width(), at.rect.y() * m_canvas->height(), at.rect.width() * m_canvas->width(), at.rect.height() * m_canvas->height());
        pane(at.channel)->view->setGeometry(r.toRect().adjusted(1, 1, -1, -1));
    }
}

bool PlaybackView::eventFilter(QObject *o, QEvent *e)
{
    if (o == m_controls && (e->type() == QEvent::Resize || e->type() == QEvent::LayoutRequest))
        foldControls();
    else if (o == m_canvas && e->type() == QEvent::Resize)
        arrange();
    else if (e->type() == QEvent::Enter || e->type() == QEvent::Leave || e->type() == QEvent::Resize)
        for (Pane *p : std::as_const(m_panes))
            if (p->view == o) {
                if (e->type() != QEvent::Resize)
                    p->hover = e->type() == QEvent::Enter;
                updateBar(p);
            }
    return QWidget::eventFilter(o, e);
}

// One row if everything fits, else the options go below.
void PlaybackView::foldControls()
{
    auto *rows = static_cast<QGridLayout *>(m_controls->layout());
    const int need = m_transport->sizeHint().width() + m_options->sizeHint().width() + m_actions->sizeHint().width() + 3 * rows->spacing();
    const bool fold = need > m_controls->width();
    if (fold == m_folded)
        return;
    m_folded = fold;
    rows->removeWidget(m_options);
    if (fold)
        rows->addWidget(m_options, 1, 0, 1, 4, Qt::AlignRight);
    else
        rows->addWidget(m_options, 0, 2);
}

void PlaybackView::updateBar(Pane *p)
{
    const bool several = m_shown.size() > 1 && m_single < 0;
    const bool sound = !p->view->hasPicture() || p->view->hasSoundTrack();
    const bool quiet = p->muted || m_muted;
    p->speaker->setIcon(theme::icon(quiet || !sound ? QStringLiteral("muted") : QStringLiteral("sound"), Qt::white));
    p->speaker->setIconSize({18, 18});
    p->speaker->setEnabled(sound);
    const QString tip = !sound ? tr("This recording has no sound") : p->muted ? tr("Unmute this camera") : tr("Mute this camera");
    p->speaker->setToolTip(tip);
    p->speaker->setAccessibleName(tip);
    p->large->setVisible(p->hover && several);
    p->speaker->setVisible(several);
    const bool volume = Volumes::all().on() && sound && !quiet;
    p->volume->setVisible(volume && p->hover);
    p->bar->setVisible((several && (p->hover || p->view->hasPicture())) || (volume && p->hover));
    p->bar->adjustSize();
    const int free = p->view->mapTo(m_canvas, QPoint(p->view->width(), 0)).x() >= m_canvas->width() - 1 ? m_free : 0;
    p->bar->move(qMax(0, p->view->width() - p->bar->width() - 6 - free), 6);
    p->bar->raise();
}

void PlaybackView::updateControls()
{
    const bool one = onScreen().size() <= 1;
    m_quality->setVisible(one);
    m_boxButton->setEnabled(one);
    m_boxButton->setChecked(m_boxes && one);
    m_boxButton->setToolTip(one ? tr("Show detection boxes (B)") : tr("Open a single camera to see detection boxes"));
    (m_clear || m_boxes ? m_clearButton : m_fluentButton)->setChecked(true);
    m_back->setVisible(m_single >= 0);
    m_mute->setIcon(theme::icon(m_muted ? QStringLiteral("muted") : QStringLiteral("sound")));
    m_play->setIcon(theme::icon(m_paused || !m_now.isValid() ? QStringLiteral("play") : QStringLiteral("pause"), QColor(0x231500)));
    for (Pane *p : std::as_const(m_panes)) {
        p->view->setZoomable(one);
        updateBar(p);
    }
}

// Playing

bool PlaybackView::hasPicture() const
{
    const Pane *p = leader();
    return p && p->view->hasPicture();
}

int PlaybackView::playing() const
{
    int n = 0;
    for (const Pane *p : onScreen())
        n += p->view->hasPicture() && !p->over && !p->later;
    return n;
}

QDateTime PlaybackView::now(int channel) const
{
    const Pane *p = pane(channel);
    return p && !p->later ? p->now : QDateTime();
}

MpvWidget *PlaybackView::video() const { return onScreen().isEmpty() ? nullptr : onScreen().first()->view; }
MpvWidget *PlaybackView::video(int channel) const { return pane(channel) ? pane(channel)->view : nullptr; }

bool PlaybackView::audible(int channel) const { return pane(channel) && pane(channel)->view->audible(); }

bool PlaybackView::audible() const
{
    for (const Pane *p : onScreen())
        if (p->view->audible())
            return true;
    return false;
}

void PlaybackView::toggleMute() { m_mute->click(); }

void PlaybackView::setMuted(int channel, bool on)
{
    if (Pane *p = pane(channel)) {
        p->muted = on;
        if (!on)
            m_muted = false; // asking to hear one camera beats "all off"
        applySound();
    }
}

void PlaybackView::applySound()
{
    // Each player has its own output, so the desktop mixes everything that isn't muted.
    for (Pane *p : std::as_const(m_panes))
        p->view->setMuted(m_muted || p->later || (p->muted && m_single != p->cam.channel));
    updateControls();
}

void PlaybackView::applySpeed()
{
    for (Pane *p : std::as_const(m_panes))
        p->view->setSpeed(m_speed->currentData().toDouble());
}

void PlaybackView::startPane(Pane *p, const QDateTime &t)
{
    const bool one = onScreen().size() == 1;
    p->over = p->waiting = p->later = p->stalled = false;
    p->error.clear();
    p->now = {};
    p->movedAt = QDateTime::currentMSecsSinceEpoch();
    p->view->setCovered(false);
    p->view->setBoxes({});
    p->view->setMessage(p->view->hasPicture() ? QString() : tr("Loading…"));
    p->view->playQueue(p->feed->start(devices::of(p->cam.channel).ep, p->cam, t, QDateTime(m_day, QTime(23, 59, 59)), one && (m_clear || m_boxes)));
    p->view->setPaused(m_paused);
}

void PlaybackView::goTo(const QDateTime &t)
{
    if (!t.isValid() || !m_day.isValid())
        return;
    if (t.date() != m_day)
        loadDay(t.date());
    cancelSearch();
    m_lookLater->start(11000); // sooner once there are pictures
    m_now = t;
    m_paused = false;
    m_timeline->setPlayhead(t);
    m_clock->setText(t.toString(QStringLiteral("ddd d MMM  HH:mm:ss  ▾")));
    const auto panes = onScreen();
    for (Pane *p : std::as_const(m_panes)) {
        if (panes.contains(p)) {
            startPane(p, t);
        } else {
            p->feed->stop();
            p->view->stop();
        }
    }
    arrange();
    applySpeed();
    applySound();
    if (panes.size() > 1)
        m_sync->start();
    else
        m_sync->stop();
}

void PlaybackView::restart()
{
    updateControls();
    if (m_now.isValid()) {
        const bool paused = m_paused;
        goTo(m_now);
        setPaused(paused);
    } else {
        arrange();
    }
}

void PlaybackView::moved(Pane *p, double seconds)
{
    const QDateTime t = p->feed->timeAt(seconds);
    if (!t.isValid() || !p->view->hasPicture() || !onScreen().contains(p))
        return;
    const bool first = !p->now.isValid();
    p->now = t;
    p->view->setTime(t);
    if (first)
        picturesFirst();
    p->movedAt = QDateTime::currentMSecsSinceEpoch();
    p->view->setBoxes(m_boxes && onScreen().size() == 1 ? p->feed->boxesAt(seconds) : QList<Box>());
    if (p != leader())
        return;
    m_now = t;
    m_clock->setText(t.toString(QStringLiteral("ddd d MMM  HH:mm:ss  ▾")));
    m_timeline->setPlayhead(t);
}

// Every recording starts at its own nearest key frame, so the cameras begin up to a few seconds
// apart. Those ahead wait. One with a gap in its recording jumps far ahead: it waits too, covered.
void PlaybackView::keepTogether()
{
    if (m_paused)
        return;
    const qint64 clock = QDateTime::currentMSecsSinceEpoch();
    for (Pane *p : onScreen()) {
        const bool still = !p->over && !p->waiting && p->now.isValid() && clock - p->movedAt > 4000;
        if (p->stalled && !still && !p->over) { // it's back, but behind; join the others again
            startPane(p, m_now);
            continue;
        }
        p->stalled = still;
    }
    const Pane *lead = leader();
    if (!lead || !lead->now.isValid())
        return;
    const double base = qMax(1.0, m_speed->currentData().toDouble());
    for (Pane *p : onScreen()) {
        if (p->over || p->stalled || !p->now.isValid() || !p->view->hasPicture())
            continue;
        const double ahead = double(lead->now.msecsTo(p->now)) / 1000;
        const bool wait = p != lead && ahead > (p->waiting ? 0.05 : 0.2) * base;
        if (wait != p->waiting) {
            p->waiting = wait;
            p->movedAt = clock;
            p->view->setPaused(wait);
        }
        const bool later = wait && ahead > 8 * base;
        if (later != p->later) {
            p->later = later;
            p->view->setCovered(later);
            p->view->setMessage(later ? tr("Next recording starts at %1").arg(p->now.toString(QStringLiteral("HH:mm:ss"))) : QString());
            applySound();
        }
    }
}

// Looking things up holds up the recorder's video for a second or two each time, so that starts
// once every camera shows something or has given up, and nobody is still jumping about.
void PlaybackView::picturesFirst()
{
    if (!m_lookLater->isActive() || m_lookLater->remainingTime() < 700)
        return;
    for (const Pane *p : onScreen())
        if (m_now.isValid() && !p->over && !p->view->hasPicture())
            return;
    m_lookLater->start(700);
}

void PlaybackView::setPaused(bool on)
{
    if (!hasPicture() && !on)
        return;
    m_paused = on;
    for (Pane *p : onScreen()) {
        p->movedAt = QDateTime::currentMSecsSinceEpoch();
        p->view->setPaused(on || p->waiting);
    }
    updateControls();
}

void PlaybackView::leave()
{
    m_preview->leave();
    m_sync->stop();
    for (Pane *p : std::as_const(m_panes)) {
        p->feed->stop();
        p->view->stop();
    }
}

void PlaybackView::enlarge(int channel)
{
    m_preview->drop();
    if (channel >= 0 && (m_shown.size() < 2 || !m_shown.contains(channel)))
        channel = -1;
    if (channel == m_single)
        return;
    m_single = channel;
    restart();
    emit enlargedChanged();
}

void PlaybackView::changeEvent(QEvent *e)
{
    QWidget::changeEvent(e);
    if (e->type() == QEvent::PaletteChange && m_day.isValid())
        paintMonth();
}

bool PlaybackView::escape()
{
    if (MpvWidget *v = video(); v && v->zoom() > 1) {
        v->resetZoom();
        return true;
    }
    if (m_single >= 0) {
        enlarge(-1);
        return true;
    }
    return false;
}

void PlaybackView::setClear(bool on)
{
    const bool was = m_clear || m_boxes;
    m_clear = on;
    if (!on && m_boxes) { // boxes only come with full quality
        m_boxes = false;
        emit boxesChanged(false);
    }
    was != on && isVisible() ? restart() : updateControls(); // otherwise on coming back
}

void PlaybackView::setBoxes(bool on)
{
    if (on == m_boxes)
        return;
    const bool was = m_clear || m_boxes;
    m_boxes = on;
    if (!on) {
        m_clear = true; // no need to load the picture again just to hide the boxes
        for (Pane *p : std::as_const(m_panes))
            p->view->setBoxes({});
    }
    !was && onScreen().size() == 1 && isVisible() ? restart() : updateControls(); // otherwise on coming back
}

void PlaybackView::addTool(QAction *a)
{
    auto *b = new QToolButton;
    b->setDefaultAction(a);
    if (a->menu())
        b->setPopupMode(QToolButton::InstantPopup);
    b->setIconSize({20, 20});
    b->setFocusPolicy(Qt::TabFocus);
    auto *bar = static_cast<QHBoxLayout *>(m_options->layout());
    b->setProperty("tight", true);
    bar->insertWidget(bar->indexOf(m_boxButton), b);
    for (auto *x : m_controls->findChildren<QToolButton *>())
        if (x->toolButtonStyle() == Qt::ToolButtonIconOnly && !x->property("round").toBool() && !x->icon().isNull())
            x->setProperty("tight", true); // there are many of them in one row
}

void PlaybackView::setSideEdge(Qt::Edge e)
{
    auto *all = static_cast<QHBoxLayout *>(layout());
    all->removeWidget(m_side);
    all->insertWidget(e == Qt::LeftEdge ? 0 : -1, m_side);
}

void PlaybackView::setFree(int right)
{
    if (std::exchange(m_free, right) != right)
        for (Pane *p : std::as_const(m_panes))
            updateBar(p);
}

void PlaybackView::setLargeOnly(bool on)
{
    m_controls->setVisible(!on);
    m_timelineCard->setVisible(!on);
}

void PlaybackView::step(int seconds)
{
    if (m_now.isValid())
        goTo(m_now.addSecs(seconds));
}

QList<PlaybackView::Still> PlaybackView::stills() const
{
    QList<Still> out;
    for (Pane *p : onScreen())
        if (p->view->hasPicture())
            out << Still{p->view, p->cam.name, p->now.isValid() ? p->now : m_now}; // right at the start its clock isn't known yet
    return out;
}

// Cameras and days

int PlaybackView::kindMask() const
{
    int k = Detection::Visitor;
    for (const auto *b : m_filters)
        if (b->isChecked())
            k |= b->property("kind").toInt();
    return k & Detection::Motion ? k | Detection::Other : k;
}

QString PlaybackView::nameOf(int channel) const
{
    for (const Camera &c : m_cams)
        if (c.channel == channel)
            return c.name;
    return {};
}

void PlaybackView::setCameras(const QList<Camera> &cams)
{
    cancelSearch();
    while (!m_panes.isEmpty())
        removePane(m_panes.first());
    m_cams = cams;
    m_shown.clear();
    m_away.clear();
    m_single = -1;
    m_detections.clear();
    m_footage.clear();
    m_months.clear();
    m_monthFailed.clear();
    m_events.clear();
    m_lookLater->stop();
    m_day = {};
    m_now = {};
    fillCameras();
    updateControls();
}

void PlaybackView::setGroups(const QList<CameraGroup> &all)
{
    m_groups = all;
    fillCameras();
}

void PlaybackView::fillCameras()
{
    m_pick->fill(m_cams, m_groups, QSet<int>(m_shown.begin(), m_shown.end()) + m_away);
    m_pick->setVisible(m_cams.size() > 1);
}

void PlaybackView::toggleCamera(int channel)
{
    auto all = m_shown;
    if (!all.removeOne(channel))
        all << channel;
    const auto away = m_away;
    if (!all.isEmpty())
        showCameras(all);
    m_away = away;
    fillCameras();
}

void PlaybackView::choose(const QSet<int> &cameras)
{
    QList<int> wanted;
    auto away = cameras;
    for (const Camera &c : std::as_const(m_cams))
        if (const int first = devices::firstLens(c.channel); cameras.isEmpty() || cameras.contains(first)) {
            wanted << c.channel;
            away.remove(first);
        }
    if (wanted == m_shown)
        enlarge(-1); // and what plays goes on playing
    else
        showCameras(wanted);
    m_away = away;
    fillCameras();
}

void PlaybackView::showCameras(const QList<int> &channels)
{
    m_preview->drop();
    QList<int> wanted;
    for (const Camera &c : std::as_const(m_cams)) // always in the same order, so cameras don't jump about
        if (channels.contains(c.channel))
            wanted << c.channel;
    if (wanted.isEmpty())
        return;
    const auto old = m_panes;
    for (Pane *p : old)
        if (!wanted.contains(p->cam.channel))
            removePane(p);
    for (const Camera &c : std::as_const(m_cams))
        if (wanted.contains(c.channel) && !pane(c.channel))
            addPane(c);
    if (m_shown != wanted)
        m_away.clear();
    m_shown = wanted;
    m_single = -1;
    fillCameras();
    emit channelsChanged();
    for (Pane *p : std::as_const(m_panes)) {
        p->view->resetZoom();
        if (wanted.size() == 1)
            p->muted = false;
    }
    const QDate day = m_day.isValid() ? m_day : QDate::currentDate();
    const qint64 clock = QDateTime::currentMSecsSinceEpoch();
    if (day == QDate::currentDate()) // today keeps growing
        for (int ch : std::as_const(m_shown))
            if (clock - m_lookedAt.value(ch) > 120000) {
                m_detections.remove(ch);
                m_footage.remove(ch);
            }
    if (day != m_day)
        loadDay(day);
    mergeDay();
    paintMonth();
    if (!m_now.isValid())
        m_lookLater->start(300);
    restart(); // the same moment, seen from these cameras
}

QString PlaybackView::monthKey(int channel) const
{
    const QDate today = QDate::currentDate();
    const int y = m_calendar->yearShown(), m = m_calendar->monthShown();
    const bool growing = today.year() == y && today.month() == m;
    return QStringLiteral("%1 %2 %3 %4").arg(channel).arg(y).arg(m).arg(growing ? today.day() : 0);
}

// Days with footage from any of the cameras on the page get a dot.
void PlaybackView::paintMonth()
{
    QSet<int> days;
    bool complete = !m_shown.isEmpty();
    for (int ch : std::as_const(m_shown)) {
        complete &= m_months.contains(monthKey(ch)) && !m_monthFailed.contains(monthKey(ch));
        for (int d : m_months.value(monthKey(ch)))
            days << d;
    }
    m_calendar->setRecorded(days, complete);
    m_dayPick->setRecorded(days, complete);
    const QSignalBlocker quiet(m_dayPick);
    m_dayPick->setCurrentPage(m_calendar->yearShown(), m_calendar->monthShown());
}

void PlaybackView::loadDay(const QDate &day)
{
    m_preview->drop();
    if (m_day != day) {
        cancelSearch(); // what it finds belongs to the day before
        m_sync->stop();
        for (Pane *p : std::as_const(m_panes)) {
            p->feed->stop();
            p->view->stop();
            p->view->setMessage({});
        }
        m_now = {};
        m_clock->setText(day.toString(QStringLiteral("ddd d MMM  ▾")));
        m_detections.clear();
        m_footage.clear();
    }
    m_day = day;
    m_opened.start();
    m_markIn = {};
    {
        const QSignalBlocker block(m_calendar), other(m_dayPick);
        m_calendar->setSelectedDate(day);
        m_dayPick->setSelectedDate(day);
    }
    m_timeline->setDay(day);
    mergeDay();
    arrange();
    updateControls();
    m_lookLater->start(300); // unless a picture is asked for first
}

// Fetches whatever is still missing, one thing at a time: footage, detections, then the calendar.
void PlaybackView::lookUp()
{
    if (m_looking || m_search || m_lookLater->isActive() || !m_day.isValid())
        return;
    const QDate day = m_day;
    const auto failed = [this](const QString &e) {
        m_looking = false;
        emit message(e);
        lookUp();
    };
    auto order = m_shown; // first those that didn't play, to tell why
    std::stable_partition(order.begin(), order.end(), [this](int ch) { return pane(ch) && !pane(ch)->error.isEmpty(); });
    for (int ch : std::as_const(order))
        if (!m_footage.contains(ch)) {
            m_looking = true;
            runAsync(this, [=, d = devices::of(ch)] { return NvrHttp(d.ep, d.cert).footage(ch, day); }, [=, this](const QList<Span> &s) {
                m_looking = false;
                if (day == m_day) {
                    m_footage[ch] = s;
                    if (Pane *p = pane(ch); p && !p->error.isEmpty())
                        explain(p);
                    m_lookedAt[ch] = QDateTime::currentMSecsSinceEpoch();
                    mergeDay();
                }
                lookUp();
            }, [=, this](const QString &e) {
                if (day == m_day)
                    m_footage[ch] = {}; // carry on with the others
                failed(e);
            });
            return;
        }
    // The row of pictures is what people look at first, and a recorder is slow at two things at once. But not forever.
    if (m_film->busy() && m_opened.isValid() && m_opened.elapsed() < kPicturesFirst) {
        m_lookLater->start(400);
        return;
    }
    for (const Camera &c : std::as_const(m_cams))
        if (m_shown.contains(c.channel) && !m_detections.contains(c.channel)) {
            loadDetections(c);
            return;
        }
    const int year = m_calendar->yearShown(), month = m_calendar->monthShown();
    for (int ch : std::as_const(m_shown))
        if (const QString key = monthKey(ch); !m_months.contains(key)) {
            m_looking = true;
            runAsync(this, [=, d = devices::of(ch)] { return NvrHttp(d.ep, d.cert).daysWithFootage(ch, year, month); }, [=, this](const QList<int> &days) {
                m_looking = false;
                m_months[key] = days;
                paintMonth();
                lookUp();
            }, [=, this](const QString &e) {
                m_months[key] = {}; // carry on with the others
                m_monthFailed << key;
                failed(e);
            });
            return;
        }
}

// One timeline for all cameras on the page.
void PlaybackView::mergeDay()
{
    QList<Span> spans, joined;
    m_events.clear();
    for (int ch : std::as_const(m_shown)) {
        spans += m_footage.value(ch);
        for (const Detection &d : m_detections.value(ch))
            m_events << Event{d, ch};
    }
    std::sort(spans.begin(), spans.end(), [](const auto &a, const auto &b) { return a.start < b.start; });
    for (const Span &s : std::as_const(spans)) {
        if (!joined.isEmpty() && s.start <= joined.last().end)
            joined.last().end = qMax(joined.last().end, s.end);
        else
            joined << s;
    }
    std::stable_sort(m_events.begin(), m_events.end(), [](const auto &a, const auto &b) { return a.what.start < b.what.start; });
    QList<Detection> plain;
    for (const Event &e : std::as_const(m_events))
        plain << e.what;
    m_timeline->setFootage(joined);
    m_timeline->setDetections(plain);
    fillEvents();
}

void PlaybackView::cancelSearch()
{
    if (!m_search)
        return;
    QMutexLocker lock(&m_search->mutex);
    m_search->cancelled = true;
    if (m_search->session)
        m_search->session->cancel();
    lock.unlock();
    m_search.reset();
}

void PlaybackView::loadDetections(const Camera &cam)
{
    auto search = std::make_shared<Search>();
    m_search = search;
    fillEvents();
    const auto ep = devices::of(cam.channel).ep;
    const QDate day = m_day;
    runAsync(this, [=] {
        bc::Session s(ep);
        struct Register {
            Search *search;
            Register(Search *q, bc::Session *s) : search(q)
            {
                QMutexLocker lock(&q->mutex);
                if (q->cancelled)
                    throw bc::Cancelled();
                q->session = s;
            }
            ~Register() { QMutexLocker lock(&search->mutex); search->session = nullptr; }
        } reg(search.get(), &s);
        s.login();
        return recordings::detections(s, cam, QDateTime(day, QTime(0, 0)), QDateTime(day, QTime(23, 59, 59)));
    }, [=, this](const QList<Detection> &d) {
        if (search != m_search)
            return;
        m_search.reset();
        m_detections[cam.channel] = d;
        mergeDay();
        lookUp();
    }, [=, this](const QString &e) {
        if (search != m_search)
            return;
        m_search.reset();
        m_detections[cam.channel] = {}; // carry on with the others
        emit message(tr("%1: %2").arg(cam.name, e));
        fillEvents();
        lookUp();
    });
}

void PlaybackView::fillEvents()
{
    m_filters.last()->setVisible(std::any_of(m_events.begin(), m_events.end(), [](const Event &e) { return e.what.kinds & Detection::Special; }));
    m_list->clear();
    const int mask = kindMask();
    for (int i = int(m_events.size()) - 1; i >= 0; --i) { // latest first
        const Detection &d = m_events[i].what;
        if (!(d.kinds & mask))
            continue;
        QString text = QStringLiteral("%1   %2").arg(d.start.toString(QStringLiteral("HH:mm:ss")), Timeline::names(d.kinds));
        if (m_shown.size() > 1)
            text += QStringLiteral("  ·  ") + nameOf(m_events[i].channel);
        auto *item = new QListWidgetItem(Timeline::dot(Timeline::colour(Timeline::mainKind(d.kinds))), text, m_list);
        item->setData(Qt::UserRole, i);
        item->setToolTip(theme::tip(tr("%1, lasted %2 s").arg(nameOf(m_events[i].channel)).arg(d.start.secsTo(d.end))));
    }
    const int n = m_list->count();
    const QString count = n == 1 ? tr("1 detection") : tr("%1 detections").arg(n);
    bool missing = false;
    for (int ch : std::as_const(m_shown))
        missing = missing || !m_detections.contains(ch);
    if (missing)
        m_eventTitle->setText(n ? tr("%1, still loading…").arg(count) : tr("Loading detections…"));
    else
        m_eventTitle->setText(n ? count : tr("No detections"));
}

void PlaybackView::jumpEvent(int direction)
{
    const QDateTime from = m_now.isValid() ? m_now : QDateTime(m_day, QTime(direction > 0 ? 0 : 23, 0));
    const int mask = kindMask();
    QDateTime found;
    for (const Event &e : std::as_const(m_events)) {
        if (!(e.what.kinds & mask))
            continue;
        if (direction > 0 && e.what.start > from.addSecs(4)) {
            found = e.what.start;
            break;
        }
        if (direction < 0 && e.what.start < from.addSecs(-4))
            found = e.what.start;
    }
    if (found.isValid())
        goTo(found.addSecs(-3));
}

void PlaybackView::clipRange(QDateTime &from, QDateTime &to) const
{
    if (m_timeline->hasSelection()) {
        from = m_timeline->selectionStart();
        to = m_timeline->selectionEnd();
    } else if (m_now.isValid()) {
        from = m_now.addSecs(-30);
        to = m_now.addSecs(30);
    }
}

void PlaybackView::selectRange(const QDateTime &a, const QDateTime &b) { m_timeline->setSelection(a, b); }

void PlaybackView::keyPressEvent(QKeyEvent *e)
{
    switch (e->key()) {
    case Qt::Key_Space: setPaused(!m_paused); break;
    case Qt::Key_Left: step(-10); break;
    case Qt::Key_Right: step(10); break;
    case Qt::Key_N: jumpEvent(1); break;
    case Qt::Key_P: jumpEvent(-1); break;
    case Qt::Key_M: m_mute->click(); break;
    case Qt::Key_E: emit sideWanted(); break;
    case Qt::Key_B: m_boxButton->click(); break;
    case Qt::Key_S: m_save->click(); break;
    case Qt::Key_C: m_cut->click(); break;
    case Qt::Key_I:
        m_markIn = m_now;
        if (m_now.isValid())
            m_timeline->setSelection(m_now, m_now);
        break;
    case Qt::Key_O:
        if (m_markIn.isValid() && m_now.isValid())
            m_timeline->setSelection(m_markIn, m_now);
        break;
    default: QWidget::keyPressEvent(e);
    }
}
