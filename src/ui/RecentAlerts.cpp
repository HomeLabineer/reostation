// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "RecentAlerts.h"
#include "Async.h"
#include "CameraPick.h"
#include "Devices.h"
#include "EventWork.h"
#include "Theme.h"
#include "Timeline.h"

#include <QGridLayout>
#include <QLabel>
#include <QTimer>
#include <QToolButton>
#include <atomic>

namespace recent {

static constexpr int kAhead = 300; // seconds that a recorder's clock may be ahead of what is known about it

bool shown(int kinds, int buttons)
{
    int what = kinds & (Detection::Person | Detection::Vehicle | Detection::Animal);
    if (kinds & Detection::Visitor)
        what |= Detection::Person;
    if (!what && (kinds & Detection::Special))
        return buttons != 0;
    return (what ? what : int(Detection::Motion)) & buttons;
}

QString when(const QDateTime &at, const QDateTime &now)
{
    const qint64 s = at.secsTo(now);
    if (s < 60) // also if the recorder's clock is a little ahead
        return RecentAlerts::tr("Just now");
    if (s < 3600)
        return RecentAlerts::tr("%1 min ago").arg(s / 60);
    const QString time = at.toString(QStringLiteral("HH:mm"));
    if (at.date() == now.date())
        return time;
    return at.date() == now.date().addDays(-1) ? RecentAlerts::tr("Yesterday %1").arg(time) : at.toString(QStringLiteral("ddd HH:mm"));
}

QString during(const QDateTime &from, const QDateTime &to, const QDateTime &now)
{
    const QString hm = QStringLiteral("HH:mm"), start = from.date() == now.date() ? from.toString(hm) : when(from, qMax(now, from.addSecs(3600)));
    return from.toString(hm) == to.toString(hm) ? start : start + u'–' + to.toString(hm);
}

// A day of ours may be parts of two on a recorder whose clock is wrong.
static std::pair<QDate, QDate> there(const QDate &day, qint64 ahead)
{
    return {devices::moved(day.startOfDay(), ahead).date(), devices::moved(day.endOfDay(), ahead).date()};
}

QList<EventList::Item> latest(const EventStore &store, const QList<Camera> &cams, int buttons, const QDateTime &now, int most, const alerts::Grouping &how)
{
    QList<EventList::Item> all;
    QList<EventList::Item> out;
    // Day by day, so a busy week needn't be sorted. One that went on past midnight is in both days.
    for (int back = 0; back < Days && out.size() < most; ++back) {
        const QDate day = now.date().addDays(-back);
        QList<EventList::Item> some;
        QHash<int, qint64> off;
        for (const Camera &c : cams) {
            // In the order things happened in, also with recorders whose clocks differ.
            const qint64 ahead = off[c.channel] = devices::ahead(c.channel);
            const QDateTime upTo = devices::moved(now, ahead + kAhead);
            const auto [first, last] = there(day, ahead);
            for (QDate one = first; one <= last; one = one.addDays(1)) {
                const auto *f = store.found(c.channel, one);
                if (!f)
                    continue;
                QHash<qint64, qsizetype> known; // by when it began: where it is
                for (const Detection &d : f->all) {
                    if (d.start.date() != one || devices::moved(d.start, -ahead).date() != day || d.start > upTo || !shown(d.kinds, buttons))
                        continue;
                    const auto same = known.constFind(d.start.toMSecsSinceEpoch());
                    if (same == known.constEnd()) {
                        known.insert(d.start.toMSecsSinceEpoch(), some.size());
                        some << EventList::Item{d, c.channel, c.name};
                    } else if (d.end > some[*same].what.end) {
                        some[*same].what = d;
                    }
                }
            }
        }
        std::stable_sort(some.begin(), some.end(), [&off](const auto &a, const auto &b) { return devices::moved(a.what.start, -off[a.channel]) > devices::moved(b.what.start, -off[b.channel]); });
        all += some;
        out = EventList::visits(all, how); // one may have begun the day before
    }
    return out.mid(0, most);
}

bool stale(const EventStore::Found *known, const QDate &day, const QDateTime &now)
{
    if (!known)
        return true;
    const qint64 age = known->until.secsTo(now);
    if (age < 0) // the clock was set back
        return true;
    return day == now.date() ? age >= 120 : !known->whole(day) && age >= 60;
}

int pause(int failures) { return std::min(600, 15 << std::clamp(failures - 1, 0, 6)); }

} // namespace recent

RecentAlerts::RecentAlerts(EventStore *store, QWidget *parent) : QWidget(parent), m_store(store)
{
    setObjectName(QStringLiteral("recentAlerts"));
    setAccessibleName(tr("Recent alerts"));
    m_time.start();
    m_since.start();
    auto *all = new QVBoxLayout(this);
    all->setContentsMargins(12, 12, 2, 6); // the scroll bar has the room on the right
    all->setSpacing(8);
    m_head = new QHBoxLayout;
    m_head->setContentsMargins(0, 0, 10, 0);
    m_head->setSpacing(4);
    m_pick = new CameraPick(QStringLiteral("recentCameras"));
    m_pick->offerKinds({{Detection::Person, tr("People")}, {Detection::Vehicle, tr("Vehicles")}, {Detection::Animal, tr("Animals")}, {Detection::Motion, tr("Motion")}});
    m_pick->offerOnScreen();
    m_pick->offerGrouping();
    m_pick->setKinds(m_buttons);
    m_pick->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_pick->setFixedHeight(32); // so that the button beside it is as high up as in the other sidebar
    const auto chose = [this](bool onScreen, const QSet<int> &channels) {
        choose(onScreen, channels);
        emit choiceChanged(onScreen, channels);
    };
    connect(m_pick, &CameraPick::chosen, this, [chose](const QSet<int> &some) { chose(false, some); });
    connect(m_pick, &CameraPick::onScreenChosen, this, [chose] { chose(true, {}); });
    connect(m_pick, &CameraPick::kindToggled, this, [this](int kind, bool on) {
        m_buttons = on ? m_buttons | kind : m_buttons & ~kind;
        emit buttonsChanged(m_buttons);
        fill();
        next();
    });
    connect(m_pick, &CameraPick::groupedToggled, this, [this](bool on) {
        m_how.on = on;
        fill();
        next();
    });
    connect(m_pick, &CameraPick::groupWanted, this, &RecentAlerts::groupWanted);
    connect(m_pick, &CameraPick::groupsWanted, this, &RecentAlerts::groupsWanted);
    m_head->addWidget(m_pick, 1);
    all->addLayout(m_head);

    m_state = new QLabel;
    m_state->setObjectName(QStringLiteral("muted"));
    m_state->setTextFormat(Qt::PlainText);
    m_state->setWordWrap(true);
    m_state->setContentsMargins(2, 2, 10, 2);
    all->addWidget(m_state);
    m_list = new AlertList(store);
    connect(m_list, &AlertList::picked, this, [this](int row) {
        if (row < 0 || row >= m_items.size())
            return;
        if (m_items[row].each.isEmpty()) {
            emit picked(EventList::Item{m_items[row].what, m_items[row].channel, m_items[row].camera}); // a copy, since the list may change meanwhile
            return;
        }
        if (const QString id = AlertList::id(m_items[row]); !m_open.remove(id))
            m_open << id;
        fill();
        next(); // pictures
    });
    all->addWidget(m_list, 1);
    all->addStretch(); // while there is no list

    m_soon = new QTimer(this);
    m_soon->setSingleShot(true);
    connect(m_soon, &QTimer::timeout, this, &RecentAlerts::next);
    connect(m_list, &AlertList::viewChanged, this, [this] {
        if (m_active && !m_job)
            m_soon->start(250); // once it rests
    });
    m_tick = new QTimer(this);
    m_tick->setInterval(5000);
    connect(m_tick, &QTimer::timeout, this, [this] {
        if (++m_ticks % 4 == 0) // it is later now, or even another day
            fill();
        next();
    });
    m_list->hide();
    m_pick->fill({}, {}, {}, true); // the kinds can be chosen before any camera is known
    tell();
}

RecentAlerts::~RecentAlerts() { cancel(); }

QString RecentAlerts::stateText() const { return m_state->isHidden() ? QString() : m_state->text(); }

bool RecentAlerts::hasPicture(int row) const { return row >= 0 && row < m_items.size() && m_store->entry(EventStore::key(m_items[row].channel, m_items[row].what)).main.contains(eventpictures::Shot::Best); }

void RecentAlerts::setCameras(const QList<Camera> &cams)
{
    cancel();
    m_cams = cams;
    m_days.clear();
    m_hints.clear();
    m_busy.clear();
    m_seen.clear();
    m_recorders.clear();
    m_cameras.clear();
    m_pictures.clear();
    gather();
}

void RecentAlerts::setOnline(int channel, bool on)
{
    for (QList<Camera> *list : {&m_cams, &m_on})
        for (Camera &c : *list)
            if (c.channel == channel)
                c.online = on;
    if (on) { // no need to wait any longer
        m_cameras.remove(channel);
        m_recorders.remove(devices::numberOf(channel));
    }
    m_pick->fill(m_cams, m_groups, m_chosen, m_onScreen);
    fill();
    next();
}

void RecentAlerts::follow(const QSet<int> &channels)
{
    m_screen = channels;
    m_since.restart();
    gather();
}

void RecentAlerts::setGroups(const QList<CameraGroup> &all)
{
    m_groups = all;
    m_pick->fill(m_cams, m_groups, m_chosen, m_onScreen);
}

void RecentAlerts::choose(bool onScreen, const QSet<int> &channels)
{
    m_onScreen = onScreen;
    m_chosen = channels;
    gather();
}

void RecentAlerts::gather()
{
    const auto some = m_onScreen ? m_screen : CameraPick::known(m_chosen, m_cams);
    m_on.clear();
    for (const Camera &c : std::as_const(m_cams))
        if (some.contains(c.channel) || (some.isEmpty() && !m_onScreen))
            m_on << c;
    m_pick->fill(m_cams, m_groups, m_chosen, m_onScreen);
    fill();
    next();
}

void RecentAlerts::setActive(bool on)
{
    if (on == m_active)
        return;
    m_active = on;
    if (!on) {
        cancel();
        m_tick->stop();
        m_soon->stop();
        m_hints.clear();
        return;
    }
    m_since.restart();
    m_tick->start();
    for (const Camera &c : std::as_const(m_on)) // it may be a while since
        if (const auto *f = m_store->found(c.channel, now(c.channel).date()); f && f->until.secsTo(now(c.channel)) > 20)
            hint(c.channel, 0, 1);
    fill();
    m_soon->start(300); // live video asks first
}

void RecentAlerts::setButtons(int kinds)
{
    m_buttons = kinds;
    m_pick->setKinds(kinds);
    fill();
    next();
}

void RecentAlerts::setGrouping(const alerts::Grouping &how)
{
    m_how = how;
    m_pick->setGrouped(how.on);
    fill();
    next(); // fewer rows go further back
}

void RecentAlerts::notice(const alerts::Seen &what)
{
    const int ch = devices::firstLens(what.channel);
    if (what.kinds || m_busy.contains(ch))
        m_seen[ch] = m_time.elapsed();
    const bool on = what.kinds && recent::shown(what.kinds, m_buttons), was = m_busy.contains(ch);
    if (on == was) // it goes on saying so
        return;
    on ? void(m_busy.insert(ch)) : void(m_busy.remove(ch));
    if (m_active && std::ranges::any_of(m_on, [ch](const Camera &c) { return c.channel == ch; }))
        hint(ch, 5000, 2);
}

void RecentAlerts::hint(int channel, int ms, int looks)
{
    Hint &h = m_hints[channel];
    h = {h.looks ? qMin(h.due, m_time.elapsed() + ms) : m_time.elapsed() + ms, qMax(h.looks, looks)};
}

// Fetching

void RecentAlerts::cancel()
{
    if (const auto job = std::exchange(m_job, nullptr))
        job->cancel();
}

void RecentAlerts::fail(Rest &r, int factor)
{
    r.until = m_time.elapsed() + 1000ll * factor * recent::pause(++r.failures);
}

bool RecentAlerts::mayAsk(const Camera &c) const
{
    const Device d = devices::of(c.channel);
    if (!c.online || !d.valid() || bc::rejected(d.ep) || rests(m_recorders.value(d.number)) || rests(m_cameras.value(c.channel)))
        return false;
    // Only while it is awake by itself: a question could wake it up.
    return !c.battery || (awake && awake(c.channel)) || (m_seen.contains(c.channel) && m_time.elapsed() - m_seen[c.channel] < 60000);
}

void RecentAlerts::next()
{
    if (!m_active || m_job || m_soon->isActive() || window()->isMinimized() || (talking && talking()))
        return;
    if (loading && loading() && m_since.elapsed() < 10000) {
        m_soon->start(700);
        return;
    }
    if (const auto a = news())
        search(*a);
    else if (const auto i = pictureless())
        getPicture(*i);
    else if (const auto a = older())
        search(*a);
    else if (const auto a = changes())
        search(*a);
}

// All cameras of one question are on one recorder, so it is the same day for them.
void RecentAlerts::add(Ask &a, const Camera &c, const QDate &day, const std::function<bool(const QDate &)> &needed) const
{
    if (a.cams.isEmpty() ? !needed(day) || !mayAsk(c) : devices::numberOf(c.channel) != devices::numberOf(a.cams.first().channel) || !needed(a.day) || !mayAsk(c))
        return;
    if (a.cams.isEmpty())
        a.day = day;
    a.cams << c;
}

// Cameras nobody asked about today, and those that have just seen something.
std::optional<RecentAlerts::Ask> RecentAlerts::news() const
{
    Ask a;
    for (const Camera &c : m_on) {
        const auto h = m_hints.constFind(c.channel);
        const bool due = h != m_hints.constEnd() && h->due <= m_time.elapsed();
        add(a, c, now(c.channel).date(), [&](const QDate &day) { return due || !m_store->found(c.channel, day); });
    }
    return a.cams.isEmpty() ? std::nullopt : std::optional(a);
}

// The days before, until there is enough to fill the list as far as it is in view.
std::optional<RecentAlerts::Ask> RecentAlerts::older() const
{
    const QDateTime t = now();
    const int enough = qMin(m_list->rowsInView().second + 4, recent::Most);
    for (int back = 0; back < recent::Days; ++back) { // also today: where the clock is ahead, part of it may have been yesterday
        const QDate day = t.date().addDays(-back);
        if (back && std::count_if(m_items.begin(), m_items.end(), [&](const auto &i) { return devices::moved(i.what.start, -devices::ahead(i.channel)).date() > day; }) >= enough)
            break;
        for (const bool late : {true, false}) {
            Ask a;
            for (const Camera &c : m_on) {
                const qint64 ahead = clock ? 0 : devices::ahead(c.channel);
                if (!back && qAbs(ahead) < recent::kAhead) // a few seconds or minutes are no reason
                    continue;
                const auto [first, last] = recent::there(day, ahead);
                if (const QDate one = late ? last : first; !c.battery && (late || first != last) && one < now(c.channel).date())
                    add(a, c, one, [&](const QDate &d) { return recent::stale(m_store->found(c.channel, d), d, now(c.channel)); });
            }
            if (!a.cams.isEmpty())
                return a;
        }
    }
    return {};
}

// Today keeps growing, and the recorder doesn't tell about everything.
std::optional<RecentAlerts::Ask> RecentAlerts::changes() const
{
    Ask a;
    for (const Camera &c : m_on)
        add(a, c, now(c.channel).date(), [&](const QDate &day) { return recent::stale(m_store->found(c.channel, day), day, now(c.channel)); });
    return a.cams.isEmpty() ? std::nullopt : std::optional(a);
}

std::optional<EventList::Item> RecentAlerts::pictureless() const
{
    const auto [first, last] = m_list->rowsInView();
    for (int i = qMax(0, first); i <= qMin(last + 1, int(m_items.size()) - 1); ++i) { // and the one below, for scrolling
        const EventList::Item &x = m_items[i];
        const Rest r = m_pictures.value(EventStore::key(x.channel, x.what));
        if (hasPicture(i) || r.failures >= 4 || rests(r) || x.what.end.secsTo(now(x.channel)) < 10) // it may still go on
            continue;
        const auto c = std::find_if(m_on.begin(), m_on.end(), [&](const Camera &c) { return c.channel == x.channel; });
        if (c != m_on.end() && mayAsk(*c))
            return x;
    }
    return {};
}

void RecentAlerts::search(const Ask &a)
{
    const auto job = m_job = std::make_shared<EventJob>();
    ++m_asked;
    struct Part {
        Camera cam;
        QDateTime from;
    };
    const QDateTime t = now(a.cams.first().channel), dawn = a.day.startOfDay(), night(a.day, QTime(23, 59, 59));
    const QDateTime to = a.day == t.date() ? qMin(night, t.addSecs(recent::kAhead)) : night;
    QList<Part> parts;
    for (const Camera &c : a.cams) {
        const auto *f = m_store->found(c.channel, a.day);
        parts << Part{c, f && f->until <= t ? qMax(dawn, f->until.addSecs(-600)) : dawn}; // what was going on then may be over now
    }
    const int number = devices::numberOf(a.cams.first().channel);
    const auto at = std::make_shared<std::atomic<int>>(-1); // the camera asked about
    const auto found = [=, this, day = a.day](int channel, const QDateTime &from, const QList<Detection> &all) { // on the main thread, and only while this is there
        const auto *f = m_store->found(channel, day);
        const auto end = [](const EventStore::Found *f) { QDateTime last; if (f) for (const Detection &d : f->all) last = last.isValid() ? qMax(last, d.end) : d.end; return last; };
        const QDateTime before = end(f);
        m_store->learn(channel, day, from, t, all);
        m_cameras.remove(channel);
        if (day == t.date() && m_hints.contains(channel)) {
            const Hint h = m_hints.take(channel);
            if (h.looks > 1 && end(m_store->found(channel, day)) == before) // not there yet
                hint(channel, 20000, h.looks - 1);
        }
        fill();
    };
    runAsync(this, [=, ep = devices::get(number).ep] {
        job->run(ep, [&](bc::Session &s) {
            for (const Part &p : parts) {
                *at = p.cam.channel;
                const auto all = recordings::detections(s, p.cam, p.from, to);
                QMetaObject::invokeMethod(QCoreApplication::instance(), [=, ch = p.cam.channel, from = p.from] {
                    if (!job->cancelled())
                        found(ch, from, all);
                }, Qt::QueuedConnection);
                if (job->cancelled())
                    throw bc::Cancelled();
            }
        }, 1);
        return true;
    }, [=, this](bool) {
        if (job != m_job)
            return;
        m_job.reset();
        m_recorders.remove(number);
        fill();
        m_soon->start(300);
    }, [=, this](const QString &) {
        if (job != m_job)
            return;
        m_job.reset();
        fail(job->signedIn() && *at >= 0 ? m_cameras[*at] : m_recorders[number]);
        fill();
        m_soon->start(300);
    });
    tell();
}

void RecentAlerts::getPicture(const EventList::Item &i)
{
    const auto job = m_job = std::make_shared<EventJob>();
    ++m_asked;
    const auto cam = *std::find_if(m_on.begin(), m_on.end(), [&](const Camera &c) { return c.channel == i.channel; });
    const QString key = EventStore::key(i.channel, i.what);
    const int number = devices::numberOf(i.channel);
    const auto busy = std::make_shared<std::atomic<bool>>(false);
    // All three of a row on the events page: they come out of the same video, so that page needn't load it again.
    const auto got = [=, this](EventStore::Role role, int offset, const QImage &image) {
        m_store->add(key, role, offset, image);
        m_list->refresh();
    };
    runAsync(this, [=, what = i.what, folder = m_store->folder()] {
        try {
            EventJob::pictures(job, cam, what, false, folder, 1, got);
        } catch (const bc::Busy &) {
            *busy = true;
            throw;
        }
        return true;
    }, [=, this](bool) {
        if (job != m_job)
            return;
        m_job.reset();
        m_pictures.remove(key);
        m_recorders.remove(number);
        m_soon->start(800); // live video has the recorder to itself for a while
    }, [=, this](const QString &) {
        if (job != m_job)
            return;
        m_job.reset();
        job->signedIn() && !*busy ? fail(m_pictures[key], 4) : fail(m_recorders[number]);
        tell();
        m_soon->start(800);
    });
}

// Showing

void RecentAlerts::fill()
{
    if (!m_active) // nobody sees it
        return;
    const QDateTime t = now();
    m_items.clear();
    auto all = recent::latest(*m_store, m_on, m_buttons, t, recent::Most, m_how);
    for (EventList::Item &i : all) {
        i.open = !i.each.isEmpty() && m_open.contains(AlertList::id(i));
        m_items << i;
        if (i.open)
            m_items += EventList::inside(i);
    }
    for (const auto &i : std::as_const(m_items))
        if (const QDate day = i.what.start.date(); !m_days.contains(day)) {
            m_days << day;
            m_store->loadDay(day); // made before
        }
    m_list->setItems(m_items, t);
    m_list->setVisible(!m_items.isEmpty());
    tell();
}

void RecentAlerts::tell()
{
    bool failing = false, asking = false, online = false, sleeping = !m_on.isEmpty();
    for (const Camera &c : std::as_const(m_on)) {
        const int failures = qMax(m_recorders.value(devices::numberOf(c.channel)).failures, m_cameras.value(c.channel).failures);
        failing |= c.online && failures > (m_items.isEmpty() ? 0 : 1);
        online |= c.online;
        sleeping &= c.battery;
        asking |= !m_store->found(c.channel, now(c.channel).date()) && c.online && (!c.battery || mayAsk(c));
    }
    asking |= m_active && m_items.isEmpty() && older().has_value();
    QString text;
    if (!m_items.isEmpty())
        text = failing ? tr("Can't check for new alerts right now. Trying again soon.") : QString();
    else if (m_on.isEmpty())
        text = {};
    else if (!m_buttons)
        text = tr("Nothing is turned on. Choose what to show in the menu above.");
    else if (failing)
        text = tr("Can't get alerts from the recorder right now. Trying again soon.");
    else if (!online && !m_on.isEmpty())
        text = tr("No alerts to show while the cameras are offline.");
    else if (asking)
        text = tr("Looking for alerts…");
    else if (sleeping)
        text = tr("Battery cameras sleep to save power. Their alerts appear here once they notice something.");
    else if (!(m_buttons & Detection::Motion) && !recent::latest(*m_store, m_on, Detection::Motion, now(), 1).isEmpty())
        text = tr("The cameras detected motion but couldn't identify what moved. Turn on Motion to see it.");
    else
        text = tr("No alerts in the last %1 days.").arg(recent::Days);
    m_state->setText(text);
    m_state->setVisible(!text.isEmpty());
}
