// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Remuxer.h"
#include "Movie.h"

#include <stdexcept>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/display.h>
#include <libavutil/mem.h>
}

static constexpr int kRates[16] = {96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050,
                                   16000, 12000, 11025, 8000, 7350, 0, 0, 0};

[[noreturn]] static void fail(const char *what, int err)
{
    char b[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(err, b, sizeof b);
    throw std::runtime_error(std::string(what) + ": " + b);
}

// The parameter sets that precede the first picture, needed for an MP4 header.
static QByteArray parameterSets(const MediaFrame &f)
{
    const auto &d = f.data;
    for (qsizetype i = 0; i + 4 < d.size(); ++i) {
        if (d[i] || d[i + 1] || d[i + 2] != 1)
            continue;
        const quint8 b = quint8(d[i + 3]);
        const bool picture = f.codec == MediaFrame::H265 ? ((b >> 1) & 0x3f) < 32 : (b & 0x1f) >= 1 && (b & 0x1f) <= 5;
        if (picture)
            return d.left(i > 0 && d[i - 1] == 0 ? i - 1 : i);
        i += 3;
    }
    return {};
}

static void setExtradata(AVCodecParameters *p, const QByteArray &d)
{
    p->extradata = static_cast<uint8_t *>(av_mallocz(size_t(d.size()) + AV_INPUT_BUFFER_PADDING_SIZE));
    if (!p->extradata)
        throw std::bad_alloc();
    memcpy(p->extradata, d.constData(), size_t(d.size()));
    p->extradata_size = int(d.size());
}

struct Adts {
    int header = 0, rateIndex = 0, channels = 0, profile = 0;
};
static bool parseAdts(const QByteArray &d, Adts &a)
{
    if (d.size() < 8 || quint8(d[0]) != 0xff || (quint8(d[1]) & 0xf6) != 0xf0)
        return false;
    a.header = (quint8(d[1]) & 1) ? 7 : 9;
    a.profile = (quint8(d[2]) >> 6) + 1;
    a.rateIndex = (quint8(d[2]) >> 2) & 15;
    a.channels = ((quint8(d[2]) & 1) << 2) | (quint8(d[3]) >> 6);
    return kRates[a.rateIndex] && a.channels && d.size() > a.header;
}

Remuxer::Remuxer(QString path, Writer w) : m_path(std::move(path)), m_writer(std::move(w)) {}

Remuxer::~Remuxer()
{
    if (!m_ctx)
        return;
    if (m_ctx->pb) {
        if (m_path.isEmpty()) {
            av_freep(&m_ctx->pb->buffer);
            avio_context_free(&m_ctx->pb);
        } else {
            avio_closep(&m_ctx->pb);
        }
    }
    avformat_free_context(m_ctx);
}

int Remuxer::writePacket(void *self, const uint8_t *data, int size)
{
    auto *r = static_cast<Remuxer *>(self);
    return r->m_writer(QByteArray(reinterpret_cast<const char *>(data), size)) ? size : AVERROR_EXIT;
}

void Remuxer::begin()
{
    m_started = true;
    const MediaFrame *video = nullptr, *audio = nullptr;
    for (const auto &f : m_waiting) {
        if (f.kind == MediaFrame::Video && !video)
            video = &f;
        if (f.kind == MediaFrame::Audio && f.codec == MediaFrame::Aac && !audio)
            audio = &f;
    }
    if (!video)
        throw std::runtime_error("The recording has no video");

    const bool file = !m_path.isEmpty();
    int e = avformat_alloc_output_context2(&m_ctx, nullptr, file ? "mp4" : "mpegts", nullptr);
    if (e < 0)
        fail("Could not start the video file", e);
    m_video = avformat_new_stream(m_ctx, nullptr);
    if (!m_video)
        throw std::bad_alloc();
    AVCodecParameters *vp = m_video->codecpar;
    vp->codec_type = AVMEDIA_TYPE_VIDEO;
    vp->codec_id = video->codec == MediaFrame::H265 ? AV_CODEC_ID_HEVC : AV_CODEC_ID_H264;
    m_video->time_base = {1, 90000};
    setExtradata(vp, parameterSets(*video));
    if (file) {
        // The size is only written in the parameter sets, so let the parser read it.
        const AVCodec *codec = avcodec_find_decoder(vp->codec_id);
        AVCodecParserContext *parser = av_parser_init(vp->codec_id);
        AVCodecContext *cc = codec ? avcodec_alloc_context3(codec) : nullptr;
        if (parser && cc) {
            QByteArray padded = video->data + QByteArray(AV_INPUT_BUFFER_PADDING_SIZE, 0);
            uint8_t *out = nullptr;
            int n = 0;
            parser->flags |= PARSER_FLAG_COMPLETE_FRAMES;
            av_parser_parse2(parser, cc, &out, &n, reinterpret_cast<uint8_t *>(padded.data()), int(video->data.size()), 0, 0, 0);
            vp->width = parser->width;
            vp->height = parser->height;
        }
        if (arrivesSideways(vp->width, vp->height)) { // players turn it upright
#if LIBAVCODEC_VERSION_INT >= AV_VERSION_INT(60, 15, 100)
            auto *sd = av_packet_side_data_new(&vp->coded_side_data, &vp->nb_coded_side_data, AV_PKT_DATA_DISPLAYMATRIX, 9 * sizeof(int32_t), 0);
            uint8_t *matrix = sd ? sd->data : nullptr;
#else
            uint8_t *matrix = av_stream_new_side_data(m_video, AV_PKT_DATA_DISPLAYMATRIX, 9 * sizeof(int32_t));
#endif
            if (matrix)
                av_display_rotation_set(reinterpret_cast<int32_t *>(matrix), 270);
        }
        avcodec_free_context(&cc);
        if (parser)
            av_parser_close(parser);
        if (vp->codec_id == AV_CODEC_ID_HEVC)
            vp->codec_tag = MKTAG('h', 'v', 'c', '1');
    }

    Adts a;
    if (audio && parseAdts(audio->data, a)) {
        m_audio = avformat_new_stream(m_ctx, nullptr);
        if (!m_audio)
            throw std::bad_alloc();
        AVCodecParameters *ap = m_audio->codecpar;
        ap->codec_type = AVMEDIA_TYPE_AUDIO;
        ap->codec_id = AV_CODEC_ID_AAC;
        ap->sample_rate = m_sampleRate = kRates[a.rateIndex];
        ap->frame_size = 1024;
        av_channel_layout_default(&ap->ch_layout, a.channels);
        m_audio->time_base = {1, m_sampleRate};
        const char asc[2] = {char((a.profile << 3) | (a.rateIndex >> 1)), char(((a.rateIndex & 1) << 7) | (a.channels << 3))};
        setExtradata(ap, QByteArray(asc, 2));
    }

    if (file) {
        m_ctx->url = av_strdup(m_path.toUtf8().constData()); // faststart reopens the file by name
        e = avio_open(&m_ctx->pb, m_path.toUtf8().constData(), AVIO_FLAG_WRITE);
        if (e < 0)
            fail("Could not create the video file", e);
    } else {
        constexpr int size = 188 * 348;
        auto *buffer = static_cast<uint8_t *>(av_malloc(size));
        m_ctx->pb = avio_alloc_context(buffer, size, 1, this, nullptr, &Remuxer::writePacket, nullptr);
        if (!m_ctx->pb)
            throw std::bad_alloc();
        m_ctx->flags |= AVFMT_FLAG_FLUSH_PACKETS;
    }
    AVDictionary *opts = nullptr;
    if (file)
        av_dict_set(&opts, "movflags", "+faststart", 0);
    e = avformat_write_header(m_ctx, &opts);
    av_dict_free(&opts);
    if (e < 0)
        fail("Could not write the video header", e);
    std::vector<MediaFrame> waiting;
    waiting.swap(m_waiting);
    for (const auto &f : waiting)
        write(f);
}

void Remuxer::write(const MediaFrame &f)
{
    QByteArray data = f.data;
    Adts a;
    const bool video = f.kind == MediaFrame::Video;
    if (!video) {
        if (!m_audio || !parseAdts(data, a) || kRates[a.rateIndex] != m_sampleRate)
            return;
        data.remove(0, a.header);
    }
    AVPacket *p = av_packet_alloc();
    if (!p)
        throw std::bad_alloc();
    if (const int e = av_new_packet(p, int(data.size())); e < 0) {
        av_packet_free(&p);
        fail("Out of memory", e);
    }
    memcpy(p->data, data.constData(), size_t(data.size()));
    if (video) {
        p->stream_index = m_video->index;
        p->pts = p->dts = av_rescale_q(f.us, {1, 1000000}, m_video->time_base);
        if (f.key)
            p->flags |= AV_PKT_FLAG_KEY;
        m_lastUs = f.us;
    } else {
        // Audio carries no time of its own; follow the video again after a gap.
        if (m_audioUs < 0 || m_audioUs + 1'000'000 < f.us)
            m_audioUs = qMax(m_audioUs, f.us);
        p->stream_index = m_audio->index;
        p->pts = p->dts = av_rescale_q(m_audioUs, {1, 1000000}, m_audio->time_base);
        p->duration = av_rescale_q(1024, {1, m_sampleRate}, m_audio->time_base);
        p->flags |= AV_PKT_FLAG_KEY;
        m_audioUs += 1024LL * 1000000 / m_sampleRate;
    }
    const int w = av_interleaved_write_frame(m_ctx, p);
    av_packet_free(&p);
    if (w < 0) {
        m_failed = true;
        fail("Could not write the video", w);
    }
}

void Remuxer::add(MediaFrame &&f)
{
    if (m_started) {
        write(f);
        return;
    }
    if (m_waiting.empty() && !(f.kind == MediaFrame::Video && f.key))
        return; // nothing can be shown before the first full picture
    if (m_waiting.empty())
        m_wallClock = f.wallClock;
    const bool audio = f.kind == MediaFrame::Audio && f.codec == MediaFrame::Aac;
    const bool waitedLongEnough = f.us - (m_waiting.empty() ? f.us : m_waiting.front().us) > 1'500'000;
    m_waiting.push_back(std::move(f));
    if (audio || waitedLongEnough)
        begin();
}

void Remuxer::noSound()
{
    if (!m_started && !m_waiting.empty())
        begin();
}

void Remuxer::finish()
{
    if (m_finished)
        return;
    m_finished = true;
    if (!m_started && !m_waiting.empty())
        begin();
    if (!m_started)
        throw std::runtime_error("There is no recording at that time");
    if (m_failed)
        return;
    const int e = av_write_trailer(m_ctx);
    if (e < 0)
        fail("Could not finish the video", e);
}
