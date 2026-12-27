// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "EventsPage.h"
#include "DayCalendar.h"
#include "Async.h"
#include "Devices.h"
#include "EventWork.h"
#include "MpvWidget.h"
#include "RecordingFeed.h"
#include "Theme.h"
#include "Timeline.h"

#include <QComboBox>
#include <QCryptographicHash>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QStandardPaths>
#include <QTimer>
#include <QToolButton>
#include <QWidgetAction>

static constexpr int kBefore = 3, kAfter = 5; // seconds around an event

// Where the player is in the event; a click goes there.
class EventBar : public QWidget
{
public:
    std::function<void(double)> clicked;
    explicit EventBar(QWidget *parent = nullptr) : QWidget(parent)
    {
        setFixedHeight(18);
        setCursor(Qt::PointingHandCursor);
    }
    void set(double at, double from, double to)
    {
        m_at = at;
        m_from = from;
        m_to = to;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        const auto &c = theme::now();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        const QRectF line(0, height() / 2.0 - 3, width(), 6);
        p.setBrush(c.hover);
        p.drawRoundedRect(line, 3, 3);
        p.setBrush(c.muted); // the event itself, within what is played
        p.drawRoundedRect(QRectF(m_from * width(), line.y(), (m_to - m_from) * width(), 6), 3, 3);
        p.setBrush(c.accent);
        p.drawRoundedRect(QRectF(0, line.y(), m_at * width(), 6), 3, 3);
        p.drawEllipse(QPointF(qBound(6.0, m_at * width(), width() - 6.0), height() / 2.0), 6, 6);
    }
    void mousePressEvent(QMouseEvent *e) override
    {
        if (e->button() == Qt::LeftButton && clicked && width() > 0)
            clicked(qBound(0.0, e->position().x() / width(), 1.0));
    }

private:
    double m_at = 0, m_from = 0, m_to = 1;
};

// A menu of check boxes that stays open while they are clicked.
class Checklist : public QMenu
{
public:
    using QMenu::QMenu;

protected:
    void mouseReleaseEvent(QMouseEvent *e) override
    {
        QAction *a = actionAt(e->position().toPoint());
        a && a->isCheckable() && a->isEnabled() ? a->trigger() : QMenu::mouseReleaseEvent(e);
    }
    void keyPressEvent(QKeyEvent *e) override
    {
        QAction *a = activeAction();
        a && a->isCheckable() && (e->key() == Qt::Key_Space || e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) ? a->trigger() : QMenu::keyPressEvent(e);
    }
};

EventsPage::EventsPage(QWidget *parent) : QWidget(parent)
{
    setFocusPolicy(Qt::StrongFocus);
    const auto button = [this](const QString &icon, const QString &tip, auto fn) {
        auto *b = new QToolButton;
        b->setIcon(theme::icon(icon));
        b->setIconSize({20, 20});
        b->setToolTip(tip);
        b->setAccessibleName(tip);
        b->setFocusPolicy(Qt::TabFocus);
        connect(b, &QToolButton::clicked, this, fn);
        return b;
    };

    auto *bar = new QHBoxLayout;
    bar->setSpacing(6);
    bar->addWidget(button(QStringLiteral("previous"), tr("Previous day"), [this] { setDay(m_day.addDays(-1)); }));
    m_dayButton = new QToolButton;
    m_dayButton->setToolTip(tr("Pick a day"));
    m_dayButton->setPopupMode(QToolButton::InstantPopup);
    m_dayButton->setFocusPolicy(Qt::TabFocus);
    m_dayButton->setMinimumWidth(110);
    auto *menu = new QMenu(this);
    auto *holder = new QWidgetAction(menu);
    m_calendar = new DayCalendar;
    m_calendar->setMinimumWidth(300);
    holder->setDefaultWidget(m_calendar);
    menu->addAction(holder);
    m_dayButton->setMenu(menu);
    connect(m_calendar, &QCalendarWidget::currentPageChanged, this, [this] {
        m_monthWanted |= m_calendar->isVisible(); // and not just because of another day
        markDays();
    });
    connect(menu, &QMenu::aboutToShow, this, [this] {
        m_monthFailed.clear();
        m_monthWanted = true;
        markDays();
    });
    connect(m_calendar, &QCalendarWidget::clicked, this, [this, menu](const QDate &d) {
        menu->hide();
        setDay(d);
    });
    bar->addWidget(m_dayButton);
    m_later = button(QStringLiteral("next"), tr("Next day"), [this] { setDay(m_day.addDays(1)); });
    bar->addWidget(m_later);
    m_cameraMenu = new Checklist(this);
    m_cameraMenu->setObjectName(QStringLiteral("eventCameras"));
    m_cameraButton = new QToolButton;
    m_cameraButton->setObjectName(QStringLiteral("eventCamerasButton"));
    m_cameraButton->setIcon(theme::icon(QStringLiteral("camera")));
    m_cameraButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_cameraButton->setPopupMode(QToolButton::InstantPopup);
    m_cameraButton->setMenu(m_cameraMenu);
    m_cameraButton->setFocusPolicy(Qt::TabFocus);
    m_cameraButton->setProperty("chip", true);
    bar->addWidget(m_cameraButton);
    const std::pair<int, QString> kinds[] = {{Detection::Person, tr("People")}, {Detection::Vehicle, tr("Vehicles")}, {Detection::Animal, tr("Animals")},
                                             {Detection::Visitor, tr("Doorbell")}, {Detection::Motion, tr("Motion")}, {Detection::Special, tr("Packages, lines and zones")}};
    for (const auto &[kind, name] : kinds) {
        auto *b = new QToolButton;
        b->setIcon(Timeline::dot(Timeline::colour(kind)));
        b->setText(name);
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        b->setProperty("chip", true);
        b->setCheckable(true);
        b->setChecked(kind != Detection::Motion);
        b->setProperty("kind", kind);
        b->setFocusPolicy(Qt::TabFocus);
        if (kind == Detection::Motion)
            b->setToolTip(tr("Motion the camera couldn't identify. There can be a lot of it."));
        connect(b, &QToolButton::toggled, this, [this] {
            m_asked.reset(); // from here on the buttons decide
            fill();
        });
        bar->addWidget(b);
        m_kinds << b;
    }
    bar->addStretch();
    m_step = new QComboBox;
    m_step->setAccessibleName(tr("Pictures in an expanded row"));
    m_step->setToolTip(m_step->accessibleName());
    for (int s : {1, 2, 5, 10})
        m_step->addItem(s == 1 ? tr("Every second") : tr("Every %1 seconds").arg(s), s);
    connect(m_step, &QComboBox::currentIndexChanged, this, [this] { m_list->setStep(m_step->currentData().toInt()); });
    bar->addWidget(m_step);

    m_count = new QLabel;
    m_count->setObjectName(QStringLiteral("muted"));
    m_count->setTextFormat(Qt::PlainText);
    m_count->setWordWrap(true); // it can say a lot, and must not make the window wider
    m_count->setAccessibleName(tr("Number of events"));
    m_list = new EventList(&m_store);
    connect(m_list, &EventList::picked, this, &EventsPage::play);
    auto *left = new QVBoxLayout;
    left->setSpacing(8);
    left->addWidget(m_count);
    left->addWidget(m_list, 1);

    // The player
    m_side = new QWidget;
    m_side->setMinimumWidth(320);
    m_side->installEventFilter(this);
    m_video = new MpvWidget(MpvWidget::Mode::Recording);
    m_video->setMinimumSize(0, 0);
    m_feed = new RecordingFeed(m_video);
    m_bar = new EventBar;
    m_bar->clicked = [this](double part) {
        if (!m_event)
            return;
        const Detection &d = m_event->what;
        const qint64 whole = d.start.msecsTo(d.end) + (kBefore + kAfter) * 1000;
        play(-1, int(part * double(whole) / 100) - kBefore * 10);
    };
    m_controls = new QWidget;
    auto *controls = new QHBoxLayout(m_controls);
    controls->setContentsMargins(0, 0, 0, 0);
    controls->setSpacing(4);
    controls->addWidget(button(QStringLiteral("previous"), tr("Previous event (Up)"), [this] { m_list->select(m_list->selected() - 1, true); }));
    m_play = button(QStringLiteral("play"), tr("Play or pause (Space)"), [this] { setPaused(!m_paused); });
    m_play->setProperty("round", true);
    controls->addWidget(m_play);
    controls->addWidget(button(QStringLiteral("next"), tr("Next event (Down)"), [this] { m_list->select(m_list->selected() + 1, true); }));
    m_sound = button(QStringLiteral("sound"), tr("Mute or unmute (M)"), [this] {
        m_muted = !m_muted;
        m_video->setMuted(m_muted);
        showPlayer();
    });
    controls->addWidget(m_sound);
    m_clock = new QLabel;
    m_clock->setObjectName(QStringLiteral("title"));
    QFont clock = m_clock->font();
    clock.setFeature("tnum", 1);
    m_clock->setFont(clock);
    controls->addSpacing(6);
    controls->addWidget(m_clock);
    controls->addStretch();
    m_title = new QLabel;
    m_title->setObjectName(QStringLiteral("title"));
    m_about = new QLabel;
    m_about->setObjectName(QStringLiteral("muted"));
    for (auto *l : {m_title, m_about}) {
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(true);
    }
    m_open = new QPushButton(tr("Open in Recordings"));
    m_open->setToolTip(tr("View the timeline, compare cameras or start a cut (R)"));
    connect(m_open, &QPushButton::clicked, this, [this] {
        if (m_event)
            emit openRequested(m_event->channel, m_now.isValid() ? m_now : m_event->what.start, m_event->what.start.addSecs(-kAfter), m_event->what.end.addSecs(kAfter));
    });
    m_save = new QPushButton(tr("Save clip"));
    m_save->setIcon(theme::icon(QStringLiteral("save"), QColor(0x231500)));
    m_save->setProperty("primary", true);
    m_save->setToolTip(tr("Save the whole event, plus a few seconds before and after (S)"));
    connect(m_save, &QPushButton::clicked, this, [this] {
        if (m_event)
            emit saveRequested({m_event->channel}, m_event->what.start.addSecs(-kAfter), m_event->what.end.addSecs(kAfter));
    });
    auto *actions = new QHBoxLayout;
    actions->addStretch();
    actions->addWidget(m_open);
    actions->addWidget(m_save);
    auto *right = new QVBoxLayout(m_side);
    right->setContentsMargins(0, 0, 0, 0);
    right->setSpacing(8);
    right->addWidget(m_video);
    right->addWidget(m_bar);
    right->addWidget(m_controls);
    right->addWidget(m_title);
    right->addWidget(m_about);
    right->addLayout(actions);
    right->addStretch();

    connect(m_video, &MpvWidget::videoSizeChanged, this, &EventsPage::shape);
    connect(m_video, &MpvWidget::clicked, this, [this] { setPaused(!m_paused); });
    connect(m_video, &MpvWidget::started, this, [this] { next(); }); // pictures may go on
    connect(m_video, &MpvWidget::ended, this, [this](const QString &) {
        m_over = m_paused = true;
        showPlayer();
        next();
    });
    connect(m_feed, &RecordingFeed::failed, this, [this](const QString &e) {
        m_video->stop();
        m_over = m_paused = true;
        m_video->setMessage(e.contains(QStringLiteral("refused the recording")) ? tr("No recording at this time") : tr("Couldn't play the recording. Try again in a moment"));
        showPlayer();
        next();
    });
    connect(m_video, &MpvWidget::positionChanged, this, [this](double s) {
        const QDateTime t = m_feed->timeAt(s);
        if (!m_event || !t.isValid() || !m_video->hasPicture())
            return;
        m_now = t;
        m_video->setTime(t);
        m_video->setBoxes(m_boxes ? m_feed->boxesAt(s) : QList<Box>());
        showPlayer();
    });

    auto *middle = new QHBoxLayout;
    middle->setSpacing(14);
    middle->addLayout(left, 3);
    middle->addWidget(m_side, 2);
    auto *all = new QVBoxLayout(this);
    all->setContentsMargins(0, 0, 0, 0);
    all->setSpacing(10);
    all->addLayout(bar);
    all->addLayout(middle, 1);

    m_soon = new QTimer(this); // while scrolling, wait until it rests
    m_soon->setSingleShot(true);
    m_soon->setInterval(120);
    connect(m_soon, &QTimer::timeout, this, &EventsPage::next);
    connect(m_list, &EventList::viewChanged, m_soon, qOverload<>(&QTimer::start));
    m_again = new QTimer(this); // today keeps growing
    m_again->setInterval(60000);
    connect(m_again, &QTimer::timeout, this, [this] {
        if (m_today != QDate::currentDate())
            nameDay(); // midnight has passed
        next();
    });
    m_day = QDate::currentDate();
    showPlayer();
}

EventsPage::~EventsPage()
{
    cancel();
    m_video->disconnect(this);
    m_feed->disconnect(this);
}

void EventsPage::setCameras(const QList<Camera> &cams)
{
    cancel();
    stopPlayer();
    m_cams = cams;
    m_found.clear();
    m_foundAt.clear();
    m_months.clear();
    m_monthFailed.clear();
    // Other recorders have other pictures; their addresses aren't for others to read.
    QByteArray where;
    for (const Device &d : devices::all())
        where += (d.number ? '\n' + QByteArray::number(d.number) + ' ' : QByteArray()) + d.ep.host.toUtf8();
    const QString name = QString::fromLatin1(QCryptographicHash::hash(where, QCryptographicHash::Sha256).toHex().left(12));
    const QString base = root.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/events") : root;
    m_store.open(base + u'/' + name);
    QThreadPool::globalInstance()->start([base] { EventStore::prune(base, 500'000'000); });
    fillCameras();
    m_list->setItems({});
    setDay(m_day);
}

void EventsPage::setOnline(int channel, bool on)
{
    for (Camera &c : m_cams)
        if (c.channel == channel) {
            c.online = on;
        }
    fillCameras();
    fill();
    if (on && m_active)
        next();
}

void EventsPage::enter()
{
    m_active = true;
    m_store.forgetFailures();
    m_again->start();
    if (const QDate today = QDate::currentDate(); m_today != today) // open since yesterday
        m_day == m_today ? setDay(today) : nameDay();
    if (takeKnown())
        fill();
    playAsked();
    next();
}

void EventsPage::leave()
{
    if (!m_active)
        return;
    m_active = false;
    m_again->stop();
    cancel();
    stopPlayer();
    if (std::exchange(m_asked, std::nullopt))
        fill();
}

void EventsPage::openEvent(const EventList::Item &event)
{
    if (event.what.start.date() != m_day)
        setDay(event.what.start.date());
    m_asked = event;
    m_toPlay = m_inView = true;
    fill();
    if (m_active)
        playAsked();
}

void EventsPage::playAsked()
{
    if (!m_asked || !std::exchange(m_toPlay, false))
        return;
    m_list->select(askedAt(), true);
    // The list only gets its size once the page has been shown.
    QTimer::singleShot(0, this, [this] {
        if (m_asked && m_list->selected() == askedAt())
            m_list->select(m_list->selected(), false);
    });
}

int EventsPage::askedAt() const
{
    int at = -1;
    for (int i = 0; m_asked && i < m_list->items().size(); ++i)
        if (const auto &x = m_list->items()[i]; x.channel == m_asked->channel && x.what.start == m_asked->what.start && (at < 0 || x.what.end == m_asked->what.end))
            at = i;
    return at;
}

// What the alerts beside live video have found since.
bool EventsPage::takeKnown()
{
    bool any = false;
    for (const Camera &c : std::as_const(m_cams)) {
        const auto *known = m_store.found(c.channel, m_day);
        if (!known || (m_day != QDate::currentDate() && !known->whole(m_day)) || known->until.toMSecsSinceEpoch() <= m_foundAt.value(c.channel))
            continue;
        m_found[c.channel] = known->all;
        m_foundAt[c.channel] = known->until.toMSecsSinceEpoch();
        any = true;
    }
    return any;
}

void EventsPage::setDay(const QDate &day)
{
    const QDate today = QDate::currentDate(), d = qMin(day, today);
    if (d != m_day) {
        cancel();
        stopPlayer();
        m_found.clear();
        m_foundAt.clear();
        m_asked.reset();
        m_list->setItems({});
    }
    m_day = d;
    takeKnown();
    nameDay();
    m_calendar->setSelectedDate(d);
    m_store.loadDay(d);
    fill();
    next();
}

void EventsPage::nameDay()
{
    m_today = QDate::currentDate();
    m_calendar->untilToday();
    m_dayButton->setText(m_day == m_today ? tr("Today") : m_day == m_today.addDays(-1) ? tr("Yesterday") : m_day.toString(QStringLiteral("ddd d MMM yyyy")));
    m_later->setEnabled(m_day < m_today);
}

QSet<int> EventsPage::chosen() const
{
    QSet<int> out;
    for (const Camera &c : m_cams)
        if (m_chosen.contains(c.channel))
            out << c.channel;
    return out.size() == m_cams.size() ? QSet<int>() : out;
}

bool EventsPage::shows(int channel) const
{
    const auto some = chosen();
    return some.isEmpty() || some.contains(channel);
}

void EventsPage::choose(const QSet<int> &channels)
{
    m_chosen = channels;
    m_asked.reset();
    fillCameras();
    fill();
    next(); // their events first, if they are not there yet
    emit cameraChanged();
}

QString EventsPage::monthKey(int channel) const
{
    const QDate today = QDate::currentDate();
    const int y = m_calendar->yearShown(), m = m_calendar->monthShown();
    const bool growing = today.year() == y && today.month() == m;
    return QStringLiteral("%1 %2 %3 %4").arg(channel).arg(y).arg(m).arg(growing ? today.day() : 0);
}

void EventsPage::markDays()
{
    QSet<int> days;
    int missing = -1;
    bool complete = !m_cams.isEmpty();
    for (const Camera &c : std::as_const(m_cams)) {
        if (!shows(c.channel))
            continue;
        const QString key = monthKey(c.channel);
        const auto known = m_months.constFind(key);
        if (known != m_months.constEnd()) {
            for (int d : *known)
                days << d;
            continue;
        }
        complete = false;
        if (missing < 0 && c.online && !m_monthFailed.contains(key))
            missing = c.channel;
    }
    m_calendar->setRecorded(days, complete);
    if (missing < 0)
        m_monthWanted = false;
    if (m_monthBusy || !m_monthWanted)
        return;
    m_monthBusy = true;
    const int year = m_calendar->yearShown(), month = m_calendar->monthShown();
    runAsync(this, [=, d = devices::of(missing)] { return NvrHttp(d.ep, d.cert).daysWithFootage(missing, year, month); },
             [this, key = monthKey(missing)](const QList<int> &found) {
        m_monthBusy = false;
        m_months[key] = found;
        markDays();
    }, [this, key = monthKey(missing)](const QString &) { // it is in the log; the calendar works without
        m_monthBusy = false;
        m_monthFailed << key;
        markDays();
    });
}

void EventsPage::toggleCamera(int channel)
{
    auto some = chosen().isEmpty() ? QSet<int>() : m_chosen; // with those of a recorder that is off just now
    if (!some.remove(channel))
        some << channel;
    choose(some);
    emit chosenByHand(chosen().isEmpty() ? QSet<int>() : m_chosen);
}

void EventsPage::fillCameras()
{
    const auto some = chosen();
    QStringList names;
    for (const Camera &c : std::as_const(m_cams))
        if (some.contains(c.channel))
            names << c.name;
    const CameraGroup *group = nullptr;
    for (const CameraGroup &g : std::as_const(m_groups))
        if (!group && !some.isEmpty() && thereOf(g) == some)
            group = &g;
    const QString what = group ? fontMetrics().elidedText(group->name, Qt::ElideRight, 150) : names.isEmpty() ? tr("All cameras") : names.size() == 1 ? names.first() : tr("%1 cameras").arg(names.size());
    m_cameraButton->setText(QString(what).replace(u'&', QStringLiteral("&&")) + QStringLiteral("  ▾"));
    const QString tip = names.size() > 1 ? tr("Events from: %1").arg(names.join(QStringLiteral(", "))) : tr("Choose which cameras to show events from");
    m_cameraButton->setToolTip(theme::tip(tip));
    m_cameraButton->setAccessibleName(QStringLiteral("%1. %2").arg(what, tip));
    // The menu can be open while this runs, so its entries stay unless the cameras are others now.
    enum { Everyone = -1, SaveGroup = -2, EditGroups = -3, Groups = -10 }; // groups count down from there; a line is 0 with a separator
    QList<int> now{Everyone};
    for (const CameraGroup &g : std::as_const(m_groups))
        now << Groups - g.id;
    const qsizetype cameras = now.size();
    for (const Camera &c : std::as_const(m_cams))
        now << c.channel;
    const qsizetype tools = now.size();
    now << SaveGroup;
    if (!m_groups.isEmpty())
        now << EditGroups;
    QList<int> before;
    for (const QAction *a : m_cameraMenu->actions())
        if (!a->isSeparator())
            before << a->data().toInt();
    if (now != before) {
        m_cameraMenu->clear();
        for (qsizetype i = 0; i < now.size(); ++i) {
            if (i == 1 || i == cameras || i == tools)
                m_cameraMenu->addSeparator(); // two in a row look like one
            const int what = now[i];
            auto *a = m_cameraMenu->addAction(QString());
            a->setCheckable(what >= 0 || what == Everyone || what <= Groups);
            a->setData(what);
            connect(a, &QAction::triggered, this, [this, what] {
                if (what >= 0) {
                    toggleCamera(what);
                } else if (what == Everyone) {
                    choose({});
                    emit chosenByHand({});
                } else if (what == SaveGroup) {
                    emit groupWanted(m_chosen, groups::named(m_groups, m_picked) ? m_picked : QString());
                } else if (what == EditGroups) {
                    emit groupsWanted();
                } else if (const CameraGroup *g = groups::find(m_groups, Groups - what)) {
                    m_picked = g->name;
                    const auto its = g->cameras; // choosing may change the list
                    choose(its);
                    emit chosenByHand(its);
                }
            });
        }
    }
    for (QAction *a : m_cameraMenu->actions()) {
        if (a->isSeparator())
            continue;
        const int what = a->data().toInt();
        if (what == Everyone) {
            a->setText(tr("All cameras"));
            a->setChecked(some.isEmpty());
        } else if (what == SaveGroup) {
            a->setText(tr("Save as group…"));
            a->setEnabled(!some.isEmpty());
            a->setToolTip(tr("Choose some of the cameras first"));
        } else if (what == EditGroups) {
            a->setText(tr("Edit groups…"));
        } else if (what <= Groups) {
            const CameraGroup *g = groups::find(m_groups, Groups - what);
            a->setText(QString(g->name).replace(u'&', QStringLiteral("&&")));
            a->setChecked(group && group->id == g->id);
            a->setEnabled(!groups::there(*g, m_cams).isEmpty());
        } else {
            a->setChecked(some.contains(what));
            for (const Camera &c : std::as_const(m_cams))
                if (c.channel == what)
                    a->setText(QString(c.online ? c.name : tr("%1 (offline)").arg(c.name)).replace(u'&', QStringLiteral("&&")));
        }
    }
}

QSet<int> EventsPage::thereOf(const CameraGroup &g) const
{
    const auto out = groups::there(g, m_cams);
    return out.size() == m_cams.size() ? QSet<int>() : out;
}

void EventsPage::setGroups(const QList<CameraGroup> &all)
{
    m_groups = all;
    fillCameras();
}

int EventsPage::kindMask() const
{
    int k = 0;
    for (const auto *b : m_kinds)
        if (b->isChecked())
            k |= b->property("kind").toInt();
    return k;
}

bool EventsPage::loaded() const
{
    for (const Camera &c : m_cams)
        if (c.online && shows(c.channel) && !m_found.contains(c.channel))
            return false;
    return true;
}

void EventsPage::setRecognises(const QHash<int, int> &able)
{
    m_able = able;
    fill();
}

void EventsPage::fill()
{
    const int mask = kindMask();
    constexpr int known = Detection::Person | Detection::Vehicle | Detection::Animal | Detection::Visitor | Detection::Special;
    QList<EventList::Item> items;
    bool special = false;
    int unrecognised = 0, filtered = 0, filteredKinds = 0; // left out by the buttons: plain motion, and all else
    std::optional<EventList::Item> asked = m_asked; // as it is known by now, since it may have gone on
    if (asked)
        for (const Detection &d : m_found.value(asked->channel))
            if (d.start == m_asked->what.start) {
                asked->what = d;
                if (d.end == m_asked->what.end)
                    break;
            }
    const auto isAsked = [&](const Detection &d, int channel) { return asked && channel == asked->channel && d.start == asked->what.start && d.end == asked->what.end; };
    const auto left = [&](const Detection &d) { return d.kinds & known ? !(d.kinds & mask & known) : !(mask & Detection::Motion); };
    for (const Camera &c : std::as_const(m_cams)) {
        if (!shows(c.channel))
            continue;
        for (const Detection &d : m_found.value(c.channel)) {
            special |= (d.kinds & Detection::Special) != 0;
            if (isAsked(d, c.channel))
                continue; // comes below, whatever the buttons say
            const bool motion = !(d.kinds & known);
            if (left(d)) {
                unrecognised += motion;
                filtered += !motion;
                filteredKinds |= motion ? 0 : d.kinds & known;
                continue;
            }
            items << EventList::Item{d, c.channel, c.name};
        }
    }
    if (asked)
        items << *asked;
    std::stable_sort(items.begin(), items.end(), [](const auto &a, const auto &b) { return a.what.start > b.what.start; }); // latest first
    m_kinds.last()->setVisible(special); // few cameras know them
    m_list->setItems(items);
    const bool all = loaded();
    if (m_asked && m_inView && m_list->selected() == askedAt()) // others may have come in above it
        m_list->select(m_list->selected(), false);
    if (all)
        m_inView = false;
    QStringList text{items.size() == 1 ? tr("1 event") : tr("%1 events").arg(items.size())};
    if (!all)
        text = {items.isEmpty() ? tr("Looking for events…") : tr("%1, still looking…").arg(text.first())};
    if (filtered)
        text << tr("%1 hidden by filters").arg(filtered);
    if (unrecognised)
        text << (unrecognised == 1 ? tr("1 motion-only event hidden") : tr("%1 motion-only events hidden").arg(unrecognised));
    if (asked && (!shows(asked->channel) || left(asked->what))) // the choices stay as they are
        text << tr("also showing the alert you clicked");
    QStringList off; // the buttons that would show them
    for (const auto *b : std::as_const(m_kinds))
        if (!b->isChecked() && (b->property("kind").toInt() & filteredKinds))
            off << b->text();
    m_count->setText(text.join(QStringLiteral("  ·  ")));
    bool blind = !chosen().isEmpty();
    for (int ch : chosen())
        blind &= m_able.value(ch, 1) == 0;
    m_list->setEmptyText(!all ? QString() : filtered ? (filtered == 1 ? tr("1 event is hidden by your filters. To see it, turn on: %1") : tr("%n events are hidden by your filters. To see them, turn on: %1", nullptr, filtered)).arg(off.join(QStringLiteral(", "))) : unrecognised && blind ? (chosen().size() == 1 ? tr("This camera detects motion but can't identify people, vehicles or animals. Turn on Motion to see these events.") : tr("These cameras detect motion but can't identify people, vehicles or animals. Turn on Motion to see these events.")) : unrecognised ? tr("The cameras detected motion but couldn't identify what moved. Turn on Motion to see these events.") : tr("No events found for this day."));
}

// Fetching

void EventsPage::cancel()
{
    if (const auto job = std::exchange(m_job, nullptr))
        job->cancel();
}

void EventsPage::next()
{
    if (!m_active || m_job || !isEnabled())
        return;
    // The player goes first: while it starts, the recorder isn't asked for anything else.
    if (m_event && !m_over && !m_video->hasPicture() && m_wentTo.secsTo(QDateTime::currentDateTime()) < 6) {
        m_soon->start();
        return;
    }
    const qint64 clock = QDateTime::currentMSecsSinceEpoch();
    const auto missing = [&](const Camera &c) { return c.online && !m_found.contains(c.channel); };
    for (const bool mine : {true, false}) // those on screen before the others
        for (const Camera &c : std::as_const(m_cams))
            if (missing(c) && (!mine || shows(c.channel))) {
                findEvents(c);
                return;
            }
    if (const auto w = m_list->wanted()) {
        getPictures(*w);
        return;
    }
    if (m_day == QDate::currentDate())
        for (const Camera &c : std::as_const(m_cams))
            if (c.online && clock - m_foundAt.value(c.channel) > 110000) {
                findEvents(c);
                return;
            }
}

void EventsPage::findEvents(const Camera &cam)
{
    const auto job = m_job = std::make_shared<EventJob>();
    const QDateTime asked = QDateTime::currentDateTime();
    runAsync(this, [job, ep = devices::of(cam.channel).ep, cam, day = m_day] {
        QList<Detection> found;
        job->run(ep, [&](bc::Session &s) { found = recordings::detections(s, cam, QDateTime(day, QTime(0, 0)), QDateTime(day, QTime(23, 59, 59))); });
        return found;
    }, [=, this, day = m_day](const QList<Detection> &d) {
        if (job != m_job)
            return;
        m_job.reset();
        m_found[cam.channel] = d;
        m_foundAt[cam.channel] = QDateTime::currentMSecsSinceEpoch();
        m_store.learn(cam.channel, day, day.startOfDay(), asked, d);
        fill();
        next();
    }, [=, this](const QString &e) {
        if (job != m_job)
            return;
        m_job.reset();
        if (!m_found.contains(cam.channel)) {
            m_found[cam.channel] = {}; // carry on with the others
            emit message(tr("%1: %2").arg(cam.name, e));
        }
        m_foundAt[cam.channel] = QDateTime::currentMSecsSinceEpoch();
        fill();
        next();
    });
}

void EventsPage::getPictures(const EventList::Wanted &w)
{
    const auto job = m_job = std::make_shared<EventJob>();
    const QString key = EventStore::key(w.item.channel, w.item.what), folder = m_store.folder();
    Camera cam;
    for (const Camera &c : std::as_const(m_cams))
        if (c.channel == w.item.channel)
            cam = c;
    const auto got = [=, this](EventStore::Role role, int offset, const QImage &image) { // called off before this page goes
        m_store.add(key, role, offset, image);
        m_list->refresh();
    };
    runAsync(this, [=, seconds = w.seconds, what = w.item.what] {
        EventJob::pictures(job, cam, what, seconds, folder, 3, got);
        return true;
    }, [=, this, seconds = w.seconds](bool) {
        if (job != m_job)
            return;
        m_job.reset();
        if (seconds) {
            m_store.finish(key);
            m_list->setStep(m_step->currentData().toInt()); // there may be a picture more or less than expected
        }
        next();
    }, [=, this](const QString &) {
        if (job != m_job)
            return;
        m_job.reset();
        m_store.fail(key);
        m_list->refresh();
        next();
    });
}

// The player

void EventsPage::play(int index, int offset)
{
    if (index >= 0 && index < m_list->items().size())
        m_event = m_list->items()[index];
    if (!m_event)
        return;
    const Detection &d = m_event->what;
    Camera cam;
    for (const Camera &c : std::as_const(m_cams))
        if (c.channel == m_event->channel)
            cam = c;
    const QDateTime end = d.end.addSecs(kAfter);
    // The recorder counts in whole seconds and starts at the key frame before.
    const QDateTime from = qBound(d.start.addSecs(-kBefore), d.start.addMSecs(offset * 100), end.addSecs(-2));
    m_now = from;
    m_wentTo = QDateTime::currentDateTime();
    m_paused = m_over = false;
    m_video->setTitle(cam.name, cam.channel);
    m_video->setBoxes({});
    m_video->resetZoom();
    m_video->setMessage(m_video->hasPicture() ? QString() : tr("Loading…"));
    m_video->playQueue(m_feed->start(devices::of(cam.channel).ep, cam, from, end, true));
    m_video->setPaused(false);
    m_video->setMuted(m_muted);
    shape();
    showPlayer();
}

void EventsPage::setPaused(bool on)
{
    if (!m_event) {
        m_list->select(qMax(0, m_list->selected()), true);
        return;
    }
    if (m_over && !on) {
        play(-1, 0);
        return;
    }
    m_paused = on;
    m_video->setPaused(on);
    showPlayer();
}

void EventsPage::stopPlayer()
{
    m_feed->stop();
    m_video->stop();
    m_video->setMessage({});
    m_event.reset();
    m_now = {};
    m_paused = m_over = false;
    showPlayer();
}

void EventsPage::showPlayer()
{
    const bool on = m_event.has_value();
    m_play->setIcon(theme::icon(!on || m_paused ? QStringLiteral("play") : QStringLiteral("pause"), QColor(0x231500)));
    m_sound->setIcon(theme::icon(m_muted ? QStringLiteral("muted") : QStringLiteral("sound")));
    for (QWidget *w : {static_cast<QWidget *>(m_open), static_cast<QWidget *>(m_save), static_cast<QWidget *>(m_bar), static_cast<QWidget *>(m_clock)})
        w->setVisible(on);
    m_about->setVisible(on);
    if (!on) {
        m_title->setText(tr("Click a picture to play from there"));
        m_list->setPlaying({});
        return;
    }
    const Detection &d = m_event->what;
    m_title->setText(QStringLiteral("%1  ·  %2").arg(m_event->camera, d.kinds & Detection::Visitor ? tr("Doorbell rang") : Timeline::names(d.kinds)));
    m_about->setText(tr("%1 to %2").arg(d.start.toString(QStringLiteral("ddd d MMM, HH:mm:ss")), d.end.toString(QStringLiteral("HH:mm:ss"))));
    m_clock->setText(m_now.toString(QStringLiteral("HH:mm:ss")));
    const double whole = double(d.start.msecsTo(d.end)) + (kBefore + kAfter) * 1000;
    const double at = double(d.start.msecsTo(m_now)) + kBefore * 1000;
    m_bar->set(m_over ? 1 : qBound(0.0, at / whole, 1.0), kBefore * 1000 / whole, 1 - kAfter * 1000 / whole);
    m_list->setPlaying(int(d.start.msecsTo(m_now) / 100));
}

// The video is as wide as there is room, and as high as its shape asks for.
void EventsPage::shape()
{
    const QSize s = m_video->videoSize();
    const double ratio = s.isEmpty() ? 9.0 / 16 : double(s.height()) / s.width();
    const int high = qBound(120, int(m_side->width() * ratio), qMax(120, m_side->height() - 200));
    if (m_video->height() != high)
        m_video->setFixedHeight(high);
}

bool EventsPage::eventFilter(QObject *o, QEvent *e)
{
    if (o == m_side && e->type() == QEvent::Resize)
        shape();
    return QWidget::eventFilter(o, e);
}

void EventsPage::keyPressEvent(QKeyEvent *e)
{
    switch (e->key()) {
    case Qt::Key_Space: setPaused(!m_paused); break;
    case Qt::Key_M: m_sound->click(); break;
    case Qt::Key_R: m_open->click(); break;
    case Qt::Key_S: m_save->click(); break;
    default: QWidget::keyPressEvent(e);
    }
}
