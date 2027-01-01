// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "EventsPage.h"
#include "CameraPick.h"
#include "DayCalendar.h"
#include "Async.h"
#include "Devices.h"
#include "EventWork.h"
#include "MpvWidget.h"
#include "RecordingFeed.h"
#include "Theme.h"
#include "Timeline.h"

#include <QActionGroup>
#include <QAccessible>
#include <QComboBox>
#include <QCryptographicHash>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QScrollBar>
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

// To a screen reader, wherever it is.
static void say(QWidget *from, const QString &text)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    QAccessibleAnnouncementEvent e(from, text);
#else
    from->setAccessibleName(text);
    QAccessibleEvent e(from, QAccessible::Alert);
#endif
    QAccessible::updateAccessibility(&e);
}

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
    bar->addWidget(button(QStringLiteral("previous"), tr("Previous day"), [this] { setDay(m_days.last().addDays(-1)); }));
    m_dayButton = new QToolButton;
    m_dayButton->setObjectName(QStringLiteral("eventDays"));
    m_dayButton->setPopupMode(QToolButton::InstantPopup);
    m_dayButton->setFocusPolicy(Qt::TabFocus);
    m_dayButton->setMinimumWidth(110);
    auto *menu = new QMenu(this);
    auto *holder = new QWidgetAction(menu);
    m_calendar = new DayCalendar;
    m_calendar->setMinimumWidth(300);
    m_hint = new QLabel;
    m_hint->setObjectName(QStringLiteral("muted"));
    m_hint->setAlignment(Qt::AlignCenter);
    auto *sheet = new QWidget;
    auto *column = new QVBoxLayout(sheet);
    column->setContentsMargins(0, 0, 0, 6);
    column->addWidget(m_calendar);
    column->addWidget(m_hint);
    sheet->setFocusPolicy(m_calendar->focusPolicy());
    sheet->setFocusProxy(m_calendar);
    holder->setDefaultWidget(sheet);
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
        hint();
        QTimer::singleShot(0, m_calendar, [this] { m_calendar->setFocus(); }); // for the arrow keys
    });
    connect(m_calendar, &DayCalendar::picked, this, [this, menu](const QList<QDate> &days, bool more) {
        if (!more)
            menu->hide();
        setDays(days);
        hint();
        if (more)
            say(m_hint, tr("%1: %2").arg(days.size() == 1 ? tr("1 day") : tr("%1 days").arg(days.size()), m_calendar->chosen().list()));
    });
    connect(m_calendar, &DayCalendar::tooMany, this, [this] {
        m_hint->setText(tr("Up to %1 days at a time").arg(DayChoice::Most));
        say(m_hint, m_hint->text());
    });
    bar->addWidget(m_dayButton);
    m_later = button(QStringLiteral("next"), tr("Next day"), [this] { setDay(m_days.first().addDays(1)); });
    bar->addWidget(m_later);
    m_cameraButton = new CameraPick(QStringLiteral("eventCameras"));
    m_cameraButton->offerGrouping();
    connect(m_cameraButton, &CameraPick::groupedToggled, this, [this](bool on) {
        m_how.on = on;
        fill();
        next();
    });
    connect(m_cameraButton, &CameraPick::chosen, this, [this](const QSet<int> &some) {
        choose(some);
        emit chosenByHand(some);
    });
    connect(m_cameraButton, &CameraPick::groupWanted, this, &EventsPage::groupWanted);
    connect(m_cameraButton, &CameraPick::groupsWanted, this, &EventsPage::groupsWanted);
    bar->addWidget(m_cameraButton);
    const std::pair<int, QString> kinds[] = {{Detection::Person, tr("People")}, {Detection::Vehicle, tr("Vehicles")}, {Detection::Animal, tr("Animals")},
                                             {Detection::Visitor, tr("Doorbell")}, {Detection::Motion, tr("Motion")}, {Detection::Special, tr("Packages, lines and zones")}};
    for (const auto &[kind, name] : kinds) {
        auto *b = new QToolButton;
        b->setIcon(Timeline::toggleDot(Timeline::colour(kind)));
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
    m_byCamera = new QToolButton;
    m_byCamera->setObjectName(QStringLiteral("eventsByCamera"));
    m_byCamera->setText(tr("By camera"));
    m_byCamera->setToolTip(tr("Put the events of each camera together"));
    m_byCamera->setProperty("chip", true);
    m_byCamera->setCheckable(true);
    m_byCamera->setFocusPolicy(Qt::TabFocus);
    m_byCamera->setPopupMode(QToolButton::MenuButtonPopup); // a click turns it on or off, the arrow has the ways to do it
    auto *ways = new QMenu(m_byCamera);
    auto *one = new QActionGroup(ways);
    const std::pair<EventList::Shape, QString> shapes[] = {{EventList::Shape::Rows, tr("Sections")}, {EventList::Shape::Columns, tr("A column for each camera")}, {EventList::Shape::Lines, tr("A row for each camera")}};
    for (const auto &[shape, name] : shapes) {
        QAction *a = ways->addAction(name);
        a->setCheckable(true);
        a->setChecked(shape == m_shape);
        a->setData(int(shape));
        one->addAction(a);
        connect(a, &QAction::triggered, this, [this, shape] {
            m_shape = shape;
            const QSignalBlocker quiet(m_byCamera);
            m_byCamera->setChecked(true);
            arrange();
        });
        m_shapes << a;
    }
    ways->addSeparator();
    m_usual = ways->addAction(tr("Usual camera order"), this, [this] {
        setOrder({});
        emit ordered(m_order);
    });
    m_usual->setEnabled(false);
    m_byCamera->setMenu(ways);
    connect(m_byCamera, &QToolButton::toggled, this, &EventsPage::arrange);
    connect(m_list, &EventList::moved, this, &EventsPage::move);
    auto *above = new QHBoxLayout; // not in the bar, which is as wide as the window may get narrow
    above->addWidget(m_count, 1);
    above->addWidget(m_byCamera, 0, Qt::AlignTop);
    left->addLayout(above);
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
    auto *shut = button(QStringLiteral("close"), tr("Close the player (Esc)"), [this] { escape(); });
    shut->setObjectName(QStringLiteral("closePlayer"));
    controls->addWidget(shut);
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
    m_saveAll = new QPushButton;
    m_saveAll->setObjectName(QStringLiteral("saveVisit"));
    m_saveAll->setIcon(theme::icon(QStringLiteral("save")));
    connect(m_saveAll, &QPushButton::clicked, this, [this] {
        if (m_visit)
            emit saveRequested({m_visit->channel}, m_visit->what.start.addSecs(-kAfter), m_visit->last.addSecs(kAfter));
    });
    auto *right = new QVBoxLayout(m_side);
    right->setContentsMargins(0, 0, 0, 0);
    right->setSpacing(8);
    right->addWidget(m_video);
    right->addWidget(m_bar);
    right->addWidget(m_controls);
    right->addWidget(m_title);
    right->addWidget(m_about);
    right->addLayout(actions);
    right->addWidget(m_saveAll, 0, Qt::AlignRight);
    m_saveAll->hide();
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
    m_months.clear();
    m_monthFailed.clear();
    // Other recorders have other pictures; their addresses aren't for others to read.
    QByteArray where;
    for (const Device &d : devices::all())
        where += (d.number ? '\n' + QByteArray::number(d.number) + ' ' : QByteArray()) + d.ep.host.toUtf8();
    const QString name = QString::fromLatin1(QCryptographicHash::hash(where, QCryptographicHash::Sha256).toHex().left(12));
    const QString base = root.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/events") : root;
    m_store.open(base + u'/' + name);
    QThreadPool::globalInstance()->start([base] { EventStore::prune(base, EventStore::Most); });
    fillCameras();
    m_list->setItems({});
    for (const QDate &d : std::as_const(m_days))
        m_store.loadDay(d);
    setDays(m_days);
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
        m_days == QList{m_today} ? setDay(today) : nameDay();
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
    if (const QDate day = event.what.start.date(); !m_days.contains(day))
        setDay(day);
    nameDay(); // so that a midnight since doesn't turn to another day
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
    m_list->reveal(m_asked->channel, m_asked->what.start);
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

static constexpr int kJitter = 5; // seconds: a recorder tells its time to the second

// By the recorder's clock. There is nothing to find in a day it hasn't reached, and what was found later than now was found before its clock was set back.
static bool outdated(const EventStore::Found &f, const QDate &day, const QDateTime &now)
{
    return day <= now.date() && (f.until > now.addSecs(kJitter) || (!f.whole(day) && f.until.secsTo(now) > 110));
}

void EventsPage::clockSetBack(int number)
{
    const QDateTime now = devices::now(devices::base(number));
    m_store.clockSetBack(number, now);
    m_found.removeIf([&](const auto &i) { return devices::numberOf(i.key().first) == number && i->until > now; });
}

// What the alerts beside live video have found since.
bool EventsPage::takeKnown()
{
    bool any = false;
    const QDate today = QDate::currentDate();
    for (const QDate &day : std::as_const(m_days))
        for (const Camera &c : std::as_const(m_cams)) {
            const auto *known = m_store.found(c.channel, day);
            const auto mine = m_found.constFind({c.channel, day});
            const QDateTime there = devices::now(c.channel).addSecs(kJitter);
            if (!known || (day != today && !known->whole(day)) || known->until > there || (mine != m_found.constEnd() && known->until <= mine->until && mine->until <= there))
                continue;
            m_found[{c.channel, day}] = *known;
            any = true;
        }
    return any;
}

void EventsPage::setDays(const QList<QDate> &some)
{
    QList<QDate> days;
    for (const QDate &d : some)
        days << qMin(d, QDate::currentDate());
    days = DayChoice(days).days;
    if (days.isEmpty())
        return;
    if (days != m_days) {
        // What goes on in a day that stays may go on.
        if (!days.contains(m_jobDay))
            cancel();
        if (m_event && !days.contains(m_event->what.start.date()))
            stopPlayer();
        m_found.removeIf([&](const auto &i) { return !days.contains(i.key().second); });
        m_asked.reset();
        for (const QDate &d : std::as_const(days))
            if (!m_days.contains(d))
                m_store.loadDay(d);
        if (days.size() == 1)
            m_list->setItems({}); // starts at the top
        m_days = days;
    }
    m_store.keep(m_days);
    takeKnown();
    nameDay();
    m_calendar->setChosen(m_days);
    fill();
    next();
}

void EventsPage::nameDay()
{
    m_today = QDate::currentDate();
    m_calendar->untilToday();
    const DayChoice all(m_days);
    m_dayButton->setText(all.name(m_today));
    m_dayButton->setMinimumWidth(qMax(110, m_dayButton->sizeHint().width())); // or else it can stay too narrow for a longer name
    m_dayButton->setToolTip(m_days.size() == 1 ? tr("Pick a day") : all.list().replace(QStringLiteral(", "), QStringLiteral("\n")));
    m_dayButton->setAccessibleDescription(m_days.size() == 1 ? QString() : all.list());
    m_later->setEnabled(m_days.first() < m_today);
}

void EventsPage::hint()
{
    m_hint->setText(m_days.size() == 1 ? tr("Ctrl+click adds a day, Shift+click a range") : tr("%1 days. Click a day to see only that one").arg(m_days.size()));
}

QSet<int> EventsPage::chosen() const { return CameraPick::known(m_chosen, m_cams); }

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
    choose(CameraPick::toggled(m_chosen, m_cams, channel));
    emit chosenByHand(m_chosen);
}

void EventsPage::fillCameras() { m_cameraButton->fill(m_cams, m_groups, m_chosen); }

void EventsPage::setByCamera(bool on, EventList::Shape shape)
{
    m_shape = shape;
    for (QAction *a : std::as_const(m_shapes))
        a->setChecked(a->data().toInt() == int(shape));
    const QSignalBlocker quiet(m_byCamera);
    m_byCamera->setChecked(on);
    fill();
}

void EventsPage::arrange()
{
    // What is playing or picked stays in sight; or else it starts at the top.
    m_list->verticalScrollBar()->setValue(0);
    m_list->horizontalScrollBar()->setValue(0);
    fill();
    m_list->select(m_list->selected(), false);
    next();
    emit arranged(m_byCamera->isChecked(), m_shape);
}

void EventsPage::setOrder(const QList<int> &cameras)
{
    m_order = cameras;
    m_usual->setEnabled(!m_order.isEmpty());
    fill();
    next();
}

QList<Camera> EventsPage::inOrder() const
{
    QList<Camera> out = m_cams;
    const auto place = [this](const Camera &c) { const auto at = m_order.indexOf(c.channel); return at < 0 ? m_order.size() : at; };
    std::ranges::stable_sort(out, {}, place);
    return out;
}

void EventsPage::move(int channel, int beside, bool after)
{
    QList<int> all = m_order; // with those that aren't there right now
    for (const Camera &c : inOrder())
        if (!all.contains(c.channel))
            all << c.channel;
    all.removeAll(channel);
    all.insert(all.indexOf(beside) + after, channel);
    setOrder(all);
    emit ordered(m_order);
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

bool EventsPage::loaded(const QDate &day) const
{
    for (const Camera &c : m_cams)
        if (c.online && shows(c.channel) && !m_found.contains({c.channel, day}))
            return false;
    return true;
}

bool EventsPage::loaded() const
{
    return std::all_of(m_days.begin(), m_days.end(), [this](const QDate &d) { return loaded(d); });
}

void EventsPage::setRecognises(const QHash<int, int> &able)
{
    m_able = able;
    fill();
}

void EventsPage::setGrouping(const alerts::Grouping &how)
{
    m_how = how;
    m_cameraButton->setGrouped(how.on);
    fill();
    next();
}

void EventsPage::fill()
{
    const int mask = kindMask();
    constexpr int known = Detection::Person | Detection::Vehicle | Detection::Animal | Detection::Visitor | Detection::Special;
    QList<EventList::Item> items;
    QList<EventList::Head> heads;
    bool special = false;
    qsizetype found = 0;
    int unrecognised = 0, filtered = 0, filteredKinds = 0; // left out by the buttons: plain motion, and all else
    std::optional<EventList::Item> asked = m_asked; // as it is known by now, since it may have gone on
    if (asked)
        for (const Detection &d : m_found.value({asked->channel, asked->what.start.date()}).all)
            if (d.start == m_asked->what.start) {
                asked->what = d;
                if (d.end == m_asked->what.end)
                    break;
            }
    const auto isAsked = [&](const Detection &d, int channel) { return asked && channel == asked->channel && d.start == asked->what.start && d.end == asked->what.end; };
    const auto left = [&](const Detection &d) { return d.kinds & known ? !(d.kinds & mask & known) : !(mask & Detection::Motion); };
    // One from tomorrow, by a recorder whose clock is ahead, is with the newest.
    const QDate askedDay = asked && m_days.contains(asked->what.start.date()) ? asked->what.start.date() : m_days.first();
    const auto count = [](qsizetype n) { return n == 1 ? tr("1 event") : tr("%1 events").arg(n); };
    for (const QDate &day : std::as_const(m_days)) {
        QList<EventList::Item> some;
        const int before = filtered + unrecognised;
        for (const Camera &c : std::as_const(m_cams)) {
            if (!shows(c.channel))
                continue;
            for (const Detection &d : m_found.value({c.channel, day}).all) {
                if (const QDate start = d.start.date(); start != day && m_days.contains(start))
                    continue; // it went on past midnight, and is in both days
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
                some << EventList::Item{d, c.channel, c.name};
            }
        }
        if (asked && askedDay == day)
            some << *asked;
        std::stable_sort(some.begin(), some.end(), [](const auto &a, const auto &b) { return a.what.start > b.what.start; }); // latest first
        const auto rows = EventList::visits(some, m_how);
        items += rows;
        found += some.size();
        const bool hidden = filtered + unrecognised > before;
        heads << EventList::Head{DayChoice::name(day, m_today),
                                 !loaded(day) ? (some.isEmpty() ? tr("Looking for events…") : tr("%1, still looking…").arg(count(some.size())))
                                 : some.isEmpty() ? (hidden ? tr("None with these filters") : tr("No events")) : count(some.size()),
                                 int(rows.size())};
    }
    const bool together = m_shape != EventList::Shape::Rows; // all days of a camera, whose cards have the date
    m_list->setShape(m_byCamera->isChecked() ? m_shape : EventList::Shape::Rows);
    m_step->setEnabled(m_list->shape() == EventList::Shape::Rows); // cards have one picture
    if (m_byCamera->isChecked()) { // the same rows, and only cameras that have any
        QList<EventList::Item> sorted;
        QList<EventList::Head> named;
        for (const Camera &c : inOrder()) {
            auto from = items.cbegin();
            qsizetype all = 0;
            for (qsizetype i = 0; i < m_days.size(); ++i) {
                const auto to = from + heads[i].rows;
                qsizetype events = 0;
                int rows = 0;
                for (; from != to; ++from)
                    if (from->channel == c.channel) {
                        sorted << *from;
                        events += qMax<qsizetype>(1, from->each.size());
                        ++rows;
                    }
                if (rows && together && !named.isEmpty() && named.last().channel == c.channel) {
                    named.last().rows += rows;
                    all += events;
                    named.last().about = count(all);
                } else if (rows) {
                    all = events;
                    named << EventList::Head{c.name, m_days.size() == 1 || together ? count(events) : QStringLiteral("%1  ·  %2").arg(heads[i].text, count(events)), rows, c.channel};
                }
            }
        }
        items = sorted;
        heads = named;
    }
    m_kinds.last()->setVisible(special); // few cameras know them
    const bool all = loaded(), several = m_days.size() > 1;
    if ((!several && !m_byCamera->isChecked()) || (all && items.isEmpty())) // then one text says it for all
        heads.clear();
    m_list->setItems(items, heads);
    findVisit();
    if (m_asked && m_inView && m_list->selected() == askedAt()) // others may have come in above it
        m_list->select(m_list->selected(), false);
    if (!m_asked || std::all_of(m_days.begin(), m_days.end(), [&](const QDate &d) { return d < m_asked->what.start.date() || loaded(d); }))
        m_inView = false;
    QStringList text{count(found)};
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
    m_list->setEmptyText(!all ? QString() : filtered ? (filtered == 1 ? tr("1 event is hidden by your filters. To see it, turn on: %1") : tr("%n events are hidden by your filters. To see them, turn on: %1", nullptr, filtered)).arg(off.join(QStringLiteral(", "))) : unrecognised && blind ? (chosen().size() == 1 ? tr("This camera detects motion but can't identify people, vehicles or animals. Turn on Motion to see these events.") : tr("These cameras detect motion but can't identify people, vehicles or animals. Turn on Motion to see these events.")) : unrecognised ? tr("The cameras detected motion but couldn't identify what moved. Turn on Motion to see these events.") : several ? tr("No events found for these days.") : tr("No events found for this day."));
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
    const auto find = [this](const QDate &day, bool any) { // any: also for cameras that aren't chosen
        for (const Camera &c : std::as_const(m_cams))
            if (c.online && (any || shows(c.channel)) && !m_found.contains({c.channel, day})) {
                findEvents(c, day);
                return true;
            }
        return false;
    };
    // The newest day comes first, then the pictures in view, since those are looked at, and then the other days.
    if (find(m_days.first(), false) || (m_days.size() == 1 && find(m_days.first(), true)))
        return;
    if (const auto w = m_list->wanted()) {
        getPictures(*w);
        return;
    }
    for (const QDate &d : std::as_const(m_days))
        if (find(d, false))
            return;
    for (const QDate &d : std::as_const(m_days)) // today, or a day that was today when it was looked up
        for (const Camera &c : std::as_const(m_cams))
            if (const auto f = m_found.constFind({c.channel, d}); c.online && f != m_found.constEnd() && outdated(*f, d, devices::now(c.channel))) {
                findEvents(c, d);
                return;
            }
}

void EventsPage::findEvents(const Camera &cam, const QDate &day)
{
    const auto job = m_job = std::make_shared<EventJob>();
    m_jobDay = day;
    const QDateTime asked = devices::now(cam.channel);
    runAsync(this, [job, ep = devices::of(cam.channel).ep, cam, day] {
        QList<Detection> found;
        job->run(ep, [&](bc::Session &s) { found = recordings::detections(s, cam, QDateTime(day, QTime(0, 0)), QDateTime(day, QTime(23, 59, 59))); });
        return found;
    }, [=, this](const QList<Detection> &d) {
        if (job != m_job)
            return;
        m_job.reset();
        m_found[{cam.channel, day}] = {d, asked};
        m_store.learn(cam.channel, day, day.startOfDay(), asked, d);
        fill();
        next();
    }, [=, this](const QString &e) {
        if (job != m_job)
            return;
        m_job.reset();
        if (!m_found.contains({cam.channel, day})) // carry on with the others
            emit message(tr("%1: %2").arg(cam.name, e));
        m_found[{cam.channel, day}].until = asked;
        fill();
        next();
    });
}

void EventsPage::getPictures(const EventList::Wanted &w)
{
    const auto job = m_job = std::make_shared<EventJob>();
    m_jobDay = w.item.what.start.date();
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
    if (index >= 0 && index < m_list->items().size()) {
        const EventList::Item &row = m_list->items()[index];
        m_event = EventList::Item{row.what, row.channel, row.camera};
        const auto into = [&](const Detection &d) { return int(row.what.start.msecsTo(d.start) / 100); };
        for (auto d = row.each.crbegin(); d != row.each.crend(); ++d) // of a visit, the sighting at that time
            if (into(*d) <= offset) {
                m_event->what = *d;
                offset -= into(*d);
                break;
            }
    }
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
    showPlayer(); // it needs a place before it plays
    m_video->setTitle(cam.name, cam.channel);
    m_video->setBoxes({});
    m_video->resetZoom();
    m_video->setMessage(m_video->hasPicture() ? QString() : tr("Loading…"));
    m_video->playQueue(m_feed->start(devices::of(cam.channel).ep, cam, from, end, true));
    m_video->setPaused(false);
    m_video->setMuted(m_muted);
    shape();
    findVisit();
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
    findVisit();
    m_now = {};
    m_paused = m_over = false;
    showPlayer();
}

bool EventsPage::escape()
{
    if (!m_event)
        return false;
    stopPlayer();
    m_list->setFocus();
    next();
    return true;
}

void EventsPage::findVisit()
{
    m_visit.reset();
    if (m_event)
        for (const EventList::Item &i : m_list->items())
            if (i.channel == m_event->channel && std::ranges::any_of(i.each, [this](const Detection &d) { return d.start == m_event->what.start && d.kinds == m_event->what.kinds; }))
                m_visit = i;
    m_saveAll->setVisible(m_visit.has_value());
    if (!m_visit)
        return;
    m_saveAll->setText(tr("Save all %1 sightings").arg(m_visit->each.size()));
    m_saveAll->setToolTip(tr("One clip from the first to the last, %1 to %2 (Shift+S)").arg(m_visit->what.start.toString(QStringLiteral("HH:mm:ss")), m_visit->last.toString(QStringLiteral("HH:mm:ss"))));
}

void EventsPage::showPlayer()
{
    const bool on = m_event.has_value();
    // Without one the events have all of the page.
    if (m_side->isHidden() == on) {
        m_side->setVisible(on);
        layout()->activate(); // so that the list knows its width
        m_list->setTwo(!on);
    }
    m_play->setIcon(theme::icon(!on || m_paused ? QStringLiteral("play") : QStringLiteral("pause"), QColor(0x231500)));
    m_sound->setIcon(theme::icon(m_muted ? QStringLiteral("muted") : QStringLiteral("sound")));
    for (QWidget *w : {static_cast<QWidget *>(m_open), static_cast<QWidget *>(m_save), static_cast<QWidget *>(m_bar), static_cast<QWidget *>(m_clock)})
        w->setVisible(on);
    m_about->setVisible(on);
    if (!on) {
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
    case Qt::Key_S: (e->modifiers() & Qt::ShiftModifier ? m_saveAll : m_save)->click(); break;
    default: QWidget::keyPressEvent(e);
    }
}
