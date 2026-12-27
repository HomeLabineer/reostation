// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Stamp.h"

#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <stdexcept>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/log.h>
#include <libavutil/opt.h>
}

namespace {
struct Free {
    void operator()(AVCodecContext *c) const { avcodec_free_context(&c); }
    void operator()(AVFrame *f) const { av_frame_free(&f); }
    void operator()(AVPacket *p) const { av_packet_free(&p); }
};
using Codec = std::unique_ptr<AVCodecContext, Free>;

Codec encoder(const AVFrame *like, int fps)
{
    for (const char *name : {"libx264", "libopenh264"}) {
        const AVCodec *k = avcodec_find_encoder_by_name(name);
        Codec c(k ? avcodec_alloc_context3(k) : nullptr);
        if (!c)
            continue;
        c->width = like->width;
        c->height = like->height;
        c->pix_fmt = AVPixelFormat(like->format);
        c->color_range = like->color_range;
        c->colorspace = like->colorspace;
        c->color_primaries = like->color_primaries;
        c->color_trc = like->color_trc;
        c->time_base = {1, fps};
        c->framerate = {fps, 1};
        c->gop_size = Footage::kGroup;
        c->max_b_frames = 0;
        c->thread_count = 4;
        c->bit_rate = std::max<qint64>(1'500'000, qint64(like->width) * like->height * fps / 6);
        if (!strcmp(name, "libx264")) {
            c->bit_rate = 0;
            av_opt_set(c->priv_data, "preset", "ultrafast", 0);
            av_opt_set(c->priv_data, "tune", "zerolatency", 0);
            av_opt_set(c->priv_data, "crf", "20", 0);
        }
        if (avcodec_open2(c.get(), k, nullptr) >= 0)
            return c;
    }
    return {};
}

// White letters with a black edge, straight onto the brightness; colour is taken out around them.
void write(AVFrame *f, const QString &text, const QString &where)
{
    const int w = f->width, h = f->height;
    const int size = qRound(qMax(w / 62.0, qMin(h / 34.0, w / 26.0)));
    QFont font(QStringLiteral("Noto Sans Mono"));
    font.setStyleHint(QFont::Monospace);
    font.setBold(true);
    font.setPixelSize(size);
    const QFontMetrics fm(font);
    const int tw = fm.horizontalAdvance(text) + 8, th = fm.height() + 4;
    if (tw >= w || th >= h)
        return;
    const int margin = qRound(size * 0.6);
    const int x = (where.contains(u"Right") ? w - tw - margin : where.contains(u"Center") ? (w - tw) / 2 : margin) & ~1;
    const int y = (where.contains(u"Lower") || where.contains(u"Bottom") ? h - th - margin / 2 : margin / 2) & ~1;
    QImage edge(tw, th, QImage::Format_Grayscale8), body(tw, th, QImage::Format_Grayscale8);
    QPainterPath path;
    path.addText(4, 2 + fm.ascent(), font, text);
    for (QImage *i : {&edge, &body}) {
        i->fill(0);
        QPainter p(i);
        p.setRenderHint(QPainter::Antialiasing);
        if (i == &edge)
            p.strokePath(path, QPen(Qt::white, qMax(2.0, size / 7.0), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.fillPath(path, Qt::white);
    }
    for (int r = 0; r < th; ++r) {
        uint8_t *luma = f->data[0] + (y + r) * f->linesize[0] + x;
        const uchar *e = edge.constScanLine(r), *b = body.constScanLine(r);
        for (int c = 0; c < tw; ++c) {
            const int dark = luma[c] + (16 - luma[c]) * e[c] / 255;
            luma[c] = uint8_t(dark + (235 - dark) * b[c] / 255);
            if (!(r & 1) && !(c & 1) && e[c])
                for (int plane : {1, 2}) {
                    uint8_t &v = f->data[plane][(y + r) / 2 * f->linesize[plane] + (x + c) / 2];
                    v = uint8_t(v + (128 - v) * e[c] / 255);
                }
        }
    }
}

void hide(AVFrame *f, const QRectF &m)
{
    for (int plane = 0; plane < 3; ++plane) {
        const int w = plane ? f->width / 2 : f->width, h = plane ? f->height / 2 : f->height;
        const int x = qBound(0, qRound(m.x() * w), w), y0 = qBound(0, qRound(m.y() * h), h), y1 = qBound(0, qRound(m.bottom() * h), h);
        for (int y = y0; y < y1; ++y)
            memset(f->data[plane] + y * f->linesize[plane] + x, plane ? 128 : 16, size_t(qBound(0, qRound(m.width() * w), w - x)));
    }
}

QList<QByteArray> stamped(const Stamp::Group &g, int fps)
{
    av_log_set_level(AV_LOG_ERROR); // encoders like to talk
    QList<QByteArray> plain, out;
    for (int i = 0; i < Footage::kGroup; ++i) {
        const auto &p = g.track->pictures[g.first + i];
        plain << g.track->data.sliced(p.at, p.size).toByteArray();
    }
    if (!g.labels.time && !g.labels.name && g.labels.masks.isEmpty())
        return plain;
    const AVCodec *k = avcodec_find_decoder(AV_CODEC_ID_H264);
    const Codec in(avcodec_alloc_context3(k));
    Codec to; // made for the first picture
    const std::unique_ptr<AVFrame, Free> frame(av_frame_alloc());
    const std::unique_ptr<AVPacket, Free> packet(av_packet_alloc());
    if (!in || avcodec_open2(in.get(), k, nullptr) < 0)
        return plain;
    int n = 0;
    const auto drain = [&] {
        while (avcodec_receive_packet(to.get(), packet.get()) == 0) {
            out << QByteArray(reinterpret_cast<const char *>(packet->data), packet->size);
            av_packet_unref(packet.get());
        }
    };
    const auto pictures = [&] {
        while (avcodec_receive_frame(in.get(), frame.get()) == 0) {
            if (!to)
                to = encoder(frame.get(), fps);
            if (!to || av_frame_make_writable(frame.get()) < 0)
                return;
            for (const QRectF &m : g.labels.masks)
                hide(frame.get(), m);
            if (g.labels.name)
                write(frame.get(), g.labels.text, g.labels.nameAt);
            if (g.labels.time)
                write(frame.get(), QLocale::c().toString(g.start.addMSecs(qint64(n) * 1000 / fps), QStringLiteral("MM/dd/yyyy hh:mm:ss AP")), g.labels.timeAt);
            frame->pts = n++;
            frame->pict_type = n == 1 ? AV_PICTURE_TYPE_I : AV_PICTURE_TYPE_NONE;
            avcodec_send_frame(to.get(), frame.get());
            drain();
        }
    };
    for (const QByteArray &p : plain) {
        packet->data = reinterpret_cast<uint8_t *>(const_cast<char *>(p.constData()));
        packet->size = int(p.size());
        avcodec_send_packet(in.get(), packet.get());
        packet->data = nullptr;
        packet->size = 0;
        pictures();
    }
    avcodec_send_packet(in.get(), nullptr);
    pictures();
    if (!to)
        return plain;
    avcodec_send_frame(to.get(), nullptr);
    drain();
    return out.size() == plain.size() ? out : plain;
}
} // namespace

std::shared_future<QList<QByteArray>> Stamp::make(const Group &g) const
{
    return std::async(std::launch::async, stamped, g, m_fps).share();
}

QList<QByteArray> Stamp::get(int cam, int stream, qint64 number, const Group &now, const Group &next)
{
    auto &made = m_made[cam * 2 + stream];
    const auto find = [&](qint64 n, const Group &g) {
        for (const Made &m : made)
            if (m.number == n && m.what == g)
                return m.pictures;
        // A scene or a setting that changed meanwhile takes the place of what was prepared.
        made.removeIf([&](const Made &m) { return m.number == n || m.number < number - 2; });
        made.append({n, g, make(g)});
        return made.last().pictures;
    };
    const auto out = find(number, now);
    find(number + 1, next);
    return out.get();
}
