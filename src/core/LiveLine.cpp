// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "LiveLine.h"
#include "Devices.h"
#include "Recordings.h"
#include "Remuxer.h"
#include "Report.h"

#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QNetworkProxy>
#include <QTcpSocket>
#include <QThread>
#include <QMutex>
#include <QSet>
#include <QThreadPool>
#include <map>
#include <ranges>
#include <utility>
#include <vector>

namespace liveline {

Times times;

namespace {

qint64 now()
{
    static const QElapsedTimer clock = [] { QElapsedTimer t; t.start(); return t; }();
    return clock.elapsed();
}

// What is remembered of a device between two connections.
struct Past {
    int strikes = 0;        // connections that broke or didn't come about, until one has held for long
    int retries = 0;        // in a row, while there was no other way either
    qint64 notBefore = 0;   // the next connection
    qint64 returnAt = 0;    // the next try to come back from RTSP
    bool failed = false;    // RTSP has stepped in for all cameras, and nothing has been seen this way since
    bool oneOnly = false;   // the newest stream silences the others
    bool refuses = false;   // a second stream on the same connection
    bool sideBySide = false; // neither of these: two have been seen at the same time
    struct Alone {
        qint64 until = 0;
        int times = 0;
    };
    QHash<int, Alone> alone; // cameras to leave alone until then
    QString told;           // which way Fluent comes, as last written to the log
};

class Line;
struct Everything {
    QMutex mutex;
    QHash<QString, Past> past;
    QList<std::shared_ptr<Line>> lines;
    quint64 seats = 0;
    bool closing = false;
};
Everything &all()
{
    static Everything e;
    return e;
}

template <size_t N>
qint64 longer(const int (&steps)[N], int times) { return steps[qBound(0, times - 1, int(N) - 1)]; }

QString door(const bc::Endpoint &ep) { return QStringLiteral("%1:%2").arg(ep.host.toLower()).arg(ep.port); }

void tell(const bc::Endpoint &ep, const QString &how)
{
    {
        QMutexLocker lock(&all().mutex);
        if (std::exchange(all().past[door(ep)].told, how) == how)
            return;
    }
    logbook::add(QStringLiteral("live"), QStringLiteral("%1, Fluent: %2").arg(ep.host, how));
}

class Line : public std::enable_shared_from_this<Line>
{
public:
    explicit Line(const bc::Endpoint &e) : ep(e) {}
    const bc::Endpoint ep;

    // All of this is guarded by all().mutex.
    struct Asked {
        Camera cam;
        std::shared_ptr<Viewer> viewer;
    };
    std::map<quint64, Asked> asked;
    bool hurry = false;
    bool shown = false; // there are pictures on this connection
    bc::Session *connecting = nullptr;
    std::atomic<bool> changed{true};

    void run();

private:
    // The rest belongs to the connection's thread.
    struct Place {
        quint64 seat;
        std::shared_ptr<Viewer> viewer;
        qint64 shift = 0;
        bool begun = false;   // on this stream; until then it waits for a full picture
        qint64 us = -1, at = 0; // the last it got, and when: another stream goes on from there
        qint64 next() const { return us < 0 ? 0 : us + qMax<qint64>(1, now() - at) * 1000; }
    };
    struct Stream {
        Camera cam;
        quint32 id = 0;
        bool answered = false, seen = false, sound = false;
        qint64 since = 0, last = 0;
        qint64 first = 0; // full picture
        qint64 quiet = 0; // how long only others had something to show
        QList<qint64> asked; // for again, when it had fallen silent
        std::unique_ptr<MediaParser> parser;
        QList<MediaFrame> group; // since the last full picture, for whoever comes next
        qsizetype bytes = 0;
        std::vector<Place> places;
    };
    using Streams = std::map<int, Stream>;

    bool connect(); // true once nobody is left
    bool failed(const QString &why, bool unreachable, bool silent); // false if RTSP is to step in
    bool rest(); // before the next try; false if nobody is left
    void letGo(); // of everyone
    void tellWaiting(bool on);
    bool left(); // so this has ended
    void serve(bc::Session &s);
    void take(bc::Session &s);
    void begin(bc::Session &s, const Camera &cam);
    void again(bc::Session &s, Stream &x, bool stopFirst);
    bool hand(Place &p, const MediaFrame &f, qint64 us);
    void stop(bc::Session &s, const Stream &x);
    void frame(Stream &x, const MediaFrame &f);
    void sit(Stream &x, Place p);
    Stream &newest();
    void dismiss(const std::vector<Place> &places);
    Streams::iterator giveUp(Streams::iterator x, const QString &why);
    void lookForSilence(bc::Session &s, quint32 answer, bool nothingLeft);

    Streams m_streams;
    std::vector<Place> m_places; // of the connection before
    QSet<quint32> m_goodbyes; // not answered yet
    qint64 m_heard = 0;      // when the last message came
    qint64 m_picture = 0;    // and the last picture of any camera
    qint64 m_askedAt = 0;    // whether it is still there
    quint32 m_question = 0;
    qint64 m_began = 0;  // the last try
    qint64 m_shown = -1; // since when there have been pictures
    bool m_sideBySide = false;
    bool m_waiting = false, m_lost = false; // it has been told; the connection before this one had worked
};

// The seats outlive a connection. As long as only this one is broken, or nothing at the device answers, whoever watches
// only sees a pause.
void Line::run()
{
    while (rest() && !connect()) { }
}

bool Line::connect()
{
    QString error;
    bool unreachable = false, silent = false;
    m_began = now();
    m_streams.clear();
    m_goodbyes.clear();
    m_question = 0;
    m_shown = -1;
    changed = true;
    {
        QMutexLocker lock(&all().mutex);
        m_sideBySide = all().past[door(ep)].sideBySide;
    }
    try {
        bc::Session s(ep);
        struct Known {
            Line *line;
            Known(Line *l, bc::Session *s) : line(l)
            {
                QMutexLocker lock(&all().mutex);
                line->connecting = s;
                if (line->hurry && line->asked.empty())
                    s->cancel();
            }
            ~Known()
            {
                QMutexLocker lock(&all().mutex);
                line->connecting = nullptr;
            }
        };
        {
            Known known(this, &s);
            s.login();
        }
        serve(s);
        return true;
    } catch (const bc::Cancelled &) { // by hurry(), with nobody there; perhaps someone has come since
        return false;
    } catch (const bc::Rejected &) { // the other way won't work either, and nobody tries again
        tell(ep, QStringLiteral("the device rejected the username or password"));
        letGo();
        return true;
    } catch (const bc::Unreachable &e) {
        error = QString::fromUtf8(e.what());
        unreachable = true;
    } catch (const bc::Timeout &e) {
        error = QString::fromUtf8(e.what());
        silent = true;
    } catch (const std::exception &e) {
        error = QString::fromUtf8(e.what());
    }
    for (auto &[channel, x] : m_streams)
        for (Place &p : x.places) {
            p.begun = false;
            m_places.push_back(p);
        }
    m_streams.clear();
    if (failed(error, unreachable, silent))
        return false;
    letGo();
    return true;
}

bool Line::failed(const QString &why, bool unreachable, bool silent)
{
    const bool worked = m_shown >= 0, lost = std::exchange(m_lost, worked);
    int strikes;
    {
        QMutexLocker lock(&all().mutex);
        shown = false;
        if (asked.empty())
            return true; // rest() notices
        Past &p = all().past[door(ep)];
        if (worked && now() - m_shown > times.settled)
            p.strikes = 0;
        strikes = p.strikes += worked || (!lost && !unreachable);
        p.notBefore = 0;
        p.retries = worked ? 0 : p.retries + 1;
    }
    if (worked && strikes <= 2) {
        tell(ep, QStringLiteral("lost the connection, trying again: ") + why);
        if (silent) // the pictures have stood still for long enough
            tellWaiting(true);
        return true;
    }
    QTcpSocket other; // one look for all of them, not a try of each
    other.setProxy(QNetworkProxy::NoProxy);
    other.connectToHost(ep.host, ep.rtspPort);
    const bool rtsp = other.waitForConnected(1500);
    other.abort();
    if (rtsp) {
        QMutexLocker lock(&all().mutex);
        Past &p = all().past[door(ep)];
        if (unreachable && !lost)
            ++p.strikes; // it is there, but not for this
        p.strikes = qMax(1, p.strikes);
        static constexpr int steps[] = {1, 3, 6, 18, 60};
        p.returnAt = now() + times.step * longer(steps, p.strikes);
        p.failed = true;
        p.retries = 0;
    } else {
        QMutexLocker lock(&all().mutex);
        // Whoever comes back wants to be seen soon. A device that answers and then doesn't let us in needs more time.
        Past &p = all().past[door(ep)];
        p.notBefore = qMax(now() + times.retry / 8, m_began + times.retry * (unreachable ? p.retries > 200 ? 4 : 1 : qMin(p.retries, 7)));
    }
    tell(ep, (rtsp ? QStringLiteral("RTSP steps in, because Reolink's own protocol failed: ") : QStringLiteral("the device can't be reached, trying until it is back: ")) + why);
    if (!rtsp)
        tellWaiting(true);
    return !rtsp;
}

bool Line::rest()
{
    for (;;) {
        qint64 until;
        {
            QMutexLocker lock(&all().mutex);
            if (asked.empty()) {
                all().lines.removeOne(shared_from_this());
                return false;
            }
            until = all().past[door(ep)].notBefore;
        }
        if (m_waiting && changed.exchange(false)) // for those that have come meanwhile
            tellWaiting(true);
        if (now() >= until)
            return true;
        QThread::msleep(ulong(qBound(qint64(1), until - now(), qint64(50))));
    }
}

void Line::tellWaiting(bool on)
{
    m_waiting = on;
    std::vector<std::shared_ptr<Viewer>> viewers;
    {
        QMutexLocker lock(&all().mutex);
        for (const auto &[seat, one] : asked)
            viewers.push_back(one.viewer);
    }
    for (const auto &v : viewers)
        v->waiting(on);
}

void Line::letGo()
{
    std::map<quint64, Asked> rest;
    {
        QMutexLocker lock(&all().mutex);
        all().lines.removeOne(shared_from_this());
        shown = false;
        rest.swap(asked);
    }
    for (const auto &[seat, one] : rest)
        one.viewer->over();
}

void Line::serve(bc::Session &s)
{
    qint64 idle = -1;
    m_heard = m_picture = now();
    for (;;) {
        if (changed.exchange(false))
            take(s);
        if (!m_streams.empty())
            idle = -1;
        else if (idle < 0)
            idle = now();
        if (idle >= 0) {
            bool soon;
            {
                QMutexLocker lock(&all().mutex);
                soon = hurry;
            }
            if ((soon || now() - idle >= times.linger) && left())
                break;
        }
        bc::Session::Piece m;
        const bool any = s.next(m, 50);
        if (any) {
            // A pause of everything says nothing about a camera: the network or this computer may have been asleep.
            const qint64 t = now(), passed = qMin(t - std::exchange(m_heard, t), qint64(times.silence / 5));
            for (auto &[channel, one] : m_streams)
                one.quiet += passed;
            m_goodbyes.remove(m.id);
            const auto x = std::ranges::find_if(m_streams, [&](const auto &i) { return i.second.id == m.id; });
            if (x != m_streams.end() && m.command == 3) { // some may still come from one that was stopped
                const bool first = !std::exchange(x->second.answered, true);
                if (first && m.status != 200 && m.status != 201) {
                    if (m_streams.size() > 1 && !m_sideBySide) {
                        {
                            QMutexLocker lock(&all().mutex);
                            all().past[door(ep)].refuses = true;
                        }
                        tell(ep, QStringLiteral("RTSP for some cameras, because the device refused them on the same connection (%1)").arg(m.status));
                    }
                    giveUp(x, QStringLiteral("the device refused it (%1)").arg(m.status));
                } else if (!m.data.isEmpty())
                    x->second.parser->feed(m.data);
                else if (!first) { // the device ended it; perhaps the camera is gone
                    const auto places = std::move(x->second.places);
                    m_streams.erase(x);
                    dismiss(places);
                }
            }
        }
        lookForSilence(s, any ? m.id : 0, !any);
    }
    try {
        bc::Session::Piece m;
        for (const QDeadlineTimer deadline(1000); !m_goodbyes.isEmpty() && !deadline.hasExpired();)
            if (s.next(m, 50))
                m_goodbyes.remove(m.id);
        s.hangUp();
    } catch (const std::exception &) { // gone already
    }
}

// Brings the streams in line with who watches now.
void Line::take(bc::Session &s)
{
    std::map<quint64, Asked> want;
    bool oneOnly;
    {
        QMutexLocker lock(&all().mutex);
        want = asked;
        oneOnly = all().past[door(ep)].oneOnly;
    }
    for (auto i = m_streams.begin(); i != m_streams.end();) {
        std::erase_if(i->second.places, [&](const Place &p) { return !want.contains(p.seat); });
        for (const Place &p : i->second.places)
            want.erase(p.seat);
        if (i->second.places.empty()) {
            stop(s, i->second);
            i = m_streams.erase(i);
        } else {
            ++i;
        }
    }
    std::vector<Place> no;
    for (const auto &[seat, one] : want) {
        if (oneOnly && !m_streams.empty() && !m_streams.contains(one.cam.channel)) {
            no.push_back({seat, one.viewer});
            continue;
        }
        if (!m_streams.contains(one.cam.channel))
            begin(s, one.cam);
        const auto old = std::ranges::find_if(m_places, [&](const Place &p) { return p.seat == seat; });
        sit(m_streams.at(one.cam.channel), old == m_places.end() ? Place{seat, one.viewer} : *old);
    }
    m_places.clear();
    dismiss(no);
}

void Line::begin(bc::Session &s, const Camera &cam)
{
    Stream &x = m_streams[cam.channel];
    x.cam = cam;
    x.since = now();
    again(s, x, false);
}

// Asks for the stream, or for another one in its place, and whoever watches sees a pause at most.
void Line::again(bc::Session &s, Stream &x, bool stopFirst)
{
    if (stopFirst)
        stop(s, x);
    x.answered = x.seen = false;
    x.last = now();
    x.quiet = 0;
    x.group.clear();
    x.bytes = 0;
    for (Place &p : x.places)
        p.begun = false;
    x.parser = std::make_unique<MediaParser>([this, &x](MediaFrame &&f) { frame(x, f); });
    x.id = s.open(3, x.cam.channel, recordings::preview(x.cam, false));
}

// The picture at its place in the player's own time.
bool Line::hand(Place &p, const MediaFrame &f, qint64 us)
{
    MediaFrame mine = f;
    mine.us = us;
    p.us = qMax(p.us, us);
    p.at = now();
    return p.viewer->frame(mine);
}

void Line::stop(bc::Session &s, const Stream &x) { m_goodbyes << s.ask(4, x.cam.channel, recordings::preview(x.cam, false)); }

void Line::frame(Stream &x, const MediaFrame &f)
{
    if (f.kind == MediaFrame::Video) {
        x.last = m_picture = now();
        x.quiet = 0;
        if (f.key && !std::exchange(x.seen, true))
            x.first = x.last;
        if (!m_sideBySide && m_streams.size() > 1) {
            const Stream &young = newest();
            if (&young != &x && young.seen && x.last - young.first > 2000) {
                QMutexLocker lock(&all().mutex);
                m_sideBySide = all().past[door(ep)].sideBySide = true;
            }
        }
        if (f.key && m_shown < 0) {
            m_shown = x.last;
            bool whole;
            {
                QMutexLocker lock(&all().mutex);
                Past &p = all().past[door(ep)];
                p.failed = false;
                p.retries = 0;
                shown = true;
                whole = !p.oneOnly && std::ranges::none_of(p.alone, [](const Past::Alone &a) { return a.until > now(); });
            }
            if (m_waiting)
                tellWaiting(false);
            if (whole)
                tell(ep, QStringLiteral("one connection for all cameras, over Reolink's own protocol"));
        }
        if (f.key || x.bytes > times.most) {
            x.group.clear();
            x.bytes = 0;
        }
        if (f.key || !x.group.isEmpty()) {
            x.group << f;
            x.bytes += f.data.size();
        }
    } else {
        x.sound = true;
    }
    std::vector<Place> full;
    std::erase_if(x.places, [&](Place &p) {
        if (!p.begun) {
            if (f.kind != MediaFrame::Video || !f.key)
                return false;
            p.begun = true;
            p.shift = p.next() - f.us;
        }
        if (hand(p, f, f.us + p.shift))
            return false;
        full.push_back(p);
        return true;
    });
    if (!full.empty()) {
        bool still;
        {
            QMutexLocker lock(&all().mutex);
            still = std::ranges::any_of(full, [&](const Place &p) { return asked.contains(p.seat); });
        }
        if (still)
            logbook::add(QStringLiteral("live"), QStringLiteral("channel %1, Fluent: the player fell behind, so it starts again").arg(x.cam.channel + 1));
        dismiss(full);
    }
}

// A newcomer gets what came since the last full picture, all at once and without its sound, so it is up to date right away.
void Line::sit(Stream &x, Place p)
{
    qint64 us = p.next();
    for (const MediaFrame &f : std::as_const(x.group)) {
        p.begun = true;
        p.shift = us - f.us;
        if (!hand(p, f, us))
            return dismiss({p});
        us += 1000;
    }
    if (p.begun && (x.sound || now() - x.since > 1500))
        p.viewer->caughtUp(x.sound);
    x.places.push_back(p);
}

void Line::dismiss(const std::vector<Place> &places)
{
    if (places.empty())
        return;
    {
        QMutexLocker lock(&all().mutex);
        for (const Place &p : places)
            asked.erase(p.seat);
        changed = true; // a stream nobody watches any more has to stop
    }
    for (const Place &p : places)
        p.viewer->over();
}

Line::Stream &Line::newest()
{
    return std::ranges::max_element(m_streams, {}, [](const auto &i) { return i.second.id >> 8; })->second;
}

Line::Streams::iterator Line::giveUp(Streams::iterator x, const QString &why)
{
    {
        QMutexLocker lock(&all().mutex);
        Past::Alone &a = all().past[door(ep)].alone[x->second.cam.channel];
        if (now() - x->second.since > times.settled)
            a.times = 0;
        static constexpr int steps[] = {1, 5, 15, 30};
        a.until = now() + times.alone * longer(steps, ++a.times);
    }
    logbook::add(QStringLiteral("live"), QStringLiteral("channel %1, Fluent: RTSP for now: %2").arg(x->second.cam.channel + 1).arg(why));
    const auto places = std::move(x->second.places);
    const auto after = m_streams.erase(x);
    dismiss(places);
    return after;
}

void Line::lookForSilence(bc::Session &s, quint32 answer, bool nothingLeft)
{
    if (m_streams.empty()) {
        m_picture = now();
        m_question = 0;
        return;
    }
    const auto plays = [](const Stream &x) { return x.seen && x.quiet < times.silence * 3 / 10; };
    const auto patience = [](const Stream &x) { return x.seen ? times.again : x.cam.battery && x.asked.isEmpty() ? times.patience : times.silence; };
    std::vector<int> silent;
    const qint64 t = now();
    if (nothingLeft && t - m_picture > times.again) { // all of them; or is it the connection?
        if (t - m_picture > (m_shown < 0 ? times.patience : times.lost))
            throw bc::Timeout(QStringLiteral("%1 stopped sending").arg(ep.host));
        if (!m_question) {
            m_askedAt = t;
            m_question = s.ask(93, -1, {});
        }
    }
    if (answer && answer == m_question) { // whatever was on its way has come before this
        m_question = 0;
        for (const auto &[channel, x] : m_streams)
            if (x.last < m_askedAt && t - x.last > patience(x))
                silent.push_back(channel);
    }
    for (const auto &[channel, x] : m_streams)
        if (x.quiet > patience(x) && std::ranges::find(silent, channel) == silent.end())
            silent.push_back(channel);
    if (silent.empty())
        return;
    // Told apart by their handles, streams go side by side. A device that doesn't look at those shows the newest only.
    Stream &young = newest();
    bool known;
    {
        QMutexLocker lock(&all().mutex);
        known = all().past[door(ep)].sideBySide;
    }
    const bool replaced = !known && m_streams.size() > 1 && plays(young) && std::ranges::none_of(m_streams, [&](const auto &i) { return &i.second != &young && plays(i.second); });
    if (replaced && m_streams.size() == 2 && young.asked.isEmpty()) {
        // Or is it just that one camera? Asked for again, it shows: whether it has a picture then, and the other none.
        Stream &x = m_streams.at(silent.front());
        if (x.asked.isEmpty()) {
            x.asked << t;
            return again(s, x, false);
        }
    }
    if (replaced) {
        {
            QMutexLocker lock(&all().mutex);
            all().past[door(ep)].oneOnly = true;
        }
        tell(ep, QStringLiteral("RTSP, because the device shows only one camera at a time over Reolink's own protocol"));
        for (const auto &[channel, x] : m_streams)
            if (&x != &young && std::ranges::find(silent, channel) == silent.end())
                silent.push_back(channel);
    }
    for (const int channel : silent) {
        const auto i = m_streams.find(channel);
        Stream &x = i->second;
        const QString why = QStringLiteral("no picture for %1 seconds").arg(qMax<qint64>(1, (t - x.last) / 1000));
        // After a jolt in the network a recorder may forget single streams and go on with the others.
        x.asked.removeIf([&](qint64 at) { return t - at > times.settled / 2; });
        if (!replaced && x.seen && x.asked.size() < 2) {
            logbook::add(QStringLiteral("live"), QStringLiteral("channel %1, Fluent: %2, asked for it again").arg(channel + 1).arg(why));
            x.asked << t;
            again(s, x, true);
            continue;
        }
        if (!replaced) // or it would stop the one that plays
            stop(s, x);
        giveUp(i, why);
    }
}

bool Line::left()
{
    QMutexLocker lock(&all().mutex);
    if (!asked.empty())
        return false;
    all().lines.removeOne(shared_from_this());
    return true;
}

// Repackages for the player. Belongs to the connection's thread, except for the queue.
class Player : public Viewer
{
public:
    std::shared_ptr<ByteQueue> queue = std::make_shared<ByteQueue>(times.most);
    std::atomic<Playing::State> state = Playing::State::Starting;
    bool frame(const MediaFrame &f) override
    {
        try {
            m_out.add(MediaFrame(f));
            return true;
        } catch (const std::exception &) { // full, or the player is gone
            return false;
        }
    }
    void caughtUp(bool sound) override
    {
        try {
            if (!sound)
                m_out.noSound();
        } catch (const std::exception &) { // the next picture tells
        }
    }
    void waiting(bool on) override { state = on ? Playing::State::Waiting : m_begun ? Playing::State::Playing : Playing::State::Starting; }
    void over() override
    {
        state = Playing::State::Over;
        queue->finish();
    }

private:
    bool m_begun = false;
    Remuxer m_out = Remuxer::toStream([this](const QByteArray &d) {
        if (!std::exchange(m_begun, true))
            state = Playing::State::Playing;
        return queue->offer(d);
    });
};

} // namespace

Seat watch(const bc::Endpoint &ep, const Camera &cam, const std::shared_ptr<Viewer> &viewer)
{
    std::shared_ptr<Line> line;
    quint64 seat = 0;
    bool fresh = false;
    {
        QMutexLocker lock(&all().mutex);
        for (const auto &l : std::as_const(all().lines))
            if (door(l->ep) == door(ep) && l->ep.user == ep.user && l->ep.password == ep.password)
                line = l;
        if (!line && !all().closing) {
            line = std::make_shared<Line>(ep);
            all().lines << line;
            fresh = true;
        }
        if (line) {
            seat = ++all().seats;
            line->asked[seat] = {cam, viewer};
            line->hurry = all().closing;
            line->changed = true;
        }
    }
    if (!line) {
        viewer->over();
        return {};
    }
    if (fresh) // in the pool, which the program waits for before it ends
        QThreadPool::globalInstance()->start([line] { line->run(); });
    return Seat(nullptr, [line, seat](void *) {
        decltype(line->asked)::node_type gone; // ends after the lock
        QMutexLocker lock(&all().mutex);
        gone = line->asked.extract(seat);
        line->changed = true;
    });
}

Playing::~Playing()
{
    seat.reset(); // first, so that this isn't taken for a player that fell behind
    queue->abort();
}

std::unique_ptr<Playing> play(const bc::Endpoint &ep, const Camera &cam)
{
    const auto p = std::make_shared<Player>();
    auto out = std::make_unique<Playing>();
    out->queue = p->queue;
    out->state = [p] { return p->state.load(); };
    out->seat = watch(ep, cam, p);
    return out;
}

bool ready(const bc::Endpoint &ep, const Camera &cam, bool anyway)
{
    QMutexLocker lock(&all().mutex);
    const Past p = all().past.value(door(ep));
    return !p.oneOnly && (anyway || !p.failed) && now() >= p.alone.value(cam.channel).until;
}

bool invites(const bc::Endpoint &ep, const Camera &cam)
{
    if (bc::rejected(ep))
        return false;
    QMutexLocker lock(&all().mutex);
    Past &p = all().past[door(ep)];
    if (p.oneOnly || all().closing || now() < p.alone.value(cam.channel).until)
        return false;
    for (const auto &l : std::as_const(all().lines))
        if (door(l->ep) == door(ep)) // beside others only where that may work
            return l->shown && (p.sideBySide || !p.refuses || std::ranges::all_of(l->asked, [&](const auto &i) { return i.second.cam.channel == cam.channel; }));
    if (now() < p.returnAt)
        return false;
    p.returnAt = now() + times.step;
    return true;
}

static void hurryUp(const std::function<bool(const Line &)> &which)
{
    for (const auto &l : std::as_const(all().lines))
        if (which(*l)) {
            l->hurry = true;
            if (l->connecting && l->asked.empty())
                l->connecting->cancel();
        }
}

void hurry(const bc::Endpoint &ep)
{
    QMutexLocker lock(&all().mutex);
    hurryUp([&](const Line &l) { return door(l.ep) == door(ep); });
}

void hurry()
{
    QMutexLocker lock(&all().mutex);
    all().closing = true;
    hurryUp([](const Line &) { return true; });
}

void forget()
{
    QMutexLocker lock(&all().mutex);
    all().past.clear();
    all().closing = false;
}

} // namespace liveline
