// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "EventPictures.h"
#include "MediaParser.h"

#include <QThread>
#include <cmath>

extern "C" {
#include <libavcodec/avcodec.h>
}

namespace eventpictures {

// Turns single compressed pictures into whole ones.
class Decoder
{
public:
    explicit Decoder(MediaFrame::Codec codec, int threads)
    {
        const AVCodec *c = avcodec_find_decoder(codec == MediaFrame::H265 ? AV_CODEC_ID_HEVC : AV_CODEC_ID_H264);
        m_codec = c ? avcodec_alloc_context3(c) : nullptr;
        m_frame = av_frame_alloc();
        m_packet = av_packet_alloc();
        if (m_codec)
            m_codec->thread_count = threads;
        if (m_codec)
            m_codec->skip_loop_filter = AVDISCARD_NONREF; // unseen at this size
        if (!m_codec || !m_frame || !m_packet || avcodec_open2(m_codec, c, nullptr) < 0) {
            clear();
            throw bc::Error(QStringLiteral("Couldn't read the recording"));
        }
    }
    ~Decoder() { clear(); }
    Decoder(const Decoder &) = delete;
    Decoder &operator=(const Decoder &) = delete;

    // Null data flushes out what is still inside.
    template <typename F>
    void feed(const QByteArray *data, qint64 us, F got)
    {
        if (data) {
            if (av_new_packet(m_packet, int(data->size())) < 0)
                return;
            memcpy(m_packet->data, data->constData(), size_t(data->size()));
            m_packet->pts = m_packet->dts = us;
        }
        avcodec_send_packet(m_codec, data ? m_packet : nullptr); // a damaged picture is skipped
        av_packet_unref(m_packet);
        while (avcodec_receive_frame(m_codec, m_frame) == 0)
            got(m_frame, m_frame->pts);
    }
    void restart() { avcodec_flush_buffers(m_codec); }

private:
    void clear()
    {
        avcodec_free_context(&m_codec);
        av_frame_free(&m_frame);
        av_packet_free(&m_packet);
    }
    AVCodecContext *m_codec = nullptr;
    AVFrame *m_frame = nullptr;
    AVPacket *m_packet = nullptr;
};

const Box *subject(const QList<Box> &all, int kinds)
{
    // Someone walking past a parked car is about the person.
    for (int kind : {Detection::Person, Detection::Animal, Detection::Vehicle}) {
        const bool wanted = (kinds & kind) || (kind == Detection::Person && (kinds & Detection::Visitor));
        if (!wanted)
            continue;
        const Box *best = nullptr;
        double most = 0;
        for (const Box &b : all) {
            const double score = b.confidence * std::sqrt(b.rect.width() * b.rect.height());
            if (b.kind == kind && score > most) {
                best = &b;
                most = score;
            }
        }
        if (best)
            return best;
    }
    return nullptr;
}

// How good a view of it this is: large and certain, and not half outside the picture.
static double merit(const Box *b)
{
    if (!b)
        return 0;
    const QRectF &r = b->rect;
    const bool atEdge = r.left() < 0.01 || r.right() > 0.99 || r.top() < 0.01 || r.bottom() > 0.99;
    return b->confidence * std::sqrt(r.width() * r.height()) * (atEdge ? 0.6 : 1);
}

QRectF around(const QRectF &box, const QSize &size)
{
    const double w = size.width(), h = size.height();
    if (w <= 0 || h <= 0)
        return {0, 0, 1, 1};
    // A third of the picture at least: enough around it to see where it is, and not all blur.
    double high = std::max({box.height() * h * 1.4, box.width() * w * 1.4 * 9 / 16, h * 0.3});
    double wide = high * 16 / 9;
    if (wide > w) {
        wide = w;
        high = w * 9 / 16;
    }
    high = std::min(high, h);
    // What doesn't fit gets cut off at the bottom rather than the top: faces matter more than feet.
    const double x = box.center().x() * w - wide / 2;
    const double y = box.height() * h > high ? box.top() * h - high * 0.04 : box.center().y() * h - high / 2;
    return {std::clamp(x, 0.0, w - wide) / w, std::clamp(y, 0.0, h - high) / h, wide / w, high / h};
}

namespace {

// Follows a recording: which moment each picture is from, and what the camera recognised in it.
struct Reading {
    const QDateTime from, start, end;
    StreamClock clock;
    QDateTime expected = from;
    qint64 firstUs = -1;
    QList<std::pair<qint64, QList<Box>>> boxes;
    MediaFrame::Codec codec = MediaFrame::H264;

    // False until the first key frame.
    bool take(MediaFrame &f)
    {
        if (firstUs < 0) {
            if (!f.key)
                return false;
            firstUs = f.us;
            codec = f.codec;
        }
        f.us -= firstUs;
        if (f.key)
            if (const QDateTime t = readClock(f.wallClock, expected); t.isValid() && t >= from.addSecs(-60) && t <= end.addSecs(60)) {
                expected = t;
                clock.add(f.us, t.toMSecsSinceEpoch());
            }
        if (const FrameBoxes b = boxes::parse(f.extra, f.key); b.known)
            boxes.append({std::max<qint64>(0, f.us - b.lagUs), b.boxes});
        return true;
    }
    int offset(qint64 us) const // tenths of a second
    {
        const qint64 ms = clock.at(us).value_or(from.toMSecsSinceEpoch() + us / 1000);
        return int(std::lround(double(ms - start.toMSecsSinceEpoch()) / 100));
    }
    QList<Box> boxesAt(qint64 us) const
    {
        const QList<Box> *near = nullptr;
        qint64 best = 700'000;
        for (const auto &[at, b] : boxes)
            if (const qint64 d = std::abs(at - us); d < best) {
                best = d;
                near = &b;
            }
        return near ? *near : QList<Box>();
    }
    movie::Picture picture(const AVFrame *as, qint64 us, int kinds, int width) const
    {
        Upright up;
        const AVFrame *f = up.of(as);
        const QList<Box> all = boxesAt(us);
        const Box *b = subject(all, kinds);
        return movie::scaled(f, b ? around(b->rect, {f->width, f->height}) : QRectF(0, 0, 1, 1), width);
    }
};

struct Range {
    QDateTime from, to;
};
Range rangeOf(const Detection &d)
{
    return {d.start, std::min(d.end, d.start.addSecs(kLongest)).addSecs(1)};
}

} // namespace

void summary(bc::Session &s, const Camera &cam, const Detection &d, int width, const Sink &sink)
{
    const Range range = rangeOf(d);
    Reading r{range.from, d.start, d.end, {}, range.from, -1, {}, MediaFrame::H264};
    QList<std::pair<qint64, QByteArray>> keys; // enough for three pictures, and quick to decode
    bool going = true;
    MediaParser parser([&](MediaFrame &&f) {
        if (f.kind == MediaFrame::Video && r.take(f) && f.key)
            keys.append({f.us, std::move(f.data)});
    });
    recordings::fetch(s, cam, range.from, range.to, true, [&](const QByteArray &data) {
        parser.feed(data);
        return going;
    });
    if (keys.isEmpty())
        throw bc::Error(QStringLiteral("No video is available for this moment"));
    qsizetype best = keys.size() / 2;
    double most = 0;
    for (qsizetype i = 0; i < keys.size(); ++i) {
        const QList<Box> all = r.boxesAt(keys[i].first);
        if (const double m = merit(subject(all, d.kinds)); m > most) {
            most = m;
            best = i;
        }
    }
    Decoder decoder(r.codec, 1);
    const std::pair<Shot::Role, qsizetype> wanted[] = {{Shot::Begin, 0}, {Shot::Best, best}, {Shot::End, keys.size() - 1}};
    for (const auto &[role, i] : wanted) {
        const qint64 us = keys[i].first;
        Shot shot{role, r.offset(us), {}};
        const auto got = [&](const AVFrame *f, qint64) { shot.picture = r.picture(f, us, d.kinds, width); };
        decoder.feed(&keys[i].second, us, got);
        decoder.feed(nullptr, 0, got);
        decoder.restart();
        if (!sink(std::move(shot)))
            return;
    }
}

movie::Picture glance(bc::Session &s, const Camera &cam, int width, int kinds)
{
    movie::Picture out;
    MediaFrame first;
    QList<Box> seen;
    bool known = !kinds;
    MediaParser parser([&](MediaFrame &&f) {
        if (f.kind != MediaFrame::Video)
            return;
        if (first.data.isEmpty() && !f.key)
            return;
        if (first.data.isEmpty())
            first = f;
        if (!known) // where to look; not every picture says
            if (const FrameBoxes b = boxes::parse(f.extra, f.key); b.known) {
                seen = b.boxes;
                known = subject(seen, kinds);
            }
        known |= f.us - first.us > 700'000;
    });
    recordings::live(s, cam, [&](const QByteArray &data) {
        parser.feed(data);
        return first.data.isEmpty() || !known;
    });
    if (first.data.isEmpty())
        return out;
    Decoder decoder(first.codec, 1);
    const auto got = [&](const AVFrame *p, qint64) {
        Upright up;
        const AVFrame *f = up.of(p);
        const Box *b = subject(seen, kinds);
        out = movie::scaled(f, b ? around(b->rect, {f->width, f->height}) : QRectF(0, 0, 1, 1), width);
    };
    decoder.feed(&first.data, 0, got);
    decoder.feed(nullptr, 0, got);
    return out;
}

movie::Picture past(bc::Session &s, const Camera &cam, const QDateTime &at, int width)
{
    movie::Picture out;
    MediaFrame first;
    MediaParser parser([&](MediaFrame &&f) {
        if (f.kind == MediaFrame::Video && f.key && first.data.isEmpty())
            first = std::move(f);
    });
    // Whole pictures can be four seconds apart. Asking for more takes a recorder hardly any longer.
    recordings::fetch(s, cam, at, at.addSecs(6), false, [&](const QByteArray &data) {
        if (first.data.isEmpty())
            parser.feed(data);
        return true;
    });
    if (first.data.isEmpty())
        return out;
    Decoder decoder(first.codec, 1);
    const auto got = [&](const AVFrame *p, qint64) {
        Upright up;
        out = movie::scaled(up.of(p), QRectF(0, 0, 1, 1), width);
    };
    decoder.feed(&first.data, 0, got);
    decoder.feed(nullptr, 0, got);
    return out;
}

void seconds(bc::Session &s, const Camera &cam, const Detection &d, int width, const Sink &sink)
{
    const Range range = rangeOf(d);
    Reading r{range.from, d.start, d.end, {}, range.from, -1, {}, MediaFrame::H264};
    std::unique_ptr<Decoder> decoder;
    bool going = true;
    int next = INT_MIN;
    const int last = int(d.start.secsTo(range.to)) * 10;
    const auto got = [&](const AVFrame *f, qint64 us) {
        const int at = r.offset(us);
        if (!going || at < next || at > last)
            return;
        next = (next == INT_MIN ? int(std::floor(at / 10.0)) * 10 : next) + 10;
        while (next <= at) // a gap in the recording
            next += 10;
        going = sink({Shot::Second, at, r.picture(f, us, d.kinds, width)});
    };
    MediaParser parser([&](MediaFrame &&f) {
        if (!going || f.kind != MediaFrame::Video || !r.take(f))
            return;
        if (!decoder)
            decoder = std::make_unique<Decoder>(r.codec, std::clamp(QThread::idealThreadCount() / 2, 2, 8));
        decoder->feed(&f.data, f.us, got);
    });
    recordings::fetch(s, cam, range.from, range.to, true, [&](const QByteArray &data) {
        parser.feed(data);
        return going;
    });
    if (decoder && going)
        decoder->feed(nullptr, 0, got);
    if (!decoder)
        throw bc::Error(QStringLiteral("No video is available for this moment"));
}

} // namespace eventpictures
