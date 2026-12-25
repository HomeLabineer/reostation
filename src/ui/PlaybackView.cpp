#include "PlaybackView.h"
#include "Async.h"
#include "MpvWidget.h"
#include "RecordingFeed.h"
#include "Settings.h"
#include "Timeline.h"

#include <QCalendarWidget>
#include <QComboBox>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QMutex>
#include <QPainter>
#include <QPushButton>
#include <QStyle>
#include <QTextCharFormat>
#include <QToolButton>
#include <QVBoxLayout>

static QString kindNames(int k)
{
    QStringList out;
    if (k & Detection::Visitor) out << PlaybackView::tr("Doorbell");
    if (k & Detection::Person) out << PlaybackView::tr("Person");
    if (k & Detection::Vehicle) out << PlaybackView::tr("Vehicle");
    if (k & Detection::Animal) out << PlaybackView::tr("Animal");
    if (out.isEmpty()) out << (k & Detection::Motion ? PlaybackView::tr("Motion") : PlaybackView::tr("Other"));
    return out.join(QStringLiteral(", "));
}

static QIcon dot(const QColor &c)
{
    QPixmap p(24, 24);
    p.fill(Qt::transparent);
    QPainter g(&p);
    g.setRenderHint(QPainter::Antialiasing);
    g.setBrush(c);
    g.setPen(Qt::NoPen);
    g.drawEllipse(5, 5, 14, 14);
    return p;
}

PlaybackView::PlaybackView(QWidget *parent) : QWidget(parent)
{
    setFocusPolicy(Qt::StrongFocus);
    m_video = new MpvWidget(MpvWidget::Mode::Recording);
    m_video->setMessage(tr("Pick a time on the timeline, or a detection from the list"));
    m_feed = new RecordingFeed(this);
    m_timeline = new Timeline;

    const auto button = [this](QStyle::StandardPixmap icon, const QString &tip, auto fn) {
        auto *b = new QToolButton;
        b->setIcon(style()->standardIcon(icon));
        b->setToolTip(tip);
        b->setAccessibleName(tip);
        b->setAutoRaise(true);
        b->setIconSize({22, 22});
        b->setFocusPolicy(Qt::TabFocus);
        connect(b, &QToolButton::clicked, this, fn);
        return b;
    };
    auto *controls = new QHBoxLayout;
    controls->addWidget(button(QStyle::SP_MediaSkipBackward, tr("Previous detection (P)"), [this] { jumpEvent(-1); }));
    controls->addWidget(button(QStyle::SP_MediaSeekBackward, tr("Back 10 seconds (Left)"), [this] { step(-10); }));
    m_play = button(QStyle::SP_MediaPlay, tr("Play or pause (Space)"), [this] { togglePause(); });
    controls->addWidget(m_play);
    controls->addWidget(button(QStyle::SP_MediaSeekForward, tr("Forward 10 seconds (Right)"), [this] { step(10); }));
    controls->addWidget(button(QStyle::SP_MediaSkipForward, tr("Next detection (N)"), [this] { jumpEvent(1); }));
    m_mute = button(QStyle::SP_MediaVolume, tr("Sound on or off (M)"), [this] {
        const bool muted = m_mute->property("muted").toBool();
        m_mute->setProperty("muted", !muted);
        m_mute->setIcon(style()->standardIcon(muted ? QStyle::SP_MediaVolume : QStyle::SP_MediaVolumeMuted));
        m_video->setMuted(!muted);
    });
    controls->addWidget(m_mute);
    m_speed = new QComboBox;
    m_speed->setAccessibleName(tr("Speed"));
    for (double s : {0.25, 0.5, 1.0, 2.0, 4.0, 8.0, 16.0})
        m_speed->addItem(QStringLiteral("%1×").arg(s), s);
    m_speed->setCurrentIndex(2);
    connect(m_speed, &QComboBox::currentIndexChanged, this, [this] { m_video->setSpeed(m_speed->currentData().toDouble()); });
    controls->addWidget(m_speed);
    m_quality = new QComboBox;
    m_quality->setAccessibleName(tr("Quality"));
    m_quality->addItem(tr("Fluent"), false);
    m_quality->addItem(tr("Clear"), true);
    m_quality->setToolTip(tr("Clear is full quality, Fluent loads faster. Clips are always saved in full quality."));
    connect(m_quality, &QComboBox::currentIndexChanged, this, [this] { if (m_now.isValid()) goTo(m_now); });
    controls->addWidget(m_quality);
    m_clock = new QLabel;
    QFont clock = m_clock->font();
    clock.setPointSizeF(clock.pointSizeF() * 1.15);
    clock.setFeature("tnum", 1);
    m_clock->setFont(clock);
    controls->addSpacing(8);
    controls->addWidget(m_clock);
    controls->addStretch();
    m_save = new QPushButton(tr("Save clip…"));
    m_save->setToolTip(tr("Shift+drag on the timeline picks the range, or mark it with I and O (S)"));
    connect(m_save, &QPushButton::clicked, this, [this] {
        QDateTime a, b;
        clipRange(a, b);
        if (a.isValid())
            emit saveRequested(m_cam.channel, a, b);
    });
    controls->addWidget(m_save);

    auto *left = new QVBoxLayout;
    left->setSpacing(6);
    left->addWidget(m_video, 1);
    left->addLayout(controls);
    left->addWidget(m_timeline);

    m_calendar = new QCalendarWidget;
    m_calendar->setVerticalHeaderFormat(QCalendarWidget::NoVerticalHeader);
    m_calendar->setMaximumDate(QDate::currentDate());
    m_calendar->setHorizontalHeaderFormat(QCalendarWidget::SingleLetterDayNames);
    // Wide enough for all seven days, whatever the desktop's font and style.
    const int sideWidth = qMax(300, qMax(m_calendar->sizeHint().width(), m_calendar->minimumSizeHint().width()));
    m_calendar->setFixedWidth(sideWidth);
    connect(m_calendar, &QCalendarWidget::clicked, this, &PlaybackView::loadDay);
    connect(m_calendar, &QCalendarWidget::currentPageChanged, this, &PlaybackView::loadMonth);
    auto *filters = new QHBoxLayout;
    filters->setSpacing(2);
    const std::pair<int, QString> kinds[] = {{Detection::Person, tr("People")}, {Detection::Vehicle, tr("Vehicles")},
                                             {Detection::Animal, tr("Animals")}, {Detection::Motion, tr("Motion")}};
    for (const auto &[kind, name] : kinds) {
        auto *b = new QToolButton;
        b->setIcon(dot(Timeline::colour(kind)));
        b->setToolTip(name);
        b->setAccessibleName(name);
        b->setCheckable(true);
        b->setChecked(kind != Detection::Motion);
        b->setProperty("kind", kind);
        connect(b, &QToolButton::toggled, this, [this] { m_timeline->setKinds(kindMask()); fillEvents(); });
        filters->addWidget(b);
        m_filters << b;
    }
    m_eventTitle = new QLabel;
    filters->addStretch();
    filters->addWidget(m_eventTitle);
    m_events = new QListWidget;
    m_events->setFixedWidth(sideWidth);
    m_events->setUniformItemSizes(true);
    connect(m_events, &QListWidget::itemClicked, this, [this](QListWidgetItem *i) {
        const Detection d = m_detections.value(i->data(Qt::UserRole).toInt());
        m_timeline->setSelection(d.start.addSecs(-5), d.end.addSecs(5));
        m_timeline->showAround(d.start, 1200);
        goTo(d.start.addSecs(-3));
        setFocus();
    });
    auto *right = new QVBoxLayout;
    right->addWidget(m_calendar);
    right->addLayout(filters);
    right->addWidget(m_events, 1);

    auto *box = new QHBoxLayout(this);
    box->setContentsMargins(0, 0, 0, 0);
    box->addLayout(left, 1);
    box->addLayout(right);

    m_timeline->setKinds(kindMask());
    connect(m_timeline, &Timeline::timePicked, this, [this](const QDateTime &t) { goTo(t); setFocus(); });
    connect(m_video, &MpvWidget::clicked, this, [this] { togglePause(); setFocus(); });
    connect(m_video, &MpvWidget::positionChanged, this, [this](double s) {
        const QDateTime t = m_feed->timeAt(s);
        if (!t.isValid() || !m_video->hasPicture())
            return;
        m_now = t;
        m_clock->setText(t.toString(QStringLiteral("ddd d MMM  HH:mm:ss")));
        m_timeline->setPlayhead(t);
    });
    const auto resumeSearch = [this] {
        if (m_searchWaiting)
            loadDetections();
    };
    connect(m_video, &MpvWidget::started, this, resumeSearch);
    connect(m_video, &MpvWidget::ended, this, resumeSearch);
    connect(m_feed, &RecordingFeed::failed, this, [=, this](const QString &e) {
        m_video->setMessage(e);
        resumeSearch();
    });
}

bool PlaybackView::audible() const { return m_video->audible(); }
void PlaybackView::toggleMute() { m_mute->click(); }
bool PlaybackView::hasPicture() const { return m_video->hasPicture(); }

int PlaybackView::kindMask() const
{
    int k = Detection::Visitor;
    for (const auto *b : m_filters)
        if (b->isChecked())
            k |= b->property("kind").toInt();
    return k & Detection::Motion ? k | Detection::Other : k;
}

void PlaybackView::setDevice(const bc::Endpoint &ep, const QList<Camera> &cams)
{
    m_ep = ep;
    m_cert = Settings::load().certificate;
    m_cams = cams;
    m_cam = cams.value(0);
    m_day = {};
}

void PlaybackView::showCamera(int channel)
{
    for (const Camera &c : m_cams)
        if (c.channel == channel)
            m_cam = c;
    m_video->resetZoom();
    m_video->setTitle(m_cam.name);
    const QDateTime keep = m_now;
    loadMonth(m_calendar->yearShown(), m_calendar->monthShown());
    loadDay(m_day.isValid() ? m_day : QDate::currentDate());
    if (keep.isValid() && keep.date() == m_day)
        goTo(keep); // the same moment, seen from the other camera
}

void PlaybackView::loadMonth(int year, int month)
{
    const auto ep = m_ep;
    const auto cert = m_cert;
    const int ch = m_cam.channel;
    runAsync(this, [=] { return NvrHttp(ep, cert).daysWithFootage(ch, year, month); },
             [=, this](const QList<int> &days) {
                 if (ch != m_cam.channel)
                     return;
                 QTextCharFormat has, none;
                 has.setFontWeight(QFont::Bold);
                 none.setForeground(palette().color(QPalette::Disabled, QPalette::Text));
                 for (QDate d(year, month, 1); d.month() == month; d = d.addDays(1))
                     m_calendar->setDateTextFormat(d, days.contains(d.day()) ? has : none);
             },
             [this](const QString &e) { emit message(e); });
}

void PlaybackView::loadDay(const QDate &day)
{
    if (m_day != day) {
        m_feed->stop();
        m_video->stop();
        m_video->setMessage(tr("Pick a time on the timeline, or a detection from the list"));
        m_now = {};
        m_clock->clear();
    }
    m_day = day;
    m_markIn = {};
    {
        const QSignalBlocker block(m_calendar);
        m_calendar->setSelectedDate(day);
    }
    m_timeline->setDay(day);
    m_detections.clear();
    m_events->clear();
    m_eventTitle->setText(tr("Loading…"));
    const int request = ++m_request;
    const auto ep = m_ep;
    const auto cert = m_cert;
    const Camera cam = m_cam;
    runAsync(this, [=] { return NvrHttp(ep, cert).footage(cam.channel, day); },
             [=, this](const QList<Span> &s) {
                 if (request == m_request)
                     m_timeline->setFootage(s);
             },
             [this](const QString &e) { emit message(e); });
    loadDetections();
}

struct PlaybackView::Search {
    QMutex mutex;
    bc::Session *session = nullptr;
    bool cancelled = false;
};

PlaybackView::~PlaybackView() { cancelSearch(); }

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

void PlaybackView::loadDetections()
{
    cancelSearch();
    m_searchWaiting = false;
    auto search = std::make_shared<Search>();
    m_search = search;
    const auto ep = m_ep;
    const Camera cam = m_cam;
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
        m_detections = d;
        std::sort(m_detections.begin(), m_detections.end(), [](const auto &a, const auto &b) { return a.start < b.start; });
        m_timeline->setDetections(m_detections);
        fillEvents();
    }, [=, this](const QString &e) {
        if (search != m_search)
            return;
        m_search.reset();
        m_eventTitle->clear();
        emit message(e);
    });
}

void PlaybackView::fillEvents()
{
    m_events->clear();
    const int mask = kindMask();
    for (int i = int(m_detections.size()) - 1; i >= 0; --i) { // latest first
        const Detection &d = m_detections[i];
        if (!(d.kinds & mask))
            continue;
        int main = Detection::Motion;
        for (int k : {Detection::Animal, Detection::Vehicle, Detection::Person, Detection::Visitor})
            if (d.kinds & k)
                main = k;
        auto *item = new QListWidgetItem(dot(Timeline::colour(main)),
                                         QStringLiteral("%1   %2").arg(d.start.toString(QStringLiteral("HH:mm:ss")), kindNames(d.kinds)), m_events);
        item->setData(Qt::UserRole, i);
        item->setToolTip(tr("Lasted %1 s").arg(d.start.secsTo(d.end)));
    }
    m_eventTitle->setText(m_events->count() == 1 ? tr("1 detection") : m_events->count() ? tr("%1 detections").arg(m_events->count()) : tr("No detections"));
}

void PlaybackView::goTo(const QDateTime &t)
{
    if (!t.isValid() || !m_day.isValid())
        return;
    if (t.date() != m_day)
        loadDay(t.date());
    if (m_search) { // the recorder answers one thing at a time, and the picture comes first
        cancelSearch();
        m_searchWaiting = true;
    }
    m_now = t;
    m_timeline->setPlayhead(t);
    m_clock->setText(t.toString(QStringLiteral("ddd d MMM  HH:mm:ss")));
    m_video->setMessage(m_video->hasPicture() ? QString() : tr("Loading…"));
    m_video->playQueue(m_feed->start(m_ep, m_cam, t, QDateTime(m_day, QTime(23, 59, 59)), m_quality->currentData().toBool()));
    m_video->setPaused(false);
    m_play->setIcon(style()->standardIcon(QStyle::SP_MediaPause));
}

void PlaybackView::leave()
{
    m_feed->stop();
    m_video->stop();
    if (m_searchWaiting)
        loadDetections();
}

void PlaybackView::togglePause()
{
    if (!m_video->hasPicture())
        return;
    m_video->setPaused(!m_video->isPaused());
    m_play->setIcon(style()->standardIcon(m_video->isPaused() ? QStyle::SP_MediaPlay : QStyle::SP_MediaPause));
}

void PlaybackView::step(int seconds)
{
    if (m_now.isValid())
        goTo(m_now.addSecs(seconds));
}

void PlaybackView::jumpEvent(int direction)
{
    const QDateTime from = m_now.isValid() ? m_now : QDateTime(m_day, QTime(direction > 0 ? 0 : 23, 0));
    const int mask = kindMask();
    const Detection *found = nullptr;
    for (const Detection &d : m_detections) {
        if (!(d.kinds & mask))
            continue;
        if (direction > 0 && d.start > from.addSecs(4)) {
            found = &d;
            break;
        }
        if (direction < 0 && d.start < from.addSecs(-4))
            found = &d;
    }
    if (found)
        goTo(found->start.addSecs(-3));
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
    case Qt::Key_Space: togglePause(); break;
    case Qt::Key_Left: step(-10); break;
    case Qt::Key_Right: step(10); break;
    case Qt::Key_N: jumpEvent(1); break;
    case Qt::Key_P: jumpEvent(-1); break;
    case Qt::Key_M: m_mute->click(); break;
    case Qt::Key_S: m_save->click(); break;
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
