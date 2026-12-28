// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "LiveLine.h"
#include "Devices.h"
#include "Recordings.h"
#include "Remuxer.h"
#include "Report.h"

#include <QDeadlineTimer>
#include <QElapsedTimer>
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
    int failures = 0;       // to connect, or to show anything, in a row
    qint64 notBefore = 0;
    bool oneOnly = false;   // the newest stream silences the others
    QHash<int, qint64> alone; // cameras to leave alone until then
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
    bc::Session *connecting = nullptr;
    std::atomic<bool> changed{true};

    void run();

private:
    // The rest belongs to the connection's thread.
    struct Place {
        quint64 seat;
        std::shared_ptr<Viewer> viewer;
        qint64 shift = 0;
        bool begun = false;
    };
    struct Stream {
        Camera cam;
        quint32 id = 0;
        bool answered = false, seen = false, sound = false;
        qint64 since = 0, last = 0;
        qint64 quiet = 0; // how long only others had something to show
        std::unique_ptr<MediaParser> parser;
        QList<MediaFrame> group; // since the last full picture, for whoever comes next
        qsizetype bytes = 0;
        std::vector<Place> places;
    };
    using Streams = std::map<int, Stream>;

    void serve(bc::Session &s);
    void take(bc::Session &s);
    void begin(bc::Session &s, const Camera &cam);
    void stop(bc::Session &s, const Stream &x);
    void frame(Stream &x, const MediaFrame &f);
    void sit(Stream &x, quint64 seat, const std::shared_ptr<Viewer> &viewer);
    void dismiss(const std::vector<Place> &places);
    Streams::iterator giveUp(Streams::iterator x, const QString &why);
    void lookForSilence(bc::Session &s, quint32 answer, bool nothingLeft);
    bool leave(); // false if someone came back

    Streams m_streams;
    QSet<quint32> m_goodbyes; // not answered yet
    qint64 m_heard = 0;      // when the last message came
    qint64 m_picture = 0;    // and the last picture of any camera
    qint64 m_askedAt = 0;    // whether it is still there
    quint32 m_question = 0;
    qint64 m_shown = -1; // since when there have been pictures
};

void Line::run()
{
    QString error;
    bool refused = false, worked = false;
    try {
        bc::Session s(ep);
        {
            QMutexLocker lock(&all().mutex);
            connecting = &s;
            if (hurry && asked.empty())
                s.cancel();
        }
        struct Release {
            Line *line;
            ~Release()
            {
                QMutexLocker lock(&all().mutex);
                line->connecting = nullptr;
            }
        };
        {
            Release release{this};
            s.login();
        }
        serve(s);
        return;
    } catch (const bc::Cancelled &) {
    } catch (const bc::Rejected &) { // the other way won't work either, and nobody tries again
        refused = true;
    } catch (const std::exception &e) {
        error = QString::fromUtf8(e.what());
    }
    std::map<quint64, Asked> left;
    {
        QMutexLocker lock(&all().mutex);
        all().lines.removeOne(shared_from_this());
        left.swap(asked);
        // What has worked for a while was only cut off, and may be tried again at once.
        Past &p = all().past[door(ep)];
        worked = m_shown >= 0 && now() - m_shown > 10000;
        if (worked) {
            p.failures = 0;
            p.notBefore = 0;
        } else if (!error.isEmpty()) {
            p.notBefore = now() + qMin(20000, 500 << qMin(2 * ++p.failures, 10)); // always less than a tile waits
        }
    }
    if (refused)
        tell(ep, QStringLiteral("the device rejected the username or password"));
    else if (!error.isEmpty() && !left.empty())
        tell(ep, (worked ? QStringLiteral("lost the connection, trying again: ") : QStringLiteral("RTSP steps in if it can, because Reolink's own protocol failed: ")) + error);
    for (const auto &[seat, one] : left)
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
            if ((soon || now() - idle >= times.linger) && leave())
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
                    if (m_streams.size() > 1)
                        tell(ep, QStringLiteral("RTSP for some cameras, because the device refused them on the same connection (%1)").arg(m.status));
                    giveUp(x, QStringLiteral("the device refused it (%1)").arg(m.status));
                }
                else if (!m.data.isEmpty())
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
        sit(m_streams.at(one.cam.channel), seat, one.viewer);
    }
    dismiss(no);
}

void Line::begin(bc::Session &s, const Camera &cam)
{
    Stream &x = m_streams[cam.channel];
    x.cam = cam;
    x.since = x.last = now();
    x.parser = std::make_unique<MediaParser>([this, &x](MediaFrame &&f) { frame(x, f); });
    x.id = s.open(3, cam.channel, recordings::preview(cam, false));
}

void Line::stop(bc::Session &s, const Stream &x) { m_goodbyes << s.ask(4, x.cam.channel, recordings::preview(x.cam, false)); }

void Line::frame(Stream &x, const MediaFrame &f)
{
    if (f.kind == MediaFrame::Video) {
        x.last = m_picture = now();
        x.quiet = 0;
        x.seen |= f.key;
        if (f.key && m_shown < 0) {
            m_shown = x.last;
            bool whole;
            {
                QMutexLocker lock(&all().mutex);
                Past &p = all().past[door(ep)];
                p.failures = 0;
                p.alone.removeIf([](const auto &i) { return *i <= now(); });
                whole = p.alone.isEmpty() && !p.oneOnly;
            }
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
            p.shift = -f.us;
        }
        MediaFrame mine = f;
        mine.us += p.shift;
        if (p.viewer->frame(mine))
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
void Line::sit(Stream &x, quint64 seat, const std::shared_ptr<Viewer> &viewer)
{
    Place p{seat, viewer};
    qint64 us = 0;
    for (const MediaFrame &f : std::as_const(x.group)) {
        MediaFrame mine = f;
        mine.us = us;
        p.begun = true;
        p.shift = us - f.us;
        us += 1000;
        if (!viewer->frame(mine))
            return dismiss({p});
    }
    if (p.begun && (x.sound || now() - x.since > 1500))
        viewer->caughtUp(x.sound);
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

Line::Streams::iterator Line::giveUp(Streams::iterator x, const QString &why)
{
    {
        QMutexLocker lock(&all().mutex);
        all().past[door(ep)].alone[x->second.cam.channel] = now() + times.alone;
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
    const auto patience = [](const Stream &x) { return x.cam.battery && !x.seen ? times.patience : times.silence; };
    std::vector<int> silent;
    const qint64 t = now();
    if (nothingLeft && t - m_picture > times.silence) { // all of them; or is it the connection?
        if (t - m_picture > times.patience)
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
    const auto newest = std::ranges::max_element(m_streams, {}, [](const auto &i) { return i.second.id >> 8; });
    const bool replaced = m_streams.size() > 1 && plays(newest->second) && std::ranges::none_of(m_streams, [&](const auto &i) { return &i.second != &newest->second && plays(i.second); });
    if (replaced) {
        {
            QMutexLocker lock(&all().mutex);
            all().past[door(ep)].oneOnly = true;
        }
        tell(ep, QStringLiteral("RTSP, because the device shows only one camera at a time over Reolink's own protocol"));
        for (const auto &[channel, x] : m_streams)
            if (&x != &newest->second && std::ranges::find(silent, channel) == silent.end())
                silent.push_back(channel);
    }
    for (const int channel : silent) {
        const auto x = m_streams.find(channel);
        if (!replaced) // or it would stop the one that plays
            stop(s, x->second);
        giveUp(x, QStringLiteral("no picture for %1 seconds").arg(qMax<qint64>(1, (t - x->second.last) / 1000)));
    }
}

bool Line::leave()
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
    void over() override { queue->finish(); }

private:
    Remuxer m_out = Remuxer::toStream([this](const QByteArray &d) { return queue->offer(d); });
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
        if (!line && now() >= all().past.value(door(ep)).notBefore && !all().closing) {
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
    if (!line) { // it has only just failed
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
    out->seat = watch(ep, cam, p);
    return out;
}

bool ready(const bc::Endpoint &ep, const Camera &cam)
{
    QMutexLocker lock(&all().mutex);
    const Past p = all().past.value(door(ep));
    return !p.oneOnly && now() >= p.notBefore && now() >= p.alone.value(cam.channel, -1);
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
