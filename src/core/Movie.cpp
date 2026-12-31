// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Movie.h"

#include <QFile>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <stdexcept>
#include <thread>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

[[noreturn]] static void fail(const char *what, int e)
{
    char b[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(e, b, sizeof b);
    throw std::runtime_error(std::string(what) + ": " + b);
}
static int need(int e, const char *what)
{
    if (e < 0)
        fail(what, e);
    return e;
}
template <typename T> static T *need(T *p)
{
    if (!p)
        throw std::bad_alloc();
    return p;
}

struct FrameFree { void operator()(AVFrame *f) const { av_frame_free(&f); } };
struct PacketFree { void operator()(AVPacket *p) const { av_packet_free(&p); } };
struct CodecFree { void operator()(AVCodecContext *c) const { avcodec_free_context(&c); } };
struct InputFree { void operator()(AVFormatContext *c) const { avformat_close_input(&c); } };
struct OutputFree {
    void operator()(AVFormatContext *c) const
    {
        if (c->pb)
            avio_closep(&c->pb);
        avformat_free_context(c);
    }
};
struct SwsFree { void operator()(SwsContext *c) const { sws_freeContext(c); } };
struct SwrFree { void operator()(SwrContext *c) const { swr_free(&c); } };
using Frame = std::unique_ptr<AVFrame, FrameFree>;
using Packet = std::unique_ptr<AVPacket, PacketFree>;
using Codec = std::unique_ptr<AVCodecContext, CodecFree>;
using Input = std::unique_ptr<AVFormatContext, InputFree>;
using Output = std::unique_ptr<AVFormatContext, OutputFree>;

static Input openInput(const QString &path)
{
    AVFormatContext *c = nullptr;
    need(avformat_open_input(&c, path.toUtf8().constData(), nullptr, nullptr), "Could not open the footage");
    Input in(c);
    need(avformat_find_stream_info(c, nullptr), "Could not read the footage");
    return in;
}
static qint64 startOf(const AVFormatContext *c) { return c->start_time == AV_NOPTS_VALUE ? 0 : c->start_time; }

// Decodes one stream of a file, from wherever it was last told to go.
struct Reader {
    Input in;
    Codec codec;
    Packet packet{need(av_packet_alloc())};
    int stream = -1;
    qint64 start = 0;
    bool drained = false;

    Reader(const QString &path, AVMediaType type, bool keysOnly = false) : in(openInput(path))
    {
        const AVCodec *c = nullptr;
        stream = av_find_best_stream(in.get(), type, -1, -1, &c, 0);
        if (stream < 0 || !c)
            return;
        codec.reset(need(avcodec_alloc_context3(c)));
        need(avcodec_parameters_to_context(codec.get(), in->streams[stream]->codecpar), "Could not read the footage");
        codec->pkt_timebase = in->streams[stream]->time_base;
        codec->thread_count = keysOnly ? 1 : std::clamp(int(std::thread::hardware_concurrency()), 1, 4); // each one keeps whole pictures, for each camera
        if (keysOnly)
            codec->skip_frame = AVDISCARD_NONKEY;
        need(avcodec_open2(codec.get(), c, nullptr), "Could not decode the footage");
        for (unsigned i = 0; i < in->nb_streams; ++i)
            if (int(i) != stream)
                in->streams[i]->discard = AVDISCARD_ALL;
        start = startOf(in.get());
    }
    void seek(qint64 us)
    {
        const AVRational tb = in->streams[stream]->time_base;
        if (av_seek_frame(in.get(), stream, av_rescale_q(us + start, {1, 1000000}, tb), AVSEEK_FLAG_BACKWARD) < 0)
            av_seek_frame(in.get(), stream, 0, AVSEEK_FLAG_BACKWARD);
        avcodec_flush_buffers(codec.get());
        drained = false;
    }
    // Position of the frame, or nothing at the end.
    std::optional<qint64> next(AVFrame *f)
    {
        for (;;) {
            const int e = avcodec_receive_frame(codec.get(), f);
            if (e == 0)
                return av_rescale_q(f->best_effort_timestamp, in->streams[stream]->time_base, {1, 1000000}) - start;
            if (e != AVERROR(EAGAIN) || drained)
                return {};
            for (;;) {
                av_packet_unref(packet.get());
                if (av_read_frame(in.get(), packet.get()) < 0) {
                    avcodec_send_packet(codec.get(), nullptr);
                    drained = true;
                    break;
                }
                if (packet->stream_index == stream) {
                    avcodec_send_packet(codec.get(), packet.get()); // a damaged packet is skipped
                    break;
                }
            }
        }
    }
};

const AVFrame *Upright::of(const AVFrame *f)
{
    if (!f || !arrivesSideways(f->width, f->height))
        return f;
    Frame plain8;
    if (f->format != AV_PIX_FMT_YUV420P && f->format != AV_PIX_FMT_YUVJ420P) {
        plain8.reset(need(av_frame_alloc()));
        plain8->format = AV_PIX_FMT_YUV420P;
        plain8->width = f->width;
        plain8->height = f->height;
        need(av_frame_get_buffer(plain8.get(), 0), "Out of memory");
        std::unique_ptr<SwsContext, SwsFree> s(need(sws_getContext(f->width, f->height, AVPixelFormat(f->format), f->width, f->height, AV_PIX_FMT_YUV420P, SWS_POINT, nullptr, nullptr, nullptr)));
        sws_scale(s.get(), f->data, f->linesize, 0, f->height, plain8->data, plain8->linesize);
        av_frame_copy_props(plain8.get(), f);
        f = plain8.get();
    }
    Frame out{need(av_frame_alloc())};
    out->format = f->format;
    out->width = f->height;
    out->height = f->width;
    need(av_frame_get_buffer(out.get(), 0), "Out of memory");
    av_frame_copy_props(out.get(), f);
    for (int p = 0; p < 3; ++p) {
        const int w = p ? (f->width + 1) / 2 : f->width, h = p ? (f->height + 1) / 2 : f->height;
        constexpr int Block = 32; // row by row would miss the cache with every pixel
        for (int by = 0; by < h; by += Block)
            for (int bx = 0; bx < w; bx += Block)
                for (int y = by; y < std::min(h, by + Block); ++y) {
                    const uint8_t *from = f->data[p] + ptrdiff_t(y) * f->linesize[p];
                    for (int x = bx; x < std::min(w, bx + Block); ++x)
                        out->data[p][ptrdiff_t(w - 1 - x) * out->linesize[p] + y] = from[x];
                }
    }
    m_turned = std::shared_ptr<AVFrame>(out.release(), FrameFree());
    return m_turned.get();
}

struct VideoSource::D {
    Upright upright;
    const AVFrame *shown = nullptr; // what was turned last, and the result
    qint64 shownPts = AV_NOPTS_VALUE;
    const AVFrame *turned = nullptr;
    const AVFrame *up(const AVFrame *f)
    {
        if (!f || !arrivesSideways(f->width, f->height))
            return f;
        if (f != shown || f->best_effort_timestamp != shownPts) {
            turned = upright.of(f);
            shown = f;
            shownPts = f->best_effort_timestamp;
        }
        return turned;
    }
    Reader r;
    bool keys;
    Frame now{need(av_frame_alloc())}, coming{need(av_frame_alloc())};
    std::optional<qint64> nowUs, comingUs;
    bool begun = false;
    D(const QString &p, bool k) : r(p, AVMEDIA_TYPE_VIDEO, k), keys(k) {}
};

VideoSource::VideoSource(const QString &path, bool keysOnly) : d(new D(path, keysOnly))
{
    if (!d->r.codec)
        throw std::runtime_error("The footage has no video");
}
VideoSource::~VideoSource() = default;
QSize VideoSource::size() const
{
    const QSize s(d->r.codec->width, d->r.codec->height);
    return arrivesSideways(s.width(), s.height()) ? s.transposed() : s;
}
double VideoSource::fps() const { return av_q2d(d->r.in->streams[d->r.stream]->avg_frame_rate); }
bool VideoSource::hasSound() const { return av_find_best_stream(d->r.in.get(), AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0) >= 0; }

const AVFrame *VideoSource::at(qint64 us)
{
    us += 500; // positions are rounded
    const bool before = d->nowUs ? us < *d->nowUs : d->begun && d->comingUs && us < *d->comingUs - 100000;
    const qint64 reached = d->comingUs.value_or(d->nowUs.value_or(0));
    if (!d->begun || before || us > reached + 3'000'000) {
        d->r.seek(us);
        d->nowUs.reset();
        d->comingUs = d->r.next(d->coming.get());
        d->begun = true;
    }
    if (d->keys && d->comingUs) // the key frame just before is near enough
        return d->up(d->coming.get());
    while (d->comingUs && *d->comingUs <= us) {
        std::swap(d->now, d->coming);
        d->nowUs = d->comingUs;
        d->comingUs = d->r.next(d->coming.get());
    }
    if (d->nowUs)
        return d->up(d->now.get());
    return d->comingUs && *d->comingUs - us < 200000 ? d->up(d->coming.get()) : nullptr;
}

struct AudioSource::D {
    Reader r;
    std::unique_ptr<SwrContext, SwrFree> swr;
    Frame frame{need(av_frame_alloc())};
    std::vector<float> buffer; // pairs
    qint64 at = 0;             // position of the buffer, in sample pairs
    bool begun = false, over = false;
    explicit D(const QString &p) : r(p, AVMEDIA_TYPE_AUDIO) {}
    qint64 end() const { return at + qint64(buffer.size() / 2); }
};

AudioSource::AudioSource(const QString &path) : d(new D(path)) {}
AudioSource::~AudioSource() = default;

void AudioSource::mix(qint64 us, float *out, int n, float gain)
{
    if (!d->r.codec)
        return;
    constexpr int rate = MovieWriter::Rate;
    const qint64 from = av_rescale(us, rate, 1000000), to = from + n;
    if (!d->begun || from < d->at || from > d->end() + 2 * rate) {
        d->r.seek(us);
        d->buffer.clear();
        d->swr.reset();
        d->begun = true;
        d->over = false;
        d->at = from;
    }
    bool fresh = d->buffer.empty();
    while (!d->over && d->end() < to) {
        const auto pos = d->r.next(d->frame.get());
        if (!pos) {
            d->over = true;
            break;
        }
        AVFrame *f = d->frame.get();
        if (!d->swr) {
            const AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
            SwrContext *s = nullptr;
            need(swr_alloc_set_opts2(&s, &stereo, AV_SAMPLE_FMT_FLT, rate, &f->ch_layout, AVSampleFormat(f->format), f->sample_rate, 0, nullptr), "Could not read the sound");
            d->swr.reset(s);
            need(swr_init(s), "Could not read the sound");
        }
        const qint64 where = av_rescale(*pos, rate, 1000000);
        if (fresh) {
            d->at = where;
            fresh = false;
        } else if (where > d->end() + rate / 20 && where < d->end() + 60LL * rate) {
            d->buffer.resize(size_t((where - d->at) * 2), 0.f); // a hole in the sound
        }
        const int room = swr_get_out_samples(d->swr.get(), f->nb_samples);
        const size_t had = d->buffer.size();
        d->buffer.resize(had + size_t(room) * 2);
        auto *dst = reinterpret_cast<uint8_t *>(d->buffer.data() + had);
        const int got = need(swr_convert(d->swr.get(), &dst, room, const_cast<const uint8_t **>(f->extended_data), f->nb_samples), "Could not read the sound");
        d->buffer.resize(had + size_t(got) * 2);
    }
    for (qint64 i = std::max(from, d->at); i < std::min(to, d->end()); ++i)
        for (int c = 0; c < 2; ++c)
            out[(i - from) * 2 + c] += gain * d->buffer[size_t((i - d->at) * 2 + c)];
    if (from - d->at > 4 * rate) { // done with that
        const qint64 drop = std::min(from - d->at - rate, qint64(d->buffer.size() / 2));
        d->buffer.erase(d->buffer.begin(), d->buffer.begin() + drop * 2);
        d->at += drop;
    }
}

struct MovieWriter::D {
    Output out;
    Codec video, audio;
    AVStream *vs = nullptr, *as = nullptr;
    Frame canvas{need(av_frame_alloc())}, tone{need(av_frame_alloc())};
    Packet packet{need(av_packet_alloc())};
    std::vector<float> waiting;
    qint64 pictures = 0, samples = 0;

    void send(AVCodecContext *c, AVStream *s, const AVFrame *f)
    {
        need(avcodec_send_frame(c, f), "Could not encode the video");
        for (;;) {
            const int e = avcodec_receive_packet(c, packet.get());
            if (e == AVERROR(EAGAIN) || e == AVERROR_EOF)
                return;
            need(e, "Could not encode the video");
            av_packet_rescale_ts(packet.get(), c->time_base, s->time_base);
            packet->stream_index = s->index;
            need(av_interleaved_write_frame(out.get(), packet.get()), "Could not write the video");
        }
    }
    void tones(bool all)
    {
        const size_t n = size_t(audio->frame_size);
        while (waiting.size() >= n * 2 || (all && !waiting.empty())) {
            waiting.resize(std::max(waiting.size(), n * 2), 0.f);
            need(av_frame_make_writable(tone.get()), "Could not encode the sound");
            for (size_t i = 0; i < n; ++i)
                for (size_t c = 0; c < 2; ++c)
                    reinterpret_cast<float *>(tone->data[c])[i] = std::clamp(waiting[i * 2 + c], -1.f, 1.f);
            waiting.erase(waiting.begin(), waiting.begin() + qsizetype(n * 2));
            tone->pts = samples;
            samples += qint64(n);
            send(audio.get(), as, tone.get());
        }
    }
};

MovieWriter::MovieWriter(const QString &path, QSize size, int fps, bool sound) : d(new D)
{
    av_log_set_level(AV_LOG_ERROR); // encoders like to talk
    AVFormatContext *c = nullptr;
    need(avformat_alloc_output_context2(&c, nullptr, "mp4", nullptr), "Could not start the video");
    d->out.reset(c);
    // Which encoders there are depends on how the system built FFmpeg.
    int e = AVERROR_ENCODER_NOT_FOUND;
    for (const char *name : {"libx264", "libopenh264", "mpeg4"}) {
        const AVCodec *k = avcodec_find_encoder_by_name(name);
        if (!k)
            continue;
        d->video.reset(need(avcodec_alloc_context3(k)));
        AVCodecContext *v = d->video.get();
        v->width = size.width();
        v->height = size.height();
        v->pix_fmt = AV_PIX_FMT_YUV420P;
        v->time_base = {1, fps};
        v->framerate = {fps, 1};
        v->gop_size = fps * 2;
        v->max_b_frames = 0;
        v->color_range = AVCOL_RANGE_MPEG;
        v->colorspace = AVCOL_SPC_BT709;
        v->color_primaries = AVCOL_PRI_BT709;
        v->color_trc = AVCOL_TRC_BT709;
        v->bit_rate = std::max<qint64>(6'000'000, qint64(size.width()) * size.height() * fps / 9);
        if (!strcmp(name, "libx264")) {
            v->bit_rate = 0;
            av_opt_set(v->priv_data, "preset", "veryfast", 0);
            av_opt_set(v->priv_data, "crf", "19", 0);
        }
        if (c->oformat->flags & AVFMT_GLOBALHEADER)
            v->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        e = avcodec_open2(v, k, nullptr);
        if (e >= 0)
            break;
    }
    need(e, "This system's FFmpeg can't encode video");
    d->vs = need(avformat_new_stream(c, nullptr));
    d->vs->time_base = d->video->time_base;
    d->vs->avg_frame_rate = d->video->framerate;
    need(avcodec_parameters_from_context(d->vs->codecpar, d->video.get()), "Could not start the video");
    if (sound) {
        const AVCodec *k = avcodec_find_encoder_by_name("aac");
        if (!k)
            throw std::runtime_error("This system's FFmpeg can't encode sound");
        d->audio.reset(need(avcodec_alloc_context3(k)));
        AVCodecContext *a = d->audio.get();
        a->sample_fmt = AV_SAMPLE_FMT_FLTP;
        a->sample_rate = Rate;
        a->time_base = {1, Rate};
        a->bit_rate = 160000;
        av_channel_layout_default(&a->ch_layout, 2);
        if (c->oformat->flags & AVFMT_GLOBALHEADER)
            a->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        need(avcodec_open2(a, k, nullptr), "Could not encode sound");
        d->as = need(avformat_new_stream(c, nullptr));
        d->as->time_base = a->time_base;
        need(avcodec_parameters_from_context(d->as->codecpar, a), "Could not start the video");
        d->tone->format = a->sample_fmt;
        d->tone->nb_samples = a->frame_size;
        d->tone->sample_rate = Rate;
        av_channel_layout_copy(&d->tone->ch_layout, &a->ch_layout);
        need(av_frame_get_buffer(d->tone.get(), 0), "Out of memory");
    }
    d->canvas->format = AV_PIX_FMT_YUV420P;
    d->canvas->width = size.width();
    d->canvas->height = size.height();
    d->canvas->color_range = AVCOL_RANGE_MPEG;
    d->canvas->colorspace = AVCOL_SPC_BT709;
    need(av_frame_get_buffer(d->canvas.get(), 0), "Out of memory");
    const QByteArray p = path.toUtf8();
    c->url = av_strdup(p.constData()); // faststart reopens the file by name
    need(avio_open(&c->pb, p.constData(), AVIO_FLAG_WRITE), "Could not create the video");
    AVDictionary *o = nullptr;
    av_dict_set(&o, "movflags", "+faststart", 0);
    e = avformat_write_header(c, &o);
    av_dict_free(&o);
    need(e, "Could not start the video");
}
MovieWriter::~MovieWriter() = default;

AVFrame *MovieWriter::canvas()
{
    need(av_frame_make_writable(d->canvas.get()), "Out of memory");
    return d->canvas.get();
}
void MovieWriter::picture()
{
    d->canvas->pts = d->pictures++;
    d->send(d->video.get(), d->vs, d->canvas.get());
}
void MovieWriter::sound(const float *pairs, int n)
{
    if (!d->audio)
        return;
    d->waiting.insert(d->waiting.end(), pairs, pairs + n * 2);
    d->tones(false);
}
void MovieWriter::finish()
{
    d->send(d->video.get(), d->vs, nullptr);
    if (d->audio) {
        d->tones(true);
        d->send(d->audio.get(), d->as, nullptr);
    }
    need(av_write_trailer(d->out.get()), "Could not finish the video");
}

namespace movie {

static void setColours(SwsContext *s, const AVFrame *f, bool rgb)
{
    const int space = f->colorspace == AVCOL_SPC_UNSPECIFIED || f->colorspace == AVCOL_SPC_RGB ? SWS_CS_ITU709 : f->colorspace;
    const bool full = f->color_range == AVCOL_RANGE_JPEG || f->format == AV_PIX_FMT_YUVJ420P;
    sws_setColorspaceDetails(s, sws_getCoefficients(space), full, sws_getCoefficients(SWS_CS_ITU709), rgb, 0, 1 << 16, 1 << 16);
}
static AVPixelFormat plain(int f) { return f == AV_PIX_FMT_YUVJ420P ? AV_PIX_FMT_YUV420P : AVPixelFormat(f); }

static Picture toRgb(const AVFrame *f, int width, int height)
{
    Picture out;
    out.width = width;
    out.height = height;
    const int stride = FFALIGN(out.width * 3, 32) + 32;
    std::unique_ptr<SwsContext, SwsFree> s(need(sws_getContext(f->width, f->height, plain(f->format), out.width, out.height, AV_PIX_FMT_RGB24, SWS_AREA, nullptr, nullptr, nullptr)));
    setColours(s.get(), f, true);
    std::vector<uint8_t> buffer(size_t(stride) * size_t(height) + 64);
    uint8_t *dst[4] = {buffer.data()};
    const int strides[4] = {stride};
    sws_scale(s.get(), f->data, f->linesize, 0, f->height, dst, strides);
    out.rgb.resize(qsizetype(out.width) * 3 * height);
    for (int y = 0; y < height; ++y)
        memcpy(out.rgb.data() + qsizetype(y) * out.width * 3, buffer.data() + size_t(y) * size_t(stride), size_t(out.width) * 3);
    return out;
}

Picture thumbnail(VideoSource &v, qint64 us, int height)
{
    const AVFrame *f = v.at(us);
    if (!f || !f->height)
        return {};
    return toRgb(f, std::max(8, f->width * height / f->height / 8 * 8), height);
}

// The same picture, seen through a smaller window; nothing is copied. Null if too little is left.
static Frame cropped(const AVFrame *f, const QRectF &part)
{
    const QRectF r = part.intersected(QRectF(0, 0, 1, 1));
    Frame cut{need(av_frame_clone(f))};
    cut->crop_left = size_t(r.left() * f->width) / 2 * 2;
    cut->crop_top = size_t(r.top() * f->height) / 2 * 2;
    cut->crop_right = size_t((1 - r.right()) * f->width) / 2 * 2;
    cut->crop_bottom = size_t((1 - r.bottom()) * f->height) / 2 * 2;
    if (int(cut->crop_left + cut->crop_right) > f->width - 16 || int(cut->crop_top + cut->crop_bottom) > f->height - 16)
        return {};
    need(av_frame_apply_cropping(cut.get(), AV_FRAME_CROP_UNALIGNED), "Could not read the picture");
    return cut;
}

Picture scaled(const AVFrame *f, const QRectF &part, int width)
{
    if (!f || f->width < 16 || f->height < 16)
        return {};
    const Frame cut = cropped(f, part);
    if (!cut)
        return {};
    const int w = std::max(16, std::min(width, cut->width) / 8 * 8);
    return toRgb(cut.get(), w, std::max(8, int(std::lround(double(cut->height) * w / cut->width))));
}

double copyPart(const QString &from, const QString &to, qint64 fromUs, qint64 toUs, const Progress &progress)
{
    const Input in = openInput(from);
    const int video = av_find_best_stream(in.get(), AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (video < 0)
        throw std::runtime_error("The footage has no video");
    AVFormatContext *c = nullptr;
    need(avformat_alloc_output_context2(&c, nullptr, "mp4", nullptr), "Could not start the video file");
    const Output out(c);
    std::vector<int> map(in->nb_streams, -1);
    for (unsigned i = 0; i < in->nb_streams; ++i) {
        const AVCodecParameters *p = in->streams[i]->codecpar;
        if (p->codec_type != AVMEDIA_TYPE_VIDEO && p->codec_type != AVMEDIA_TYPE_AUDIO)
            continue;
        AVStream *s = need(avformat_new_stream(c, nullptr));
        need(avcodec_parameters_copy(s->codecpar, p), "Could not start the video file");
        s->time_base = in->streams[i]->time_base;
        map[i] = s->index;
    }
    const QByteArray path = to.toUtf8();
    c->url = av_strdup(path.constData());
    need(avio_open(&c->pb, path.constData(), AVIO_FLAG_WRITE), "Could not create the video file");
    AVDictionary *o = nullptr;
    av_dict_set(&o, "movflags", "+faststart", 0);
    const int e = avformat_write_header(c, &o);
    av_dict_free(&o);
    need(e, "Could not start the video file");

    const qint64 start = startOf(in.get());
    const AVRational us{1, 1000000};
    need(av_seek_frame(in.get(), video, av_rescale_q(fromUs + start + 500, us, in->streams[video]->time_base), AVSEEK_FLAG_BACKWARD), "Could not find the start");
    const Packet p(need(av_packet_alloc()));
    std::optional<qint64> zero;
    qint64 last = 0;
    while (av_read_frame(in.get(), p.get()) >= 0) {
        const int i = p->stream_index;
        const AVRational tb = in->streams[i]->time_base;
        const qint64 at = av_rescale_q(p->pts == AV_NOPTS_VALUE ? p->dts : p->pts, tb, us) - start;
        if (map[size_t(i)] < 0 || (!zero && i != video) || (zero && at < *zero)) {
            av_packet_unref(p.get());
            continue;
        }
        if (at >= toUs) {
            av_packet_unref(p.get());
            if (i == video)
                break;
            continue;
        }
        if (!zero)
            zero = at;
        if (i == video) {
            last = at - *zero + av_rescale_q(p->duration, tb, us);
            if (!progress(std::clamp(double(at - *zero) / double(std::max<qint64>(1, toUs - *zero)), 0.0, 1.0)))
                throw std::runtime_error("Cancelled");
        }
        const qint64 shift = av_rescale_q(*zero + start, us, tb);
        p->pts = p->pts == AV_NOPTS_VALUE ? p->pts : p->pts - shift;
        p->dts = p->dts == AV_NOPTS_VALUE ? p->dts : p->dts - shift;
        p->stream_index = map[size_t(i)];
        p->pos = -1;
        av_packet_rescale_ts(p.get(), tb, c->streams[p->stream_index]->time_base);
        need(av_interleaved_write_frame(c, p.get()), "Could not write the video");
    }
    if (!zero)
        throw std::runtime_error("There is no recording in that part");
    need(av_write_trailer(c), "Could not finish the video");
    return double(last) / 1e6;
}

static bool used(const Edit &e, int channel)
{
    for (const auto &p : e.pieces())
        if (!p.removed && (p.channel == Edit::All || p.channel == channel))
            return true;
    return false;
}

QSize pickSize(const QList<Footage> &cameras, const Edit &edit)
{
    int count = 0;
    QSize one;
    for (const Footage &f : cameras)
        if (used(edit, f.channel)) {
            ++count;
            one = f.size;
        }
    if (count != 1)
        return {2560, 1440};
    if (one.width() > 3840)
        one = one.scaled(3840, 3840, Qt::KeepAspectRatio);
    return {one.width() / 2 * 2, one.height() / 2 * 2};
}

int pickFps(const QList<Footage> &cameras, const Edit &edit)
{
    double most = 0;
    for (const Footage &f : cameras)
        if (used(edit, f.channel))
            most = std::max(most, f.fps);
    return std::clamp(int(std::lround(most)), 10, 60);
}

namespace {
struct Input1 {
    const Footage *footage;
    std::unique_ptr<VideoSource> video;
    std::unique_ptr<AudioSource> audio;
    std::unique_ptr<SwsContext, SwsFree> sws;
    Frame scaled;
    QSize place; // the place it was scaled for
    qint64 pts = -1;
    int format = -1;
    QSize source;
    QRectF view;
};
}

static void paste(const AVFrame *from, AVFrame *to, int x, int y)
{
    for (int p = 0; p < 3; ++p) {
        const int s = p ? 1 : 0;
        for (int row = 0; row < from->height >> s; ++row)
            memcpy(to->data[p] + qsizetype((y >> s) + row) * to->linesize[p] + (x >> s), from->data[p] + qsizetype(row) * from->linesize[p], size_t(from->width >> s));
    }
}

double render(const Plan &plan, const QString &path, const Progress &progress)
{
    std::vector<Input1> inputs;
    bool sound = false;
    for (const Footage &f : plan.cameras) {
        Input1 i;
        i.footage = &f;
        if (f.sound && !plan.edit.isMuted(f.channel)) {
            i.audio = std::make_unique<AudioSource>(f.path);
            sound = true;
        }
        inputs.push_back(std::move(i));
    }
    MovieWriter out(path, plan.size, plan.fps, sound);
    const auto even = [](double v) { return int(v / 2) * 2; };

    const double total = double(std::max<qint64>(1, plan.edit.length()));
    qint64 pictures = 0, samples = 0;
    double before = 0; // ms of movie finished
    for (const auto &piece : plan.edit.pieces()) {
        if (piece.removed)
            continue;
        const double length = double(piece.to - piece.from);
        // Counted over the whole movie, so many short pieces don't add up to a drift.
        const qint64 untilPicture = std::llround((before + length) * plan.fps / 1000);
        const qint64 untilSample = std::llround((before + length) * MovieWriter::Rate / 1000);
        const qint64 firstSample = samples;
        for (; pictures < untilPicture; ++pictures) {
            const double inMovie = double(pictures) * 1000 / plan.fps;
            const qint64 when = piece.from + std::max<qint64>(0, std::llround(inMovie - before));
            AVFrame *canvas = out.canvas();
            for (int p = 0; p < 3; ++p)
                memset(canvas->data[p], p ? 128 : 16, size_t(canvas->linesize[p]) * size_t(p ? (canvas->height + 1) / 2 : canvas->height));
            for (size_t k = 0; k < inputs.size(); ++k) {
                Input1 &i = inputs[k];
                if (piece.channel != Edit::All && piece.channel != i.footage->channel)
                    continue;
                const auto us = i.footage->find(when);
                if (!us)
                    continue;
                if (!i.video)
                    i.video = std::make_unique<VideoSource>(i.footage->path);
                const AVFrame *f = i.video->at(*us);
                if (!f)
                    continue;
                const QRectF part = piece.channel == Edit::All ? plan.places.value(qsizetype(k), QRectF(0, 0, 1, 1)) : QRectF(0, 0, 1, 1);
                const QRectF area(part.x() * plan.size.width(), part.y() * plan.size.height(), part.width() * plan.size.width(), part.height() * plan.size.height());
                const QSizeF fit = QSizeF(f->width, f->height).scaled(area.size(), Qt::KeepAspectRatio);
                const QSize place(std::max(2, even(fit.width() + 0.01)), std::max(2, even(fit.height() + 0.01)));
                // Zoomed in, a part of the picture fills the same place.
                const Frame window = piece.zoom() > 1 ? cropped(f, piece.view) : Frame();
                const AVFrame *from = window ? window.get() : f;
                const QSize source(from->width, from->height);
                if (piece.view != i.view) {
                    i.view = piece.view;
                    i.pts = -1;
                }
                if (place != i.place || source != i.source || f->format != i.format) {
                    i.sws.reset(need(sws_getContext(from->width, from->height, plain(f->format), place.width(), place.height(), AV_PIX_FMT_YUV420P, SWS_BICUBIC, nullptr, nullptr, nullptr)));
                    setColours(i.sws.get(), f, false);
                    i.scaled.reset(need(av_frame_alloc()));
                    i.scaled->format = AV_PIX_FMT_YUV420P;
                    i.scaled->width = place.width();
                    i.scaled->height = place.height();
                    need(av_frame_get_buffer(i.scaled.get(), 0), "Out of memory");
                    i.place = place;
                    i.source = source;
                    i.format = f->format;
                    i.pts = -1;
                }
                if (i.pts != f->best_effort_timestamp) {
                    sws_scale(i.sws.get(), from->data, from->linesize, 0, from->height, i.scaled->data, i.scaled->linesize);
                    i.pts = f->best_effort_timestamp;
                }
                paste(i.scaled.get(), canvas, even(area.x() + (area.width() - place.width()) / 2), even(area.y() + (area.height() - place.height()) / 2));
            }
            out.picture();
            // The sound up to the end of this picture.
            const qint64 heard = pictures + 1 == untilPicture ? untilSample : std::min(untilSample, std::llround(double(pictures + 1) * MovieWriter::Rate / plan.fps));
            if (sound && heard > samples) {
                const int n = int(heard - samples);
                std::vector<float> pairs(size_t(n) * 2, 0.f);
                const qint64 at = piece.from * 1000 + av_rescale(samples, 1000000, MovieWriter::Rate) - std::llround(before * 1000);
                QList<std::pair<Input1 *, qint64>> on;
                for (Input1 &i : inputs)
                    if (i.audio)
                        if (const auto us = i.footage->find(at / 1000))
                            on.append({&i, *us + at % 1000});
                for (const auto &[i, us] : std::as_const(on))
                    i->audio->mix(us, pairs.data(), n, on.size() > 1 ? 1.f / std::sqrt(float(on.size())) : 1.f);
                for (int s = 0; s < n; ++s) { // no clicks where pieces meet
                    const qint64 edge = std::min(samples + s - firstSample, untilSample - 1 - samples - s);
                    if (edge < 240)
                        for (int k = 0; k < 2; ++k)
                            pairs[size_t(s * 2 + k)] *= float(edge) / 240.f;
                }
                out.sound(pairs.data(), n);
                samples = heard;
            }
            if (!progress(std::min(1.0, (inMovie) / total)))
                throw std::runtime_error("Cancelled");
        }
        before += length;
    }
    out.finish();
    return double(pictures) / plan.fps;
}

} // namespace movie
