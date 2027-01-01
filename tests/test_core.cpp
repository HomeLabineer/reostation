// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Alerts.h"
#include "Care.h"
#include "Deter.h"
#include "Find.h"
#include "Updates.h"
#include <QJsonDocument>
#include "Devices.h"
#include "Report.h"
#include "EventPictures.h"
#include "Follow.h"
#include "DeviceSettings.h"
#include "StreamClock.h"
#include "Movie.h"
#include "Boxes.h"
#include "Ptz.h"
#include "Talk.h"
#include "BcSession.h"
#include "BcCodec.h"
#include "Health.h"
#include "LiveLine.h"
#include "MediaParser.h"
#include "Recordings.h"
#include <QMutex>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThreadPool>
#include <map>
#include <set>
#include <QRandomGenerator>
#include <QtEndian>
#ifdef Q_OS_WIN
#include "Secrets.h"
#include <qt_windows.h>
#include <wincred.h>
#undef near
#undef far
#undef small
#endif
#include <QtTest>

static QByteArray le32(quint32 v) { QByteArray b(4, 0); qToLittleEndian(v, b.data()); return b; }
static QByteArray videoFrame(bool key, quint32 us, const QByteArray &data)
{
    QByteArray f = QByteArray(key ? "00dc" : "01dc") + "H264" + le32(quint32(data.size())) + le32(0) + le32(us) + le32(0) + data;
    while (f.size() % 8) f += '\0';
    return f;
}

extern "C" {
#include <libavutil/frame.h>
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
}
static void fill(AVFrame *a, int y)
{
    for (int p = 0; p < 3; ++p)
        memset(a->data[p], p ? 128 : y, size_t(a->linesize[p]) * size_t(p ? a->height / 2 : a->height));
}
static int middle(const AVFrame *a, int x = 160, int y = 90) { return a->data[0][y * a->linesize[0] + x]; }

// A device that speaks just enough of the native protocol to show live video of as many cameras as anyone wants.
// Windows asks again for about two seconds before it says that nobody listens there.
#ifdef Q_OS_WIN
static constexpr int kRefusing = 3000;
#else
static constexpr int kRefusing = 0;
#endif

class Device9000 : public QTcpServer
{
public:
    bool handles = true, oneStream = false, pings = true;
    std::set<int> mute;
    bool away = false; // nothing comes or goes, as without a network
    QTcpServer rtsp;   // only whether there is one matters
    QString password = "demo";
    int connections = 0, signIns = 0, begun = 0, stopped = 0, leftOpen = 0;
    bc::Endpoint ep;
    Device9000()
    {
        listen(QHostAddress::LocalHost);
        rtsp.listen(QHostAddress::LocalHost);
        ep = {"127.0.0.1", serverPort(), "admin", "demo", 443, rtsp.serverPort()};
        rtsp.close();
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *s = nextPendingConnection()) {
                ++connections;
                auto *v = new Visit(s);
                connect(s, &QTcpSocket::readyRead, v, [this, v] { read(*v); });
                connect(s, &QTcpSocket::disconnected, this, [this, s, v] {
                    leftOpen += int(v->streams.size());
                    visits.removeOne(v);
                    s->deleteLater();
                });
                visits << v;
            }
        });
        connect(&m_tick, &QTimer::timeout, this, [this] {
            for (Visit *v : std::as_const(visits))
                for (auto &[handle, x] : v->streams)
                    if (!mute.contains(x.camera) && !x.stuck && !away)
                        picture(*v, x);
        });
        m_tick.start(20);
    }
    int streams() const
    {
        int n = 0;
        for (const Visit *v : visits)
            n += int(v->streams.size());
        return n;
    }
    void leave() // what is connected stays so, but hears nothing
    {
        away = true;
        m_rtsp = rtsp.isListening();
        rtsp.close();
        close();
    }
    void comeBack()
    {
        away = false;
        listen(QHostAddress::LocalHost, ep.port);
        if (m_rtsp)
            openRtsp();
        for (Visit *v : std::as_const(visits))
            read(*v);
    }
    void openRtsp() { rtsp.listen(QHostAddress::LocalHost, ep.rtspPort); }
    void stick(int camera) // shows nothing until it is asked for again
    {
        for (Visit *v : std::as_const(visits))
            for (auto &[handle, x] : v->streams)
                x.stuck |= x.camera == camera;
    }
    void drop()
    {
        const auto all = visits;
        for (Visit *v : all)
            v->socket->abort();
    }

private:
    struct Stream {
        quint32 id = 0;
        int camera = 0, count = 0;
        bool stuck = false;
    };
    struct Visit : QObject {
        explicit Visit(QTcpSocket *s) : QObject(s), socket(s) {}
        QTcpSocket *socket;
        QByteArray in, key;
        std::map<int, Stream> streams;
    };
    void reply(Visit &v, quint32 command, quint32 id, quint16 status, const QByteArray &xml = {})
    {
        QByteArray f = bc::frame(command, id, {}, v.key.isEmpty() ? bc::xorCrypt(xml, quint8(id)) : bc::aesCrypt(xml, v.key, true));
        f[16] = char(status & 0xff);
        f[17] = char(status >> 8);
        v.socket->write(f);
    }
    void picture(Visit &v, Stream &x)
    {
        const bool key = x.count % 25 == 0;
        const QByteArray f = videoFrame(key, quint32(x.count) * 20000, QByteArray("\0\0\0\1", 4) + (key ? "\x65" : "\x41") + char(x.camera) + QByteArray(1000, 'v'));
        static const QByteArray ext = "<?xml version=\"1.0\"?><Extension><binaryData>1</binaryData></Extension>";
        v.socket->write(bc::frame(3, x.id, x.count++ % 2 ? QByteArray() : bc::aesCrypt(ext, v.key, true), f)); // some without an extension
    }
    void read(Visit &v)
    {
        v.in += v.socket->readAll();
        if (away)
            return;
        const auto tag = [](const QByteArray &xml, const QByteArray &name) {
            const auto a = xml.indexOf('<' + name + '>') + name.size() + 2;
            return xml.mid(a, xml.indexOf("</" + name + '>') - a);
        };
        for (bc::Header h; bc::parseHeader(v.in, h) == bc::Parse::Ok && v.in.size() >= qsizetype(h.size) + h.bodyLength;) {
            const QByteArray body = v.in.mid(h.size + h.payloadOffset, h.bodyLength - h.payloadOffset);
            v.in.remove(0, h.size + h.bodyLength);
            const quint32 id = h.messageId;
            if (h.command == 1 && h.size == 20) {
                reply(v, 1, id, 200, "<?xml version=\"1.0\"?><body><nonce>abc</nonce></body>");
            } else if (h.command == 1) {
                ++signIns;
                const bool ok = tag(bc::xorCrypt(body, quint8(id)), "password") == bc::hashString(password + "abc").toLatin1();
                reply(v, 1, id, ok ? 200 : 401);
                v.key = bc::hashString("abc-" + password).left(16).toLatin1();
            } else if (h.command == 3) {
                const QByteArray xml = bc::aesCrypt(body, v.key, false);
                if (oneStream && !v.streams.empty()) {
                    reply(v, 3, id, 400);
                    continue;
                }
                ++begun;
                reply(v, 3, id, 200);
                v.streams[handles ? tag(xml, "handle").toInt() : 0] = {id, tag(xml, "channelId").toInt()};
            } else if (h.command == 4) {
                const auto x = v.streams.find(handles ? tag(bc::aesCrypt(body, v.key, false), "handle").toInt() : 0);
                reply(v, 4, id, 200);
                if (x != v.streams.end()) {
                    picture(v, x->second); // was on its way
                    v.streams.erase(x);
                    ++stopped;
                }
            } else if (h.command != 93 || pings) {
                reply(v, h.command, id, 200);
            }
        }
    }
    QList<Visit *> visits;
    QTimer m_tick;
    bool m_rtsp = false;
};

class Watcher : public liveline::Viewer
{
public:
    std::atomic<int> frames = 0, keys = 0, overs = 0, wrong = 0, last = -1, waits = 0;
    std::atomic<qint64> us = -1;
    explicit Watcher(int camera) : m_camera(camera) {}
    bool frame(const MediaFrame &f) override
    {
        const int before = frames++;
        keys += f.key;
        last = int(f.us / 1000);
        wrong += overs || f.data[5] != char(m_camera) || (!before && (!f.key || f.us)) || f.us <= us;
        us = f.us;
        return true;
    }
    void over() override { ++overs; }
    void waiting(bool on) override { waits = on; }

private:
    int m_camera;
};

// Live video of several cameras over one connection.
struct Watching {
    std::shared_ptr<Watcher> w;
    liveline::Seat seat;
    Watching(const Device9000 &d, int camera, bool battery = false) : w(std::make_shared<Watcher>(camera))
    {
        Camera c;
        c.channel = camera;
        c.battery = battery;
        seat = liveline::watch(d.ep, c, w);
    }
};
static bool playsOn(const std::vector<Watching> &all, const std::set<int> &except = {})
{
    std::vector<int> before;
    for (const auto &x : all)
        before.push_back(x.w->frames);
    QTest::qWait(300);
    for (size_t i = 0; i < all.size(); ++i)
        if ((all[i].w->frames > before[i] + 3) == except.contains(int(i)) || all[i].w->wrong)
            return false;
    return true;
}
static Camera camera(int channel)
{
    Camera c;
    c.channel = channel;
    return c;
}

class TestCore : public QObject
{
    Q_OBJECT
    // A recorder that answers from recorded replies and keeps what it is told.
    struct StandIn {
        QJsonObject replies;
        QList<std::pair<QString, QJsonObject>> sent;
        bool deaf = false; // says yes and changes nothing
        bool spreads = false; // a new motion zone goes over the others, too, as real recorders do
        QStringList bare;  // commands that came without a camera
        static QString id(const QString &c, const QJsonObject &p)
        {
            return p.contains("channel") ? QStringLiteral("%1-%2%3").arg(c).arg(p["channel"].toInt()).arg(p["ai_type"].toString()) : c;
        }
        static void merge(QJsonObject &into, const QJsonObject &from)
        {
            for (auto i = from.begin(); i != from.end(); ++i)
                if (i->isObject() && into[i.key()].isObject()) {
                    auto o = into[i.key()].toObject();
                    merge(o, i->toObject());
                    into[i.key()] = o;
                } else {
                    into[i.key()] = *i;
                }
        }
        StandIn()
        {
            QFile f(QFINDTESTDATA("data/recorder.json"));
            if (f.open(QIODevice::ReadOnly))
                replies = QJsonDocument::fromJson(f.readAll()).object();
            NvrHttp::standIn = [this](const QString &c, const QJsonObject &p) -> QJsonObject {
                const QJsonObject ok{{"code", 0}}, no{{"code", 1}, {"error", QJsonObject{{"detail", "not support"}}}};
                if (c == "Login")
                    return {{"code", 0}, {"value", QJsonObject{{"Token", QJsonObject{{"name", "t"}}}}}};
                if (c.startsWith("Get")) {
                    if (!p.contains("channel"))
                        bare << c;
                    auto r = replies.value(id(c, p)).toObject();
                    if (r.isEmpty())
                        return no;
                    r["code"] = 0;
                    return r;
                }
                sent << std::pair(c, p);
                if (deaf)
                    return ok;
                if (const QString all = p["MdAlarm"].toObject()["scope"].toObject()["table"].toString(); spreads && !all.isEmpty())
                    for (const QString &k : replies.keys())
                        if (k.startsWith(QStringLiteral("GetAiAlarm-%1").arg(p["MdAlarm"].toObject()["channel"].toInt()))) {
                            auto r = replies[k].toObject();
                            auto v = r["value"].toObject();
                            merge(v, {{"AiAlarm", QJsonObject{{"scope", QJsonObject{{"area", all}}}}}});
                            r["value"] = v;
                            replies[k] = r;
                        }
                const QString key = p.size() == 1 ? p.begin().key() : QString();
                const auto body = p.value(key).toObject();
                int ch = body.contains("channel") ? body["channel"].toInt() : body["schedule"].toObject().contains("channel") ? body["schedule"].toObject()["channel"].toInt() : -1;
                const QString get = "Get" + c.mid(3);
                for (const QString &k : replies.keys())
                    if (k == get || (ch < 0 && k.startsWith(get + '-')) || k == QStringLiteral("%1-%2%3").arg(get).arg(ch).arg(body["ai_type"].toString())) {
                        auto r = replies[k].toObject();
                        auto v = r["value"].toObject();
                        merge(v, p);
                        r["value"] = v;
                        replies[k] = r;
                    }
                return ok;
            };
        }
        ~StandIn() { NvrHttp::standIn = {}; }
    };
    static const device::Field *find(const device::Page &p, const QString &path, const device::Group **g = nullptr, const QString &ai = {})
    {
        for (const auto &group : p.groups)
            for (const auto &f : group.fields)
                if (f.path == path && group.aiType == ai) {
                    if (g)
                        *g = &group;
                    return &f;
                }
        return nullptr;
    }
private slots:
    void turnsCameras()
    {
        QList<std::pair<QString, QJsonObject>> sent;
        QJsonObject can;
        NvrHttp::standIn = [&](const QString &c, const QJsonObject &p) -> QJsonObject {
            const auto ok = [](const QJsonObject &v) { return QJsonObject{{"code", 0}, {"value", v}}; };
            if (c == "Login")
                return ok({{"Token", QJsonObject{{"name", "t"}}}});
            if (c == "GetAbility")
                return ok({{"Ability", QJsonObject{{"abilityChn", QJsonArray{QJsonObject(), can}}}}});
            if (c == "GetPtzPreset")
                return ok({{"PtzPreset", QJsonArray{QJsonObject{{"id", 1}, {"enable", 1}, {"name", "Gate"}}, QJsonObject{{"id", 2}, {"enable", 0}, {"name", ""}}}}});
            if (c == "GetPtzPatrol")
                return ok({{"PtzPatrol", QJsonArray{QJsonObject{{"id", 0}, {"enable", 1}}}}});
            if (c == "GetZoomFocus")
                return {{"code", 0}, {"value", QJsonObject{{"ZoomFocus", QJsonObject{{"focus", QJsonObject{{"pos", 60}}}}}}},
                        {"range", QJsonObject{{"ZoomFocus", QJsonObject{{"focus", QJsonObject{{"pos", QJsonObject{{"min", 0}, {"max", 223}}}}}}}}}};
            if (c == "GetAutoFocus")
                return ok({{"AutoFocus", QJsonObject{{"disable", 0}}}});
            if (c == "GetPtzGuard")
                return ok({{"PtzGuard", QJsonObject{{"benable", 1}, {"bexistPos", 1}, {"timeout", 60}}}});
            if (c == "GetAiCfg")
                return ok({{"aiTrack", 2}, {"bSmartTrack", 0}});
            sent << std::pair(c, p);
            return ok({});
        };
        const auto undo = qScopeGuard([] { NvrHttp::standIn = {}; });
        const auto ver = [](int v) { return QJsonObject{{"ver", v}, {"permit", 7}}; };
        NvrHttp h({"h", 1, "u", "p"}, {});
        can = {{"ptzCtrl", ver(64)}, {"ptzType", ver(0)}, {"supportPtzSpeed", ver(1)}}; // a real fixed camera says this
        QVERIFY(!ptz::read(h, 1).any());
        can = {{"ptzType", ver(1)}};
        QVERIFY(ptz::read(h, 1).zoom && !ptz::read(h, 1).pan);
        can = {{"ptzType", ver(2)}, {"ptzPreset", ver(1)}, {"ptzPatrol", ver(1)}};
        const ptz::Able a = ptz::read(h, 1);
        QVERIFY(a.pan && a.tilt && a.zoom && a.speed && a.places);
        QCOMPARE(a.saved.size(), 1);
        QCOMPARE(a.saved[0].name, QString("Gate"));
        QCOMPARE(a.patrols.size(), 1);
        QCOMPARE(a.freeId, 2);
        QCOMPARE(ptz::direction(-1, 1), QString("LeftUp"));
        QCOMPARE(ptz::direction(0, -1), QString("Down"));
        QCOMPARE(ptz::direction(1, 0), QString("Right"));
        QVERIFY(a.focus && a.focusMax == 223 && a.focusAt == 60);
        QVERIFY(a.autoFocus && *a.autoFocus && !a.tracks); // it doesn't claim to track
        QVERIFY(a.guard && a.guard->set && a.guard->on && a.guard->seconds == 60);
        can["aiTrack"] = ver(1);
        const auto tracks = ptz::read(h, 1).tracks;
        QVERIFY(tracks && !*tracks); // aiTrack only says how, once there is a switch
        sent.clear();
        ptz::move(h, 1, "Left", 25);
        ptz::move(h, 1, "Left", 0);
        ptz::stop(h, 1);
        ptz::go(h, 1, 1);
        ptz::savePlace(h, 1, {2, "Shed"});
        QCOMPARE(sent[0].second, (QJsonObject{{"channel", 1}, {"op", "Left"}, {"speed", 25}}));
        QCOMPARE(sent[1].second, (QJsonObject{{"channel", 1}, {"op", "Left"}}));
        QCOMPARE(sent[2].second, (QJsonObject{{"channel", 1}, {"op", "Stop"}}));
        QCOMPARE(sent[3].second, (QJsonObject{{"channel", 1}, {"op", "ToPos"}, {"id", 1}}));
        QCOMPARE(sent[4].first, QString("SetPtzPreset"));
        QCOMPARE(sent[4].second["PtzPreset"].toObject(), (QJsonObject{{"channel", 1}, {"enable", 1}, {"id", 2}, {"name", "Shed"}}));
        sent.clear();
        ptz::setTracking(h, 1, true);
        ptz::focusAt(h, 1, 90);
        ptz::setAutoFocus(h, 1, false);
        ptz::setGuardHere(h, 1);
        ptz::goToGuard(h, 1);
        ptz::savePatrol(h, 1, 2, "Round", {{1, "Gate"}, {2, "Shed"}}, 99);
        QCOMPARE(sent[0].second, (QJsonObject{{"channel", 1}, {"bSmartTrack", 1}}));
        QCOMPARE(sent[1].second["ZoomFocus"].toObject(), (QJsonObject{{"channel", 1}, {"op", "FocusPos"}, {"pos", 90}}));
        QCOMPARE(sent[2].second["AutoFocus"].toObject(), (QJsonObject{{"channel", 1}, {"disable", 1}}));
        QCOMPARE(sent[3].second["PtzGuard"].toObject(), (QJsonObject{{"channel", 1}, {"cmdStr", "setPos"}, {"bSaveCurrentPos", 1}, {"benable", 1}}));
        QCOMPARE(sent[4].second["PtzGuard"].toObject(), (QJsonObject{{"channel", 1}, {"cmdStr", "toPos"}}));
        const auto round = sent[5].second["PtzPatrol"].toObject();
        QCOMPARE(round["preset"].toArray().size(), 2);
        QCOMPARE(round["preset"].toArray()[0].toObject()["dwellTime"].toInt(), 30);
        QCOMPARE(devices::wire(1503), 3);
        QCOMPARE(devices::firstLens(1503), 1003);
        QVERIFY(devices::secondLens(503) && !devices::secondLens(1003) && devices::numberOf(1503) == 1);
        NvrHttp::readOnly = true;
        const auto back = qScopeGuard([] { NvrHttp::readOnly = false; });
        QVERIFY_THROWS_EXCEPTION(bc::Error, ptz::move(h, 1, "Left", 0));
    }
    // FFmpeg must hear in the packets what went in.
    void twoWayAudioIsOnlyDeniedWhenClear()
    {
        const auto list = [](const char *json) { return QJsonDocument::fromJson(json).array(); };
        const auto all = list(R"([{"talk":{"permit":0,"ver":1},"live":{"ver":1}},{"talk":{"permit":0,"ver":0}},{"live":{"ver":1}},{},{"live":{"ver":1},"supportAudioAlarm":{"ver":1}}])");
        QCOMPARE(deter::talks(all, 0), std::optional(true));
        QCOMPARE(deter::talks(all, 1000), std::optional(true)); // of the second recorder
        QCOMPARE(deter::talks(all, 1), std::optional(false));
        QCOMPARE(deter::talks(all, 2), std::optional(false));
        QCOMPARE(deter::talks(all, 3), std::optional<bool>()); // says nothing at all
        QCOMPARE(deter::talks(all, 4), std::optional<bool>()); // has a loudspeaker
        QCOMPARE(deter::talks(all, 9), std::optional<bool>());
        QCOMPARE(deter::talks(list(R"([{"live":{"ver":1}},{"snap":{"ver":1}}])"), 0), std::optional<bool>()); // firmware that never mentions it
        QCOMPARE(deter::talks({}, 0), std::optional<bool>());
    }

    void talkIsUnderstood()
    {
        const QByteArray xml = "<TalkAbility><duplexList><duplex>FDX</duplex></duplexList><audioStreamModeList><audioStreamMode>followVideoStream</audioStreamMode>"
            "<audioStreamMode>mixAudioStream</audioStreamMode></audioStreamModeList><audioConfigList><audioConfig><priority>0</priority><audioType>adpcm</audioType>"
            "<sampleRate>16000</sampleRate><samplePrecision>16</samplePrecision><lengthPerEncoder>1024</lengthPerEncoder><soundTrack>mono</soundTrack></audioConfig></audioConfigList></TalkAbility>";
        const talk::Ability a = talk::readAbility(xml);
        QCOMPARE(a.blockSize(), 516);
        const QByteArray start = talk::startMessage(7, a);
        QVERIFY(start.contains("<channelId>7</channelId>") && start.contains("<audioStreamMode>mixAudioStream<") && start.contains("<lengthPerEncoder>1024<"));
        QVERIFY_THROWS_EXCEPTION(bc::Error, talk::readAbility(QByteArray(xml).replace("adpcm", "aac")));
        QVERIFY_THROWS_EXCEPTION(bc::Error, talk::readAbility({}));

        QByteArray pcm;
        QList<int> in;
        for (int i = 0; i < 16000; ++i) {
            in << int(9000 * std::sin(i * 0.17) * std::sin(i * 0.0007));
            qint16 v = qToLittleEndian(qint16(in.last()));
            pcm.append(reinterpret_cast<char *>(&v), 2);
        }
        talk::Encoder e(a.samples);
        QList<QByteArray> blocks;
        for (qsizetype i = 0; i < pcm.size(); i += 777) // any size of piece
            blocks += e.feed(pcm.mid(i, 777));
        QCOMPARE(blocks.size(), 15);
        const QByteArray p = talk::packet(blocks[0]);
        QCOMPARE(p.left(12), QByteArray::fromHex("303177620802080200010001"));
        QCOMPARE(p.size(), 12 + 520);

        const AVCodec *codec = avcodec_find_decoder(AV_CODEC_ID_ADPCM_IMA_WAV);
        AVCodecContext *ctx = avcodec_alloc_context3(codec);
        av_channel_layout_default(&ctx->ch_layout, 1);
        ctx->sample_rate = 16000;
        ctx->block_align = 516;
        ctx->bits_per_coded_sample = 4;
        QCOMPARE(avcodec_open2(ctx, codec, nullptr), 0);
        AVPacket *pkt = av_packet_alloc();
        AVFrame *f = av_frame_alloc();
        double wrong = 0, loud = 0;
        for (int b = 0; b < blocks.size(); ++b) {
            QCOMPARE(blocks[b].size(), 516);
            QCOMPARE(av_new_packet(pkt, 516), 0);
            memcpy(pkt->data, blocks[b].constData(), 516);
            QCOMPARE(avcodec_send_packet(ctx, pkt), 0);
            av_packet_unref(pkt);
            QCOMPARE(avcodec_receive_frame(ctx, f), 0);
            QCOMPARE(f->nb_samples, 1025); // the first repeats where the last block ended
            const auto *out = reinterpret_cast<const qint16 *>(f->data[0]);
            for (int i = 0; i < 1024; ++i) {
                const double want = in[b * 1024 + i];
                wrong += std::pow(out[i + 1] - want, 2);
                loud += want * want;
            }
        }
        av_frame_free(&f);
        av_packet_free(&pkt);
        avcodec_free_context(&ctx);
        QVERIFY2(wrong < loud / 300, qPrintable(QString::number(loud / wrong)));
    }
    void knowsWhoRings()
    {
        const auto ev = [](int ch, const char *status) {
            return "<AlarmEvent version=\"1.1\"> <channelId>" + QByteArray::number(ch) + "</channelId> <status>" + status + "</status> <AItype>people</AItype> </AlarmEvent>";
        };
        QCOMPARE(talk::ringing("<body><AlarmEventList version=\"1.1\">" + ev(0, "MD") + ev(7, "MD,visitor") + ev(2, "none") + "</AlarmEventList></body>"), QList<int>{7});
        QCOMPARE(talk::ringing("<body></body>"), QList<int>());
    }
    void settingsAdaptToTheCamera()
    {
        StandIn nvr;
        NvrHttp http({"h", 1, "u", "p"}, {});
        const auto wide = device::load(http, 4, 0), old = device::load(http, 1, 0), bell = device::load(http, 7, 0);
        if (qEnvironmentVariableIsSet("SHOW"))
            for (const auto &p : {wide, old, bell, device::load(http, -1, 4)}) {
                for (const auto &g : p.groups)
                    for (const auto &f : g.fields) {
                        QStringList c;
                        for (const auto &x : f.choices)
                            c << x.second;
                        qInfo().noquote() << g.title << "|" << f.label << "|" << f.kind << f.value.toVariant().toString() << c.mid(0, 6).join(",") << f.min << f.max;
                    }
                qInfo() << "missing" << p.missing;
            }
        QCOMPARE(find(wide, "osdChannel.name")->value.toString(), "Camera 4");
        QVERIFY(find(wide, "mode") && !find(old, "mode"));
        QVERIFY(find(bell, "eDoorbellLightState") && !find(wide, "eDoorbellLightState"));
        QVERIFY(find(old, "mirroring") && !find(wide, "mirroring"));
        QVERIFY(find(wide, "sensitivity", nullptr, "people") && !find(old, "sensitivity", nullptr, "people"));
        QCOMPARE(find(wide, "newSens.sensDef")->value.toInt(), 41); // 10 on the device
        QCOMPARE(find(wide, "schedule.table.TIMING")->value.toString(), "0-24");
        // Only the encodings that carry this camera's bit.
        const auto *rate = find(bell, "mainStream.bitRate");
        QVERIFY(rate);
        const auto *size = find(bell, "mainStream.size");
        for (const auto &c : size->choices)
            QVERIFY2(c.first.toString() != "4608*1728", "another camera's size");
        for (const auto &c : nvr.bare)
            QVERIFY2(!c.endsWith("V20"), qPrintable(c));
    }
    void settingsChangeOnlyWhatWasAsked()
    {
        StandIn nvr;
        NvrHttp http({"h", 1, "u", "p"}, {});
        const auto page = device::load(http, 4, 0);
        const device::Group *g = nullptr;
        const auto before = nvr.replies["GetImage-4"].toObject()["value"].toObject()["Image"].toObject();
        find(page, "bright", &g);
        while (g->command != "Image") // the spotlight has a brightness too
            ++g;
        QCOMPARE(device::save(http, *g, {{"bright", 140}}), QStringList());
        auto expect = before;
        expect["bright"] = 140;
        QCOMPARE(nvr.sent.last().first, "SetImage");
        QCOMPARE(nvr.sent.last().second["Image"].toObject(), expect);

        find(page, "newSens.sensDef", &g);
        QCOMPARE(device::save(http, *g, {{"newSens.sensDef", 30}}), QStringList());
        QCOMPARE(nvr.sent.last().second, (QJsonObject{{"MdAlarm", QJsonObject{{"channel", 4}, {"useNewSens", 1}, {"newSens", QJsonObject{{"sensDef", 21}}}}}}));

        find(page, "stay_time", &g, "vehicle");
        QCOMPARE(device::save(http, *g, {{"stay_time", 3}}), QStringList());
        QCOMPARE(nvr.sent.last().second, (QJsonObject{{"AiAlarm", QJsonObject{{"channel", 4}, {"ai_type", "vehicle"}, {"stay_time", 3}}}}));

        // Its answer names camera 0; the change must still go to camera 4.
        for (const auto &x : page.groups)
            if (x.command == "AudioAlarmV20")
                g = &x;
        QCOMPARE(device::save(http, *g, {{"schedule.table.MD", "22-6"}}), QStringList());
        const auto schedule = nvr.sent.last().second["Audio"].toObject()["schedule"].toObject();
        QCOMPARE(schedule["channel"].toInt(), 4);
        QCOMPARE(device::hoursOf(schedule["table"].toObject()["MD"].toString()), "22-6");
        QVERIFY(!schedule["table"].toObject()["AI_PEOPLE"].isUndefined());

        const auto all = device::load(http, -1, 4);
        const device::Group *mail = nullptr;
        QVERIFY(find(all, "smtpServer", &mail));
        QCOMPARE(find(all, "password", nullptr)->value.toString(), "");
        QCOMPARE(device::save(http, *mail, {{"smtpPort", 587}}), QStringList());
        QCOMPARE(nvr.sent.last().second, (QJsonObject{{"Email", QJsonObject{{"smtpPort", 587}}}})); // and no password

        nvr.deaf = true;
        find(page, "osdChannel.enable", &g);
        QCOMPARE(device::save(http, *g, {{"osdChannel.enable", 0}}), QStringList{"Show camera name on video"});
        NvrHttp::readOnly = true;
        const auto sent = nvr.sent.size();
        QVERIFY_THROWS_EXCEPTION(bc::Error, device::save(http, *g, {{"osdChannel.enable", 0}}));
        NvrHttp::readOnly = false;
        QCOMPARE(nvr.sent.size(), sent);
    }
    void copyingToOtherCameras()
    {
        using namespace device;
        StandIn nvr;
        NvrHttp http({"h", 1, "u", "p"}, {});
        const Page from = load(http, 4, 0), bell = load(http, 7, 0);
        const auto pick = [](const Page &p, const QString &command, const QString &path, const QString &ai = {}, const QString &title = {}) {
            for (const Group &g : p.groups)
                for (const Field &f : g.fields)
                    if (g.command == command && f.path == path && g.aiType == ai && (title.isEmpty() || g.title == title))
                        return Place{&g, &f};
            return Place{};
        };
        // What belongs to one camera is never offered, and nothing of the recorder's own.
        for (const auto &[c, path, ai] : {std::tuple("Osd", "osdChannel.name", ""), {"Enc", "mainStream.size", ""}, {"Enc", "subStream.bitRate", ""}, {"MdAlarm", "scope.table", ""}, {"AiAlarm", "scope.area", "people"},
                                          {"Mask", "enable", ""}, {"Mask", "area", ""}, {"Isp", "rotation", ""}, {"Isp", "mirroring", ""}}) {
            const Place p = pick(from, c, path, ai);
            if (p.field)
                QVERIFY2(!copyable(*p.group, *p.field), path);
        }
        for (const Group &g : bell.groups)
            for (const Field &f : g.fields)
                if (g.command == "AutoReply")
                    QVERIFY(!copyable(g, f));
        for (const Group &g : load(http, -1, 4).groups)
            for (const Field &f : g.fields)
                QVERIFY2(!copyable(g, f), qPrintable(f.path));

        // The same path in another group is another setting.
        const Place people = pick(from, "AiAlarm", "sensitivity", "people"), vehicles = pick(from, "AiAlarm", "sensitivity", "vehicle");
        QVERIFY(people.field && vehicles.field);
        QVERIFY(!accepts(*people.group, *people.field, *vehicles.group, *vehicles.field));
        const Place record = pick(from, "RecV20", "schedule.table.MD"), siren = pick(from, "AudioAlarmV20", "schedule.table.MD");
        QVERIFY(record.field && siren.field);
        QVERIFY(!accepts(*record.group, *record.field, *siren.group, *siren.field));
        QCOMPARE(counterpart(bell, *people.group, *people.field).group->aiType, "people");
        QVERIFY(accepts(*people.group, *people.field, *counterpart(bell, *people.group, *people.field).group, *counterpart(bell, *people.group, *people.field).field));

        // Numbers on the same scale, choices the other one has, hours that can be read.
        Field n = *people.field;
        n.max += 1;
        QVERIFY(!accepts(*people.group, *people.field, *people.group, n));
        Field choice;
        choice.kind = Field::Choice;
        choice.path = "dayNight";
        choice.value = "Color";
        choice.choices = {{"Auto", ""}, {"Color", ""}};
        Group isp;
        isp.command = "Isp";
        Field less = choice;
        QVERIFY(accepts(isp, choice, isp, less));
        less.choices = {{"Auto", ""}};
        QVERIFY(!accepts(isp, choice, isp, less));
        Field hours = *record.field;
        for (const auto &[value, good] : {std::pair(QString(), true), {QString("0-24"), true}, {QString("18-6"), true}, {QString(168, '1'), true}, {QString("days"), false}, {QString(167, '1') + 'x', false}, {QString("never"), false}}) {
            hours.value = value;
            QCOMPARE(accepts(*record.group, hours, *record.group, *record.field), good);
            QCOMPARE(accepts(*record.group, *record.field, *record.group, hours), good);
        }
        // Set another way there: the number that is shown isn't the one in force.
        auto old = nvr.replies["GetMdAlarm-7"].toObject();
        if (!old.isEmpty()) {
            auto v = old["value"].toObject(), m = v["MdAlarm"].toObject();
            m["useNewSens"] = 0;
            v["MdAlarm"] = m;
            old["value"] = v;
            nvr.replies["GetMdAlarm-7"] = old;
            const Page now = load(http, 7, 0); // a place points into its page
            const Place a = pick(from, "MdAlarm", "newSens.sensDef"), b = pick(now, "MdAlarm", "newSens.sensDef");
            QVERIFY(a.field && b.field && b.field->idle);
            QVERIFY(!accepts(*a.group, *a.field, *b.group, *b.field));
        }
    }
    void copyingChangesNothingElse()
    {
        using namespace device;
        StandIn nvr;
        NvrHttp http({"h", 1, "u", "p"}, {});
        QSet<QString> asked;
        const auto answer = NvrHttp::standIn;
        NvrHttp::standIn = [&](const QString &c, const QJsonObject &p) { asked << c; return answer(c, p); };
        const Page page = load(http, 7, 0, false, {"RecV20"}, http.abilities(7));
        QCOMPARE(asked.contains("GetImage"), false); // only what was wanted
        QCOMPARE(page.groups.size(), 1);
        const Group &g = page.groups[0];
        const auto rec = [&] { return nvr.replies["GetRecV20-7"].toObject()["value"].toObject()["Rec"].toObject(); };
        const auto before = rec();
        const auto field = [&](const QString &path) { for (const Field &f : g.fields) if (f.path == path) return f; return Field(); };
        // What is the same already isn't sent.
        QCOMPARE(copy(http, g, {{"scheduleEnable", field("scheduleEnable").value}}).refused, QStringList());
        QVERIFY(nvr.sent.isEmpty());
        // A changed one takes along what the camera has, not what the other camera has.
        const QString hours = field("schedule.table.MD").value.toString() == u"1-3" ? "2-4" : "1-3";
        const Copied done = copy(http, g, {{"schedule.table.MD", hours}});
        QVERIFY(done.refused.isEmpty() && done.changed.isEmpty() && !done.unsure && done.error.isEmpty());
        QCOMPARE(nvr.sent.size(), 1);
        auto expect = before, schedule = expect["schedule"].toObject(), table = schedule["table"].toObject();
        table["MD"] = tableOf(hours);
        schedule["table"] = table;
        schedule["channel"] = 7;
        expect["schedule"] = schedule;
        QCOMPARE(nvr.sent.last().second["Rec"].toObject(), expect);
        // It is different by now from what `g` was read with, so somebody else's change stays.
        const Copied again = copy(http, g, {{"schedule.table.MD", "5-9"}});
        QCOMPARE(again.changed, QStringList{field("schedule.table.MD").label});
        QCOMPARE(nvr.sent.size(), 1);
        // The line is lost after sending: nobody knows, and that is what it says.
        const Group now = load(http, 7, 0, false, {"RecV20"}).groups[0];
        bool cut = false;
        NvrHttp::standIn = [&](const QString &c, const QJsonObject &p) -> QJsonObject {
            if (cut)
                throw bc::Error("gone");
            cut = c.startsWith("Set");
            return answer(c, p);
        };
        const Copied lost = copy(http, now, {{"schedule.table.MD", "5-9"}});
        QVERIFY(lost.unsure && lost.refused.isEmpty() && !lost.error.isEmpty());
        // Gone before anything was sent: an error, but no doubt.
        const Copied never = copy(http, now, {{"schedule.table.MD", "5-10"}});
        QVERIFY(!never.unsure && !never.error.isEmpty());
        NvrHttp::standIn = answer;
        // It says no.
        const Group last = load(http, 7, 0, false, {"RecV20"}).groups[0];
        NvrHttp::standIn = [&](const QString &c, const QJsonObject &p) -> QJsonObject { return c.startsWith("Set") ? QJsonObject{{"code", 1}, {"error", QJsonObject{{"detail", "no"}}}} : answer(c, p); };
        QCOMPARE(copy(http, last, {{"schedule.table.MD", "7-9"}}).refused, QStringList{field("schedule.table.MD").label});
    }
    void daysThatDiffer()
    {
        const QString always = device::tableOf("0-24");
        QString t = always;
        for (int h = 0; h < 24; ++h)
            t[24 + h] = '0';
        QCOMPARE(device::hoursOf(t), "days");
        QCOMPARE(device::tableOf(t), t); // passes through as it is
        StandIn nvr;
        NvrHttp http({"h", 1, "u", "p"}, {});
        const device::Group *g = nullptr;
        const auto page = device::load(http, 7, 0);
        for (const auto &x : page.groups)
            if (x.command == "PushV20")
                g = &x;
        QVERIFY(g);
        QCOMPARE(device::save(http, *g, {{"schedule.table.MD", t}}), QStringList());
        QCOMPARE(nvr.sent.last().second["Push"].toObject()["schedule"].toObject()["table"].toObject()["MD"].toString(), t);
        const auto again = device::load(http, 7, 0);
        for (const auto &x : again.groups)
            if (x.command == "PushV20")
                for (const auto &f : x.fields)
                    if (f.path == "schedule.table.MD")
                        QCOMPARE(f.value.toString(), t);
    }
    void doorbellAnswersByItself()
    {
        StandIn nvr;
        NvrHttp http({"h", 1, "u", "p"}, {});
        auto page = device::load(http, 7, 0);
        const device::Group *g = nullptr;
        const auto *f = find(page, "fileId", &g);
        QVERIFY(f && f->kind == device::Field::Choice);
        QCOMPARE(f->value.toInt(), -1);
        QCOMPARE(f->choices.size(), 3);
        QCOMPARE(device::save(http, *g, {{"fileId", 1}, {"timeout", 15}}), QStringList());
        QCOMPARE(nvr.sent.last().second, (QJsonObject{{"AutoReply", QJsonObject{{"channel", 7}, {"enable", 1}, {"fileId", 1}, {"timeout", 15}}}}));
        page = device::load(http, 7, 0);
        f = find(page, "fileId", &g);
        QCOMPARE(f->value.toInt(), 1);
        QCOMPARE(device::save(http, *g, {{"fileId", -1}}), QStringList());
        QCOMPARE(nvr.sent.last().second, (QJsonObject{{"AutoReply", QJsonObject{{"channel", 7}, {"enable", 0}}}}));
        nvr.replies["GetAudioFileList-7"] = QJsonObject{{"value", QJsonObject{{"AudioFileList", QJsonValue::Null}}}};
        page = device::load(http, 7, 0);
        QVERIFY(find(page, "fileId")->kind == device::Field::Info && !find(page, "timeout"));
        QVERIFY(!find(device::load(http, 4, 0), "fileId")); // not a doorbell
    }
    void addressIsSentWhole()
    {
        StandIn nvr;
        NvrHttp http({"h", 1, "u", "p"}, {});
        const auto page = device::load(http, -1, 4);
        const device::Group *g = nullptr;
        QVERIFY(find(page, "static.ip", &g)->kind == device::Field::Address);
        QCOMPARE(device::save(http, *g, {{"type", "Static"}, {"static.ip", "192.0.2.30"}}), QStringList());
        const auto sent = nvr.sent.last();
        QCOMPARE(sent.first, "SetLocalLink");
        QCOMPARE(sent.second, (QJsonObject{{"LocalLink", QJsonObject{{"type", "Static"}, {"static", QJsonObject{{"ip", "192.0.2.30"}, {"mask", "255.255.255.0"}, {"gateway", "192.0.2.1"}}},
                                                                     {"dns", QJsonObject{{"auto", 1}, {"dns1", "192.0.2.1"}, {"dns2", ""}}}}}}));
        QVERIFY(find(page, "weekDay", &g));
        QCOMPARE(device::save(http, *g, {{"weekDay", "Everyday"}, {"hour", 4}}), QStringList());
        QVERIFY(nvr.bare.contains("GetAutoMaint") && nvr.bare.contains("GetLocalLink")); // these are about the recorder, not a camera
    }
    void lookingAfterTheRecorder()
    {
        QList<std::pair<QString, QJsonObject>> sent;
        QJsonValue news = 0;
        NvrHttp::standIn = [&](const QString &c, const QJsonObject &p) -> QJsonObject {
            sent << std::pair(c, p);
            QJsonObject v{{"rspCode", 200}};
            if (c == "Login")
                v = {{"Token", QJsonObject{{"name", "t"}}}};
            else if (c == "GetUser")
                v = {{"User", QJsonArray{QJsonObject{{"userName", "admin"}, {"level", "admin"}}, QJsonObject{{"userName", "watcher"}, {"level", "guest"}}}}};
            else if (c == "CheckFirmware")
                v = {{"newFirmware", news}};
            else if (c == "UpgradeStatus")
                v = {{"Status", QJsonObject{{"Persent", 40}}}};
            return {{"code", 0}, {"value", v}};
        };
        const auto undo = qScopeGuard([] { NvrHttp::standIn = {}; NvrHttp::readOnly = false; });
        NvrHttp http({"h", 1, "u", "p"}, {});
        const auto users = care::users(http, "admin");
        QCOMPARE(users.size(), 2);
        QVERIFY(users[0].self && users[0].admin && !users[1].admin && !users[1].self);
        QVERIFY(care::nameProblem("cam.viewer-2", users).isEmpty());
        for (const char *bad : {"", "Watcher", "a b", "x\"y", "abcdefghijklmnopqrstuvwxyz1234567"})
            QVERIFY(!care::nameProblem(bad, users).isEmpty());
        QVERIFY(!care::passwordProblem("12345").isEmpty() && care::passwordProblem("123456").isEmpty() && !care::passwordProblem(QString(32, 'x')).isEmpty());
        care::addUser(http, "new", "secret1", false);
        QCOMPARE(sent.last(), (std::pair<QString, QJsonObject>("AddUser", {{"User", QJsonObject{{"userName", "new"}, {"password", "secret1"}, {"level", "guest"}}}})));
        care::removeUser(http, "new");
        QCOMPARE(sent.last(), (std::pair<QString, QJsonObject>("DelUser", {{"User", QJsonObject{{"userName", "new"}}}})));
        care::eraseDisk(http, 2); // the second disk is number 1 to the recorder
        QCOMPARE(sent.last(), (std::pair<QString, QJsonObject>("Format", {{"HddInfo", QJsonObject{{"id", QJsonArray{1}}}}})));
        QVERIFY(!care::findUpdate(http).there);
        news = 1;
        QVERIFY(care::findUpdate(http).there);
        news = QJsonObject{{"firmVer", "v9"}};
        QCOMPARE(care::findUpdate(http).version, "v9");
        QCOMPARE(care::updateProgress(http), 40);
        NvrHttp::readOnly = true;
        const auto before = sent.size();
        QVERIFY_THROWS_EXCEPTION(bc::Error, care::restart(http));
        QVERIFY_THROWS_EXCEPTION(bc::Error, care::eraseDisk(http, 1));
        QVERIFY_THROWS_EXCEPTION(bc::Error, care::startUpdate(http));
        QCOMPARE(sent.size(), before);
    }
    void aSilentDeviceHoldsUpNobody()
    {
        QSemaphore asked, go;
        std::atomic<int> logins{0};
        NvrHttp::standIn = [&](const QString &c, const QJsonObject &p) -> QJsonObject {
            if (c != "Login")
                return {{"code", 0}, {"value", QJsonObject{{"DevInfo", QJsonObject{{"model", "M"}, {"name", "N"}, {"channelNum", 1}}}}}};
            ++logins;
            if (p["User"].toObject()["userName"] == "silent") {
                asked.release();
                go.acquire();
            }
            return {{"code", 0}, {"value", QJsonObject{{"Token", QJsonObject{{"name", "t"}}}}}};
        };
        const auto undo = qScopeGuard([] { NvrHttp::standIn = {}; NvrHttp::signOut(); });
        const auto ask = [](const char *user) { return [user] { NvrHttp(bc::Endpoint{"192.0.2.1", 9000, user, "x"}, {}).about(); }; };
        const std::unique_ptr<QThread> silent(QThread::create(ask("silent"))), again(QThread::create(ask("silent"))), other(QThread::create(ask("other")));
        silent->start();
        QVERIFY(asked.tryAcquire(1, 5000));
        again->start();
        other->start();
        const bool through = other->wait(3000);
        const bool waits = !again->wait(200); // the same device is still asked by one at a time
        go.release(2);
        QVERIFY(silent->wait(5000) && again->wait(5000) && other->wait(5000));
        QVERIFY(through);
        QVERIFY(waits);
        QCOMPARE(logins.load(), 2); // and then they share the sign-in
    }
    void reportsKeepSecrets()
    {
        Scrubber s;
        s.secret("Hunter2!");
        s.hide("192.0.2.20", "<address 1>");
        s.hide("nvr.example.org", "<address 2>");
        s.hide("Front Door", "<camera 1>");
        s.hide("Front Door Left", "<camera 2>");
        s.hide("Yard", "<camera 3>");
        const std::pair<const char *, const char *> all[] = {
            {"live: rtsp://admin:Hunter2!@192.0.2.20:554/Preview_01_sub", "live: rtsp://<address 1>:554/Preview_01_sub"},
            {"rtsp://u:p%40ss@198.51.100.7/x", "rtsp://<address>/x"},
            {"cmd=Search&token=8f3a9c&user=x", "cmd=Search&token=<secret>&user=x"},
            {"password=abc def", "password=<secret> def"},
            {"xHunter2!x", "x<secret>x"},
            {"Front Door Left, front door, Yard, Yardstick", "<camera 2>, <camera 1>, <camera 3>, Yardstick"},
            {"Could not reach nvr.example.org: refused", "Could not reach <address 2>: refused"},
            {"write to someone@example.com", "write to <email>"},
            {"ec:71:db:00:53:01 and 00-00-5E-00-53-01", "<mac> and <mac>"},
            {"fe80::1ff:fe23:4567:890a", "<address>"},
            {"uid ABCD0000EFGH1234", "uid <id>"},
            {"session 0123456789abcdef", "session <id>"},
            {"/home/somebody/Videos/x.mp4", "~/Videos/x.mp4"},
            // And what a report is for has to stay.
            {"firmware v3.0.0.136_20121112, v3.6.5.597_26082822", "firmware v3.0.0.136_20121112, v3.6.5.597_26082822"},
            {"at 12:34:56, Qt 6.9.1, mpv v0.41.0", "at 12:34:56, Qt 6.9.1, mpv v0.41.0"},
            {"Reolink Duo 2 PoE, RLN36, N5MB01, 4608 x 1728", "Reolink Duo 2 PoE, RLN36, N5MB01, 4608 x 1728"},
        };
        for (const auto &[in, out] : all)
            QCOMPARE(s.clean(in), QString(out));
        // What people call things, and what they call a clip.
        QCOMPARE(s.clean("said: Saved the group “Back of the house”. You can pick it"), "said: Saved the group “<name>”. You can pick it");
        s.hide("Barn  East", "<camera 4>");
        QCOMPARE(s.clean("Barn  East and Barn East"), "<camera 4> and <camera 4>");
        logbook::clear();
        logbook::names("/srv/old clips");
        logbook::names("/srv/my clips/");
        logbook::add("said", "Saved to /srv/my clips/2026-12-24 The dog's leg/a b.mp4");
        logbook::add("said", "Saved to /srv/old clips/Birthday");
        logbook::add("said", "Couldn't create the folder /srv/my clips");
        const auto kept = logbook::last(3);
        QVERIFY(kept[0].endsWith("Saved to /srv/my clips/…") && kept[1].endsWith("Saved to /srv/old clips/…") && kept[2].endsWith("the folder /srv/my clips"));
        s.place("garage.family.example", "<address 3>");
        QCOMPARE(s.clean("Yard at garage.family.example, 192.0.2.9", false), "Yard at <address 3>, <address>"); // without the names
        logbook::clear();
        for (int i = 0; i < 700; ++i)
            logbook::add("test", QString("line %1").arg(i));
        logbook::add("test", "same");
        logbook::add("test", "same");
        logbook::add("test", "rtsp://admin:secret@host/x");
        const auto last = logbook::last(3);
        QCOMPARE(last.size(), 3);
        QVERIFY(last[1].contains("same  (2 times)") && last[2].endsWith("rtsp://host/x"));
        QCOMPARE(logbook::last(10000).size(), 500);
        logbook::clear();
    }

    void logFile()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("deep/down/reostation.log");
        const auto text = [](const QString &p) { QFile f(p); return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString(); };
        logbook::clear();
        logbook::secret("hunter2");
        QVERIFY(logbook::open(path, "one") && logbook::path() == path && logbook::before().isEmpty());
#ifndef Q_OS_WIN // there the folder decides who may read it
        QCOMPARE(QFile::permissions(path) & (QFile::ReadGroup | QFile::WriteGroup | QFile::ReadOther | QFile::WriteOther), QFile::Permissions());
#endif
        logbook::add("test", "sign-in with hunter2 failed: https://u:p@h/x?token=abc123&y");
        QVERIFY(text(path).contains("sign-in with <hidden> failed") && !text(path).contains("hunter2") && !text(path).contains("abc123") && !text(path).contains("u:p@"));
        for (int i = 0; i < 100; ++i)
            logbook::add("test", "again");
        QCOMPARE(text(path).count("again"), 3); // the first, the tenth, the hundredth
        logbook::add("web", "GetX: refused");
        logbook::addNew("background", "refused");
        QCOMPARE(text(path).count("refused"), 1);
        logbook::close("quit");
        QVERIFY(text(path).trimmed().endsWith("quit") && logbook::path().isEmpty());
        logbook::add("test", "after closing"); // goes nowhere
        QVERIFY(!text(path).contains("after closing"));

        QVERIFY(logbook::open(path, "two", 20'000));
        QVERIFY(logbook::before().first().endsWith("started: one") && logbook::before().last().endsWith("quit"));
        for (int i = 0; i < 1000; ++i)
            logbook::add("test", QString("line %1 ").arg(i) + QString(60, 'x'));
        QVERIFY(QFileInfo(path).size() <= 20'000 && QFileInfo(path + ".1").size() <= 20'000);
        QVERIFY(text(path).contains("line 999 ") && !QFile::exists(path + ".2"));
        logbook::close({});
        QVERIFY(!logbook::open(path + "/nowhere/reostation.log", "three") && logbook::path().isEmpty());
        logbook::add("test", "still fine without a file");
        logbook::clear();
    }
    void wrongPasswordsAreTriedOnce()
    {
        int tries = 0;
        QString right = "good";
        NvrHttp::standIn = [&](const QString &c, const QJsonObject &p) -> QJsonObject {
            if (c == "Login") {
                ++tries;
                if (p["User"].toObject()["password"].toString() != right)
                    return {{"code", 1}, {"error", QJsonObject{{"rspCode", -7}, {"detail", "login failed"}}}};
                return {{"code", 0}, {"value", QJsonObject{{"Token", QJsonObject{{"name", "t"}}}}}};
            }
            return {{"code", 0}, {"value", QJsonObject()}};
        };
        const auto undo = qScopeGuard([] { NvrHttp::standIn = {}; NvrHttp::signOut(); });
        const bc::Endpoint ep{"door.example", 9000, "me", "old"};
        for (int i = 0; i < 5; ++i)
            QVERIFY_THROWS_EXCEPTION(bc::Rejected, NvrHttp(ep, {}).read("GetTime", {}));
        QCOMPARE(tries, 1);
        QVERIFY(bc::rejected(ep));
        QVERIFY_THROWS_EXCEPTION(bc::Rejected, bc::Session(ep).login()); // the other way in knows it, too
        auto other = ep;
        other.password = "good";
        QVERIFY(!bc::rejected(other));
        NvrHttp(other, {}).read("GetTime", {});
        QCOMPARE(tries, 2);
        bc::setRejected(ep, false);
        QVERIFY(!bc::rejected(ep));
    }
    void init()
    {
        liveline::forget();
        liveline::times = {.linger = 400, .again = 400, .silence = 600, .patience = 1800, .lost = 1200, .retry = 300, .step = 150, .alone = 60000, .settled = 60000, .most = 4 * 1024 * 1024};
    }
    void cleanup()
    {
        liveline::hurry();
        const auto pool = QThreadPool::globalInstance();
        for (int i = 0; i < 300 && !pool->waitForDone(0); ++i)
            QTest::qWait(10);
        QVERIFY(pool->waitForDone(0)); // no connection outlives its viewers
    }
    void manyCamerasOnOneConnection()
    {
        Device9000 d;
        std::vector<Watching> all;
        for (int i = 0; i < 7; ++i)
            all.emplace_back(d, i);
        QTRY_VERIFY(std::ranges::all_of(all, [](const auto &x) { return x.w->frames > 0; }));
        QVERIFY(playsOn(all));
        QVERIFY(d.connections == 1 && d.signIns == 1 && d.streams() == 7);
        // One goes, and the others don't notice. It comes back.
        all[2].seat.reset();
        QTRY_COMPARE(d.streams(), 6);
        const int before = all[2].w->frames;
        QVERIFY(playsOn(all, {2}));
        QCOMPARE(int(all[2].w->frames), before);
        all[2] = Watching(d, 2);
        QTRY_COMPARE(d.streams(), 7);
        QVERIFY(playsOn(all));
        // Another page: all go, others come, with no new sign-in.
        all.clear();
        QTRY_COMPARE(d.streams(), 0);
        QTest::qWait(150);
        for (int i = 7; i < 12; ++i)
            all.emplace_back(d, i);
        QTRY_COMPARE(d.streams(), 5);
        QVERIFY(playsOn(all));
        QCOMPARE(d.connections, 1);
        // It ends a while after the last one, and only once each stream was stopped.
        all.clear();
        QTRY_COMPARE(d.streams(), 0);
        QTRY_VERIFY(QThreadPool::globalInstance()->waitForDone(0));
        QTest::qWait(50);
        QVERIFY(d.stopped == 13 && d.begun == 13 && d.leftOpen == 0);
        QVERIFY(liveline::ready(d.ep, camera(0)));
    }
    void oneCameraWatchedTwice()
    {
        Device9000 d;
        std::vector<Watching> all;
        all.emplace_back(d, 0);
        QTRY_VERIFY(all[0].w->frames > 40 && all[0].w->frames % 25 > 15); // well after a full picture
        QElapsedTimer t;
        t.start();
        all.emplace_back(d, 0);
        QTRY_VERIFY_WITH_TIMEOUT(all[1].w->frames > 10, 200);
        QVERIFY(all[1].w->us < 200000); // it is up to date, not behind by what came at once
        QVERIFY(playsOn(all));
        QVERIFY(d.begun == 1 && d.streams() == 1);
        all[0].seat.reset();
        QVERIFY(playsOn(all, {0}));
        QCOMPARE(d.streams(), 1);
    }
    void aPlayerThatLagsIsAlone()
    {
        liveline::times.most = 100'000; // more than what comes at once at the start, about 1.5 seconds
        Device9000 d;
        std::vector<Watching> all;
        all.emplace_back(d, 0);
        all.emplace_back(d, 1);
        auto lazy = liveline::play(d.ep, camera(1)), good = liveline::play(d.ep, camera(1));
        const auto got = std::make_shared<std::atomic<qint64>>(0);
        QThreadPool::globalInstance()->start([queue = good->queue, got] {
            char b[4096];
            for (qint64 n; (n = queue->read(b, sizeof b)) > 0;)
                *got += n;
        });
        QTRY_VERIFY_WITH_TIMEOUT(*got > 160'000, 10000); // the lazy one is full long before that
        QVERIFY(playsOn(all));
        char b[4096];
        qint64 kept = 0;
        for (qint64 n; (n = lazy->queue->read(b, sizeof b)) > 0;) // it doesn't wait for more, so it has ended
            kept += n;
        QVERIFY(kept > 50'000 && kept < 200'000);
        QVERIFY(d.connections == 1 && d.streams() == 2);
        QVERIFY(liveline::ready(d.ep, camera(1))); // that was the player, not the camera
        good.reset();
        lazy.reset();
    }
    void aSilentCamera()
    {
        Device9000 d;
        std::vector<Watching> all;
        for (int i = 0; i < 4; ++i)
            all.emplace_back(d, i);
        QTRY_VERIFY(std::ranges::all_of(all, [](const auto &x) { return x.w->frames > 0; }));
        d.mute = {1};
        QTRY_COMPARE_WITH_TIMEOUT(int(all[1].w->overs), 1, 1500);
        QVERIFY(playsOn(all, {1}));
        QVERIFY(!liveline::ready(d.ep, camera(1)) && liveline::ready(d.ep, camera(0)));
        QVERIFY(d.streams() == 3 && d.connections == 1);
        // One that never shows anything, but may need a while to wake up.
        d.mute = {5, 6};
        all.emplace_back(d, 5);
        all.emplace_back(d, 6, true);
        QTRY_COMPARE_WITH_TIMEOUT(int(all[4].w->overs), 1, 1500);
        QCOMPARE(int(all[5].w->overs), 0);
        d.mute.clear();
        QTRY_VERIFY(all[5].w->frames > 0);
        QVERIFY(playsOn(all, {1, 4}));
    }
    void allCamerasSilent()
    {
        Device9000 d;
        std::vector<Watching> all;
        all.emplace_back(d, 0);
        all.emplace_back(d, 1);
        QTRY_VERIFY(all[0].w->frames > 0 && all[1].w->frames > 0);
        d.mute = {0, 1};
        QTRY_VERIFY_WITH_TIMEOUT(all[0].w->overs && all[1].w->overs, 1500); // the device is there, so it's them
        QVERIFY(!liveline::ready(d.ep, camera(0)) && !liveline::ready(d.ep, camera(1)) && liveline::ready(d.ep, camera(2)));
        // Nor does the device say anything: the connection is dead, as after a night asleep. The next one isn't better.
        d.openRtsp();
        d.mute = {2};
        d.pings = false;
        all.clear();
        all.emplace_back(d, 2);
        QTRY_VERIFY_WITH_TIMEOUT(all[0].w->overs, 6000);
        QVERIFY(!liveline::ready(d.ep, camera(3))); // until someone has come back
    }
    void onlyTheNewestIsShown()
    {
        Device9000 d;
        d.handles = false;
        std::vector<Watching> all;
        for (int i = 0; i < 4; ++i)
            all.emplace_back(d, i);
        QTRY_VERIFY_WITH_TIMEOUT(all[0].w->overs && all[1].w->overs && all[2].w->overs, 2500);
        QVERIFY(!liveline::ready(d.ep, camera(3)) && !liveline::ready(d.ep, camera(9)));
        // Trying it anyway doesn't take the picture from the one that has it.
        all.emplace_back(d, 0);
        QTRY_COMPARE(int(all[4].w->overs), 1);
        QVERIFY(playsOn(all, {0, 1, 2, 4}));
    }
    void aSecondStreamIsRefused()
    {
        Device9000 d;
        d.oneStream = true;
        std::vector<Watching> all;
        for (int i = 0; i < 3; ++i)
            all.emplace_back(d, i);
        QTRY_VERIFY_WITH_TIMEOUT(all[1].w->overs && all[2].w->overs, 500);
        QVERIFY(playsOn(all, {1, 2}));
        QVERIFY(!liveline::ready(d.ep, camera(1)) && !liveline::ready(d.ep, camera(2)) && liveline::ready(d.ep, camera(0)));
    }
    void aLostConnectionComesBackOnce()
    {
        Device9000 d;
        std::vector<Watching> all;
        for (int i = 0; i < 7; ++i)
            all.emplace_back(d, i);
        QTRY_VERIFY(std::ranges::all_of(all, [](const auto &x) { return x.w->frames > 0; }));
        d.drop();
        QTRY_COMPARE_WITH_TIMEOUT(d.streams(), 7, 1000);
        QVERIFY(playsOn(all)); // in the same player, which only had a pause
        QVERIFY(d.connections == 2 && d.signIns == 2 && std::ranges::none_of(all, [](const auto &x) { return x.w->overs > 0; }));
    }
    // After a jolt the recorder forgets single streams and goes on with the others.
    void aStuckCameraIsAskedForAgain()
    {
        Device9000 d;
        d.openRtsp();
        std::vector<Watching> all;
        for (int i = 0; i < 4; ++i)
            all.emplace_back(d, i);
        QVERIFY(QTest::qWaitFor([&] { return all[3].w->frames > 120; }, 5000)); // well side by side
        d.stick(1);
        d.stick(2);
        QTest::qWait(200);
        const qint64 us = all[1].w->us;
        QTRY_VERIFY_WITH_TIMEOUT(all[1].w->us > us && all[2].w->us > us, 1000);
        QVERIFY(all[1].w->us > us + 300'000); // the time that passed is in it
        QVERIFY(playsOn(all));
        QVERIFY(std::ranges::none_of(all, [](const auto &x) { return x.w->overs || x.w->wrong; }));
        QVERIFY(d.begun == 6 && d.stopped == 2 && d.connections == 1);
        // Again and again is too much, and so is one that doesn't come back.
        d.stick(1);
        QTRY_COMPARE_WITH_TIMEOUT(d.begun, 7, 1000);
        QVERIFY(playsOn(all));
        d.stick(1);
        QTRY_COMPARE_WITH_TIMEOUT(int(all[1].w->overs), 1, 1000);
        QVERIFY(!liveline::ready(d.ep, camera(1)));
        d.mute = {2};
        QTRY_COMPARE_WITH_TIMEOUT(int(all[2].w->overs), 1, 2000);
        QVERIFY(playsOn(all, {1, 2}));
    }
    void twoCamerasDoNotSilenceEachOther()
    {
        // Neither on a recorder where one of them got stuck, which isn't taken for one that shows a single camera
        Device9000 good;
        std::vector<Watching> two;
        two.emplace_back(good, 0);
        two.emplace_back(good, 1);
        QVERIFY(QTest::qWaitFor([&] { return two[1].w->frames > 120; }, 5000));
        good.stick(0);
        QTRY_COMPARE_WITH_TIMEOUT(good.begun, 3, 1000);
        QVERIFY(playsOn(two));
        QVERIFY(!two[0].w->overs && !two[1].w->overs && liveline::ready(good.ep, camera(5)));
        // nor where one never shows anything
        Device9000 half;
        half.mute = {0};
        std::vector<Watching> one;
        one.emplace_back(half, 0);
        one.emplace_back(half, 1);
        QTRY_COMPARE_WITH_TIMEOUT(int(one[0].w->overs), 1, 3000);
        QVERIFY(playsOn(one, {0}));
        QVERIFY(liveline::ready(half.ep, camera(5)));
        // nor on one that really shows only one: that is settled after at most one more try.
        Device9000 bad;
        bad.handles = false;
        std::vector<Watching> both;
        both.emplace_back(bad, 0);
        both.emplace_back(bad, 1);
        QTRY_COMPARE_WITH_TIMEOUT(both[0].w->overs + both[1].w->overs, 1, 3000);
        QVERIFY(!liveline::ready(bad.ep, camera(5)));
        const int begun = bad.begun;
        QVERIFY(playsOn(both, {both[0].w->overs ? 0 : 1}));
        QVERIFY(bad.begun == begun && begun <= 3);
    }
#ifdef Q_OS_WIN
    void passwordsAreKept()
    {
        const secrets::Attributes mine{{"service", "reostation-test"}, {"host", "camera.example"}, {"user", "admin"}};
        const auto gone = qScopeGuard([] { CredDeleteW(L"ReoStation/host=camera.example/service=reostation-test/user=admin", CRED_TYPE_GENERIC, 0); });
        QString error;
        QVERIFY(secrets::lookup(mine, &error).isEmpty() && error.isEmpty());
        const QString password = QStringLiteral("pä$s \"wörd\" 日本");
        QVERIFY2(secrets::store(mine, "A test", password, &error), qPrintable(error));
        QCOMPARE(secrets::lookup(mine), password);
        QVERIFY(secrets::store(mine, "A test", "another", &error));
        QCOMPARE(secrets::lookup(mine), QString("another"));
        QVERIFY(secrets::lookup({{"service", "reostation-test"}, {"host", "other.example"}, {"user", "admin"}}).isEmpty());
    }
#endif
    void withoutANetworkItWaits()
    {
        Device9000 d;
        d.openRtsp();
        std::vector<Watching> all;
        for (int i = 0; i < 7; ++i)
            all.emplace_back(d, i);
        QTRY_VERIFY(std::ranges::all_of(all, [](const auto &x) { return x.w->frames > 5; }));
        d.leave();
        QTest::qWait(3000);
        QVERIFY(std::ranges::none_of(all, [](const auto &x) { return x.w->overs > 0; })); // neither way would help
        QVERIFY(std::ranges::all_of(all, [](const auto &x) { return x.w->waits == 1; }));
        d.comeBack();
        QTRY_VERIFY_WITH_TIMEOUT(std::ranges::all_of(all, [](const auto &x) { return x.w->waits == 0; }), 1000);
        QVERIFY(playsOn(all));
        QVERIFY(d.connections == 2 && d.signIns == 2);
        // A pause that the connection survives isn't even noticed.
        d.leave();
        QTest::qWait(700);
        d.comeBack();
        QTest::qWait(700);
        QVERIFY(playsOn(all));
        QVERIFY(d.connections == 2 && std::ranges::none_of(all, [](const auto &x) { return x.w->overs || x.w->waits; }));
        // Nobody left: it doesn't go on trying.
        d.leave();
        QTest::qWait(1600);
        all.clear();
        QTRY_VERIFY_WITH_TIMEOUT(QThreadPool::globalInstance()->waitForDone(0), 1000 + kRefusing);
    }
    void theOtherWayAndBack()
    {
        Device9000 d;
        d.openRtsp();
        std::vector<Watching> all;
        for (int i = 0; i < 3; ++i)
            all.emplace_back(d, i);
        QTRY_VERIFY(std::ranges::all_of(all, [](const auto &x) { return x.w->frames > 0; }));
        QVERIFY(playsOn(all));
        d.close(); // only this protocol
        d.drop();
        QTRY_VERIFY_WITH_TIMEOUT(std::ranges::all_of(all, [](const auto &x) { return x.w->overs == 1; }), 2000 + 2 * kRefusing);
#ifdef Q_OS_WIN
        QSKIP("The rest counts tries within two seconds, and here one takes that long.");
#endif
        QVERIFY(!liveline::ready(d.ep, camera(0)) && !liveline::invites(d.ep, camera(0)));
        // One camera tries for all of them, after pauses that grow.
        QList<qint64> tries;
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < 2000) {
            if (liveline::invites(d.ep, camera(0))) {
                tries << t.elapsed();
                QVERIFY(!liveline::invites(d.ep, camera(1)));
                Watching w(d, 0);
                QTRY_COMPARE_WITH_TIMEOUT(int(w.w->overs), 1, 1000);
            }
            QTest::qWait(10);
        }
        QVERIFY2(tries.size() == 3, qPrintable(QString::number(tries.size())));
        QVERIFY(tries[2] - tries[1] > 1.5 * double(tries[1] - tries[0]));
        d.listen(QHostAddress::LocalHost, d.ep.port);
        QVERIFY(QTest::qWaitFor([&] { return liveline::invites(d.ep, camera(0)); }, 4000));
        all.clear();
        all.emplace_back(d, 0);
        QVERIFY(!liveline::invites(d.ep, camera(1))); // not before that one has a picture
        QTRY_VERIFY(all[0].w->frames > 0);
        QTRY_VERIFY_WITH_TIMEOUT(liveline::invites(d.ep, camera(1)), 1000);
        QVERIFY(liveline::ready(d.ep, camera(2)));
    }
    void aConnectionThatKeepsBreakingIsLeft()
    {
        Device9000 d;
        d.openRtsp();
        std::vector<Watching> all;
        all.emplace_back(d, 0);
        all.emplace_back(d, 1);
        for (int i = 0; i < 2; ++i) { // twice nobody has to do anything
            QTRY_VERIFY(d.streams() == 2);
            QVERIFY(playsOn(all));
            d.drop();
        }
        QTRY_VERIFY(d.streams() == 2);
        QVERIFY(playsOn(all));
        QVERIFY(all[0].w->overs == 0 && d.connections == 3);
        d.drop();
        QTRY_VERIFY(all[0].w->overs && all[1].w->overs);
        QVERIFY(!liveline::invites(d.ep, camera(0)));
        QTest::qWait(600);
        QVERIFY(!liveline::invites(d.ep, camera(0)));
        QCOMPARE(d.connections, 3);
    }
    void aWrongPasswordIsTriedOnceForAll()
    {
        Device9000 d;
        d.password = "other";
        std::vector<Watching> all;
        for (int i = 0; i < 7; ++i)
            all.emplace_back(d, i);
        QTRY_VERIFY(std::ranges::all_of(all, [](const auto &x) { return x.w->overs == 1; }));
        all.clear();
        all.emplace_back(d, 0);
        QTRY_COMPARE(int(all[0].w->overs), 1);
        QCOMPARE(d.signIns, 1);
        // The right one gets in at once.
        d.ep.password = "other";
        all.emplace_back(d, 0);
        QTRY_VERIFY(all[1].w->frames > 0);
        bc::setRejected({"127.0.0.1", d.ep.port, "admin", "demo"}, false);
    }
    void quittingDoesNotWait()
    {
        liveline::times.linger = 60000;
        Device9000 d;
        std::vector<Watching> all;
        for (int i = 0; i < 7; ++i)
            all.emplace_back(d, i);
        QTRY_COMPARE(d.streams(), 7);
        QElapsedTimer t;
        t.start();
        all.clear();
        liveline::hurry();
        QTRY_VERIFY(QThreadPool::globalInstance()->waitForDone(0));
        QVERIFY2(t.elapsed() < 500, qPrintable(QString::number(t.elapsed())));
        QCOMPARE(d.stopped, 7);
        QCOMPARE(int(Watching(d, 0).w->overs), 1); // and nothing new begins
    }
    void answersAreNotTrusted()
    {
        QJsonArray disks, cams;
        NvrHttp::standIn = [&](const QString &c, const QJsonObject &) -> QJsonObject {
            const auto ok = [](const QJsonObject &v) { return QJsonObject{{"code", 0}, {"value", v}}; };
            if (c == "Login")
                return ok({{"Token", QJsonObject{{"name", "t"}}}});
            if (c == "GetHddInfo")
                return ok({{"HddInfo", disks}});
            if (c == "GetDevInfo")
                return ok({{"DevInfo", QJsonObject{{"type", "NVR"}}}});
            if (c == "GetChannelstatus")
                return ok({{"status", cams}});
            return ok({});
        };
        const auto undo = qScopeGuard([] { NvrHttp::standIn = {}; NvrHttp::signOut(); });
        const auto disk = [](const QJsonValue &n) { return QJsonObject{{"number", n}, {"capacity", 1000}, {"mount", 1}, {"format", 1}}; };
        disks = {disk(0), disk(1), disk(1), disk("2"), disk(-1), QJsonObject{{"capacity", 5}}};
        NvrHttp http({"odd.example", 1, "u", "p"}, {});
        QList<int> numbers;
        for (const Disk &d : http.recorder().disks)
            numbers << d.number;
        QCOMPARE(numbers, (QList<int>{1, 2, 0, 0, 0, 0})); // 0: can't be erased
        QVERIFY_THROWS_EXCEPTION(bc::Error, care::eraseDisk(http, 0));
        const auto cam = [](const QJsonValue &n) { return QJsonObject{{"channel", n}, {"name", "x"}, {"online", 1}}; };
        cams = {cam(0), cam(0), cam(1003), cam("4"), cam(-2), cam(5), QJsonObject{{"online", 1}}};
        QList<int> channels;
        for (const Camera &c : http.cameras())
            channels << c.channel;
        QCOMPARE(channels, (QList<int>{0, 5}));
    }
    void linesAndPackages()
    {
        using namespace recordings;
        QCOMPARE(kindsFromText("package"), int(Detection::Package));
        for (const char *t : {"crossline", "intrusion", "loitering", "legacy", "loss"})
            QCOMPARE(kindsFromText(t), int(Detection::Zone));
        QCOMPARE(kindsFromText("md, people, crossline"), Detection::Motion | Detection::Person | Detection::Zone);
        const auto seen = alerts::parse("<body><AlarmEventList><AlarmEvent><channelId>2</channelId><status>none</status><AItype>none</AItype>"
            "<smartAiTypeList><smartAiType><type>crossline</type><index>2</index></smartAiType><smartAiType><type>intrusion</type><index>0</index></smartAiType></smartAiTypeList>"
            "</AlarmEvent><AlarmEvent><channelId>3</channelId><status>none</status><AItype>none</AItype><smartAiTypeList><smartAiType><type>loss</type><index>0</index></smartAiType></smartAiTypeList></AlarmEvent></AlarmEventList></body>");
        QCOMPARE(seen.size(), 2);
        QCOMPARE(seen[0].kinds, int(Detection::Zone));
        QCOMPARE(seen[1].kinds, 0);
        alerts::Rules r;
        r.on = true;
        alerts::Judge j;
        const QDateTime t(QDate(2026, 12, 26), QTime(12, 0));
        QCOMPARE(j.due({2, Detection::Zone}, r, t), int(Detection::Zone)); // also where only people were chosen
        r.special = false;
        QCOMPARE(j.due({4, Detection::Zone | Detection::Package}, r, t), 0);
    }
    void lightAndSiren()
    {
        StandIn nvr;
        NvrHttp http({"h", 1, "u", "p"}, {});
        const auto can = deter::read(http, 4);
        QVERIFY(can.light && !can.lit && can.siren);
        QVERIFY(!deter::read(http, 7).light && deter::read(http, 7).siren);
        QVERIFY(!deter::read(http, 1).siren);
        QCOMPARE(deter::read(http, 4).talks, std::optional(true));
        QCOMPARE(deter::read(http, 1).talks, std::optional(false));
        deter::setLight(http, 1004, true);
        QCOMPARE(nvr.sent.last().second, (QJsonObject{{"WhiteLed", QJsonObject{{"channel", 4}, {"state", 1}}}}));
        QVERIFY(deter::read(http, 4).lit);
        deter::sound(http, 4);
        QCOMPARE(nvr.sent.last().first, "AudioAlarmPlay");
        QCOMPARE(nvr.sent.last().second["alarm_mode"].toString(), "times"); // ends by itself
        deter::hush(http, 4);
        QCOMPARE(nvr.sent.last().second["manual_switch"].toInt(-1), 0);
        const auto before = nvr.sent.size();
        NvrHttp::readOnly = true;
        const auto back = qScopeGuard([] { NvrHttp::readOnly = false; });
        QVERIFY_THROWS_EXCEPTION(bc::Error, deter::sound(http, 4));
        QCOMPARE(nvr.sent.size(), before);
    }
    void messagesAtTheDoor()
    {
        StandIn nvr;
        NvrHttp http({"h", 1, "u", "p"}, {});
        const auto bell = deter::read(http, 7);
        QVERIFY(bell.speaks);
        QCOMPARE(bell.messages.size(), 2);
        QCOMPARE(bell.messages[0].second, "Leave it at the door");
        QVERIFY(!deter::read(http, 4).speaks);
        deter::say(http, 1007, 1);
        QCOMPARE(nvr.sent.last().first, "QuickReplyPlay");
        QCOMPARE(nvr.sent.last().second, (QJsonObject{{"id", 1}, {"channel", 7}}));
    }
    void newerVersions()
    {
        QVERIFY(updates::newer("v0.25.0", "0.24.9"));
        QVERIFY(updates::newer("0.100.0", "0.25.0"));
        QVERIFY(updates::newer("1.0", "0.25.0"));
        for (const char *no : {"0.25.0", "v0.24.9", "", "latest", "1", "v1.0-beta", "1.0.0; rm"})
            QVERIFY2(!updates::newer(no, "0.25.0"), no);
        const auto answer = [](const QByteArray &page) { return QJsonDocument(QJsonObject{{"tag_name", "v1.2.0"}, {"html_url", QString::fromLatin1(page)}}).toJson(); };
        const auto r = updates::read(answer("https://github.com/HomeLabineer/reostation/releases/tag/v1.2.0"));
        QCOMPARE(r.version, "1.2.0");
        QVERIFY(r.page.toString().endsWith("/tag/v1.2.0"));
        for (const char *page : {"https://evil.example/x", "file:///bin/sh", "https://github.com/HomeLabineer/reostation/releasesX"})
            QCOMPARE(updates::read(answer(page)).page, QUrl(updates::home));
        QVERIFY_THROWS_EXCEPTION(bc::Error, updates::read("[]"));
        using updates::Channel;
        QCOMPARE(int(updates::channelOf("source", true)), int(Channel::Flatpak));
        QCOMPARE(int(updates::channelOf("file", true)), int(Channel::File));
        QCOMPARE(int(updates::channelOf("file", false)), int(Channel::File)); // a .deb
        QVERIFY(updates::command(Channel::File).isEmpty());
        QCOMPARE(int(updates::channelOf("deb", false, true)), int(Channel::Apt)); // our .deb with its source
        QCOMPARE(int(updates::channelOf("deb", false, false)), int(Channel::File)); // and without
        QCOMPARE(int(updates::channelOf("file", false, true)), int(Channel::File));
        QCOMPARE(int(updates::channelOf("apt", false, false)), int(Channel::Apt)); // a distribution's own
        QVERIFY(updates::command(Channel::Apt).contains("reostation"));
        QCOMPARE(int(updates::channelOf("dnf", false)), int(Channel::Dnf));
        QCOMPARE(int(updates::channelOf("aur", false)), int(Channel::Package));
        QVERIFY(updates::command(Channel::Source).isEmpty());
        QVERIFY(updates::command(Channel::Flatpak).contains("io.github.homelabineer.ReoStation"));
    }
    void updateSource()
    {
        QFile file(SOURCE_DIR "/packaging/deb/reostation.sources.in");
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray ours = file.readAll();
        QVERIFY(ours.contains("\nEnabled: yes\n"));
        QVERIFY(updates::sourceOn(ours));
        for (const char *no : {"no", "No", "false", "off", " 0 "})
            QVERIFY2(!updates::sourceOn(QByteArray(ours).replace("Enabled: yes", QByteArray("Enabled: ") + no)), no);
        QVERIFY(updates::sourceOn(QByteArray(ours).replace("Enabled: yes\n", ""))); // yes, unless it says no
        QVERIFY(updates::sourceOn(QByteArray(ours).replace("Enabled: yes", "# Enabled: no")));
        QVERIFY(!updates::sourceOn(QByteArray(ours).replace("\nURIs", "\n#URIs")));
        QVERIFY(!updates::sourceOn({})); // deleted
    }
    void networksToSearch()
    {
        QCOMPARE(find::network("192.168.20"), "192.168.20");
        QCOMPARE(find::network(" 192.168.20. "), "192.168.20");
        QCOMPARE(find::network("10.1.2.3"), "10.1.2");
        QCOMPARE(find::network("172.31.9.1"), "172.31.9");
        for (const char *no : {"8.8.8.8", "172.32.0.1", "300.1.1.1", "192.168", "camera.local", "", "192.168.1.1234", "1.2.3.4.5"})
            QCOMPARE(find::network(no), QString());
        QCOMPARE(find::networks({"192.168.250.7", "192.168.250.9", "nvr.example"}).count("192.168.250"), 1);
    }
    void sidewaysPictures()
    {
        QVERIFY(arrivesSideways(2160, 7680));
        for (const QSize s : {QSize(7680, 2160), QSize(1536, 2048), QSize(1080, 1920), QSize(4608, 1728), QSize(0, 0)})
            QVERIFY(!arrivesSideways(s.width(), s.height()));
        // A quarter turn to the left: what was at the top right comes to the top left.
        AVFrame *f = av_frame_alloc();
        f->format = AV_PIX_FMT_YUV420P;
        f->width = 34;
        f->height = 102;
        QVERIFY(av_frame_get_buffer(f, 0) >= 0);
        for (int p = 0; p < 3; ++p)
            for (int y = 0; y < (p ? 51 : 102); ++y)
                for (int x = 0; x < (p ? 17 : 34); ++x)
                    f->data[p][y * f->linesize[p] + x] = uint8_t(x + 2 * y);
        Upright up;
        const AVFrame *t = up.of(f);
        QCOMPARE(QSize(t->width, t->height), QSize(102, 34));
        for (int p = 0; p < 3; ++p) {
            const int w = p ? 17 : 34, h = p ? 51 : 102;
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                    QCOMPARE(t->data[p][(w - 1 - x) * t->linesize[p] + y], uint8_t(x + 2 * y));
        }
        f->width = 60; // not that tall any more
        QCOMPARE(up.of(f), f);
        av_frame_free(&f);
    }
    void camerasOfAnotherRecorder()
    {
        QCOMPARE(devices::wire(2007), 7);
        QCOMPARE(devices::wire(-1), -1);
        QCOMPARE(devices::numberOf(2007), 2);
        QVERIFY(!devices::of(3000).valid());
        bc::Endpoint ep;
        ep.host = "cabin";
        devices::set({3, ep, {}, "Cabin"});
        QCOMPARE(devices::of(3004).ep.host, "cabin");
        devices::remove(3);
        QVERIFY(devices::all().isEmpty());
        // Whatever is sent has the recorder's own numbers, however deep they sit.
        StandIn nvr;
        NvrHttp http({"h", 1, "u", "p"}, {});
        const auto page = device::load(http, 1007, 1000);
        const device::Group *g = nullptr;
        QVERIFY(find(page, "scope.area", &g, "people"));
        QCOMPARE(g->channel, 1007);
        QCOMPARE(device::save(http, *g, {{"scope.area", QString(4800, '1')}}), QStringList());
        QCOMPARE(nvr.sent.last().second["AiAlarm"].toObject()["channel"].toInt(), 7);
        for (const auto &x : page.groups)
            if (x.command == "PushV20")
                g = &x;
        QCOMPARE(device::save(http, *g, {{"schedule.table.MD", "8-20"}}), QStringList());
        QCOMPARE(nvr.sent.last().second["Push"].toObject()["schedule"].toObject()["channel"].toInt(), 7);
        QVERIFY(talk::startMessage(1002, {}).contains("<channelId>2</channelId>"));
    }
    void zonesAndMasks()
    {
        StandIn nvr;
        NvrHttp http({"h", 1, "u", "p"}, {});
        const auto page = device::load(http, 7, 0);
        const device::Group *g = nullptr;
        const device::Field *f = find(page, "scope.table", &g);
        QVERIFY(f && f->kind == device::Field::Zone);
        QCOMPARE(QSize(f->columns, f->rows), QSize(80, 60));
        QCOMPARE(f->value.toString().count('1'), 4489); // as the device has it
        QString v = f->value.toString();
        v[5] = v[5] == '1' ? '0' : '1';
        QCOMPARE(device::save(http, *g, {{"scope.table", v}}), QStringList());
        QCOMPARE(nvr.sent.last().first, "SetMdAlarm");
        QCOMPARE(nvr.sent.last().second, (QJsonObject{{"MdAlarm", QJsonObject{{"channel", 7}, {"scope", QJsonObject{{"cols", 80}, {"rows", 60}, {"table", v}}}}}}));
        // A recorder that lays the motion zone over the others as well: those come back.
        nvr.spreads = true;
        const auto area = [&](const char *type) { return device::at(http.read(QStringLiteral("GetAiAlarm"), {{"channel", 7}, {"ai_type", type}}).value, QStringLiteral("AiAlarm.scope.area")).toString(); };
        const QString people = area("people"), vehicles = area("vehicle"), none(4800, '0');
        QVERIFY(!people.isEmpty() && people != none);
        QCOMPARE(device::save(http, *g, {{"scope.table", none}}), QStringList());
        QVERIFY(area("people") == people && area("vehicle") == vehicles);
        QCOMPARE(device::at(http.read(QStringLiteral("GetMdAlarm"), {{"channel", 7}}).value, QStringLiteral("MdAlarm.scope.table")).toString(), none);
        QCOMPARE(device::save(http, *g, {{"scope.table", v}}), QStringList());
        nvr.spreads = false;
        f = find(page, "scope.area", &g, "vehicle");
        QVERIFY(f);
        QCOMPARE(device::save(http, *g, {{"scope.area", v}}), QStringList());
        QCOMPARE(nvr.sent.last().second, (QJsonObject{{"AiAlarm", QJsonObject{{"channel", 7}, {"ai_type", "vehicle"}, {"scope", QJsonObject{{"cols", 80}, {"rows", 60}, {"area", v}}}}}}));
        // Nothing said means everything is watched; nonsense isn't offered.
        const auto wide = device::load(http, 4, 0);
        f = find(wide, "scope.table");
        QCOMPARE(f->value.toString(), QString(144 * 54, '1'));
        auto broken = nvr.replies["GetMdAlarm-4"].toObject();
        auto value = broken["value"].toObject(), md = value["MdAlarm"].toObject(), scope = md["scope"].toObject();
        scope["table"] = "0101";
        md["scope"] = scope;
        value["MdAlarm"] = md;
        broken["value"] = value;
        nvr.replies["GetMdAlarm-4"] = broken;
        QVERIFY(!find(device::load(http, 4, 0), "scope.table"));

        f = find(page, "area", &g);
        QVERIFY(f && f->kind == device::Field::Masks && f->max == 4 && f->value.toArray().isEmpty());
        QVERIFY(f->columns > 100 && f->rows > 100); // the size of the Clear picture
        const int w = f->columns, h = f->rows;
        const QJsonArray two{QJsonArray{0.25, 0.5, 0.1, 0.2}, QJsonArray{0.9, 0.9, 0.5, 0.5}}; // the second hangs over the edge
        QCOMPARE(device::save(http, *g, {{"area", QJsonArray{two[0]}}, {"enable", 1}}), QStringList());
        const auto sent = nvr.sent.last().second["Mask"].toObject();
        QCOMPARE(sent["channel"].toInt(), 7);
        QCOMPARE(sent["enable"].toInt(), 1);
        QCOMPARE(sent["area"].toArray(), (QJsonArray{QJsonObject{{"screen", QJsonObject{{"width", w}, {"height", h}}},
                 {"block", QJsonObject{{"x", qRound(w * 0.25)}, {"y", qRound(h * 0.5)}, {"width", qRound(w * 0.1)}, {"height", qRound(h * 0.2)}}}}}));
        const auto again = device::load(http, 7, 0);
        f = find(again, "area", &g);
        QCOMPARE(f->value.toArray().size(), 1);
        QVERIFY(qAbs(f->value.toArray()[0].toArray()[2].toDouble() - 0.1) < 0.002);
        device::save(http, *g, {{"area", two}});
        const auto over = nvr.sent.last().second["Mask"].toObject()["area"].toArray()[1].toObject()["block"].toObject();
        QCOMPARE(over["x"].toInt() + over["width"].toInt(), w);
        QCOMPARE(over["y"].toInt() + over["height"].toInt(), h);
        QCOMPARE(device::save(http, *g, {{"area", QJsonArray()}, {"enable", 0}}), QStringList());
        // Twice the same one is not two, and one that slipped is not the same.
        const auto put = nvr.replies["GetMask-7"];
        device::save(http, *g, {{"area", QJsonArray{two[0], two[0]}}, {"enable", 1}});
        nvr.deaf = true;
        QCOMPARE(device::save(http, *g, {{"area", two}}), QStringList{"Masked areas"});
        nvr.deaf = false;
        device::save(http, *g, {{"area", QJsonArray{QJsonArray{0.27, 0.5, 0.1, 0.2}}}});
        nvr.deaf = true;
        QCOMPARE(device::save(http, *g, {{"area", QJsonArray{two[0]}}}), QStringList{"Masked areas"});
        nvr.replies["GetMask-7"] = put;
        QCOMPARE(device::save(http, *g, {{"area", QJsonArray{two[0]}}}), QStringList{"Masked areas"});
    }
    void anotherSizeBringsItsRates()
    {
        const auto e = [](const char *size, int w, int fast) {
            return QJsonObject{{"chnBit", 4}, {"mainStream", QJsonObject{{"size", size}, {"width", w}, {"height", 9}, {"bitRate", QJsonArray{fast, 100}}, {"frameRate", QJsonArray{20}}, {"default", QJsonObject{{"bitRate", 100}, {"frameRate", 20}}}}},
                               {"subStream", QJsonObject{{"size", "s"}, {"width", 1}, {"height", 1}, {"bitRate", QJsonArray{5}}}}};
        };
        device::Group g;
        g.command = "Enc";
        g.key = "Enc";
        g.channel = 2;
        const QJsonObject range{{"Enc", QJsonArray{e("big", 16, 900), e("small", 8, 300)}}};
        const QJsonObject now{{"Enc", QJsonObject{{"channel", 2}, {"mainStream", QJsonObject{{"size", "big"}, {"width", 16}, {"height", 9}, {"bitRate", 900}, {"frameRate", 20}}}, {"subStream", QJsonObject{{"size", "s"}, {"bitRate", 5}}}}}};
        const auto m = device::request(g, now, {{"mainStream.size", "small"}}, range)["Enc"].toObject()["mainStream"].toObject();
        QCOMPARE(m["width"].toInt(), 8);
        QCOMPARE(m["bitRate"].toInt(), 100);
        QCOMPARE(m["frameRate"].toInt(), 20);
    }
    void hoursOfTheDay()
    {
        for (const QString h : {"", "0-24", "18-6", "7-19", "0-6", "20-24"})
            QCOMPARE(device::hoursOf(device::tableOf(h)), h);
        QString t = device::tableOf("7-19");
        t[30] = u'1';
        t[31] = u'0';
        QCOMPARE(device::hoursOf(t), "days");
        QCOMPARE(device::hoursOf(QString("10").repeated(84)), "days");
    }
    void clockFindsTheMoment()
    {
        StreamClock c;
        QVERIFY(!c.at(0));
        // Truly begins at 700.35 s; key frames 4.05 s apart; after 600 s a file begins 1.4 s later.
        const auto truth = [](qint64 us) { return 700350 + us / 1000 + (us >= 600'000'000 ? 1400 : 0); };
        for (qint64 us = 0; us < 900'000'000; us += 4'050'000)
            c.add(us, truth(us) / 1000 * 1000);
        for (qint64 us = 0; us < 900'000'000; us += 1'234'567)
            if (us < 595'000'000 || us > 605'000'000)
                QVERIFY2(qAbs(*c.at(us) - truth(us)) < 60, qPrintable(QStringLiteral("%1: %2 ms off").arg(us).arg(*c.at(us) - truth(us))));
        // Exactly 4 s apart says nothing about the fraction: never more than half a second off.
        StreamClock d;
        for (qint64 us = 0; us < 60'000'000; us += 4'000'000)
            d.add(us, 900000 + us / 1000);
        QVERIFY(qAbs(*d.at(30'000'000) - 930500) <= 500);
        // A gap of hours.
        d.add(64'000'000, 30'000'000);
        QVERIFY(qAbs(*d.at(64'000'000) - 30'000'500) <= 500);
        QVERIFY(*d.at(63'000'000) < 1'000'000);
    }
    void clockWorksBothWays()
    {
        StreamClock c;
        for (qint64 us = 0; us < 40'000'000; us += 2'000'000) // from 20 s on, ten minutes later
            c.add(us, (1'000'300 + us / 1000 + (us >= 20'000'000 ? 600'000 : 0)) / 1000 * 1000);
        for (qint64 us : {0LL, 7'000'000LL, 25'000'000LL, 39'000'000LL})
            QVERIFY(qAbs(*c.find(*c.at(us), 40'000'000) - us) < 2000);
        QVERIFY(!c.find(1'300'000, 40'000'000)); // in the hole
        QVERIFY(!c.find(900'000, 40'000'000));
    }
    void editing()
    {
        Edit e({0, 60000}, {10000, 50000}, Edit::All);
        QCOMPARE(e.length(), 40000);
        QVERIFY(e.split(20000) && e.split(30000));
        QVERIFY(!e.split(30050)); // too close
        QVERIFY(e.setRemoved(1, true));
        QCOMPARE(e.length(), 30000);
        QCOMPARE(e.kept().size(), 2);
        QCOMPARE(*e.nextKept(25000), 30000);
        QVERIFY(!e.nextKept(50000));
        QVERIFY(e.show(0, 4));
        QVERIFY(!e.show(0, 4));
        const auto before = e.pieces();
        for (qint64 t : {31000, 35000, 90000})
            e.moveEdge(3, t, false);
        e.moveEdge(3, 90000);
        QCOMPARE(e.pieces().last().to, 60000);
        e.undo(); // the whole drag
        QCOMPARE(e.pieces(), before);
        e.redo();
        QCOMPARE(e.pieces().last().to, 60000);
        const auto copy = Edit::fromJson(e.toJson());
        QVERIFY(copy);
        QCOMPARE(copy->pieces(), e.pieces());
        QVERIFY(e.setRemoved(0, true));
        QVERIFY(!e.setRemoved(2, true)); // something has to stay
        QVERIFY(e.begin(35000));
        QCOMPARE(e.pieces().size(), 1);
        QVERIFY(e.end(40000));
        QCOMPARE(e.length(), 5000);
        while (e.canUndo())
            e.undo();
        QCOMPARE(e.length(), 40000);
        QVERIFY(!Edit::fromJson({}));
        auto bad = e.toJson();
        bad["to"] = 20000;
        QVERIFY(!Edit::fromJson(bad));
    }
    void zoomingIsOneStepBack()
    {
        Edit e({0, 60000}, {0, 60000}, 3);
        QVERIFY(e.split(20000));
        for (double w : {0.9, 0.7, 0.5})
            e.setView(1, QRectF(0.4, 0.45, w, w), false);
        QCOMPARE(e.pieces()[1].view, QRectF(0.4, 0.45, 0.5, 0.5));
        QCOMPARE(e.pieces()[1].zoom(), 2.0);
        QCOMPARE(e.pieces()[0].zoom(), 1.0);
        e.undo();
        QCOMPARE(e.pieces()[1].zoom(), 1.0);
        QCOMPARE(e.pieces().size(), 2);
        e.redo();
        QCOMPARE(e.pieces()[1].zoom(), 2.0);
        e.setView(1, QRectF(0.9, -2, 0.01, 0.01)); // too far
        QVERIFY(qAbs(e.pieces()[1].zoom() - Edit::MostZoom) < 1e-9 && QRectF(0, 0, 1, 1).contains(e.pieces()[1].view));
        const auto copy = Edit::fromJson(e.toJson());
        QVERIFY(copy && copy->pieces() == e.pieces());
        QVERIFY(e.setView(0, QRectF(0.1, 0.1, 0.5, 0.5), false) && e.split(10000)); // another step ends it
        QCOMPARE(e.pieces()[1].zoom(), 2.0); // both halves keep it
        e.undo();
        QCOMPARE(e.pieces().size(), 2);
        QCOMPARE(e.pieces()[0].zoom(), 2.0);
        e.undo();
        QCOMPARE(e.pieces()[0].zoom(), 1.0);
        QVERIFY(e.show(1, 5));
        QCOMPARE(e.pieces()[1].zoom(), 1.0);
        QVERIFY(e.show(1, Edit::All) && !e.setView(1, QRectF(0, 0, 0.5, 0.5)));
        auto bad = e.toJson();
        auto pieces = bad["pieces"].toArray();
        auto one = pieces[0].toObject();
        one["view"] = QJsonArray{0.8, 0.8, 0.5};
        pieces[0] = one;
        bad["pieces"] = pieces;
        QCOMPARE(Edit::fromJson(bad)->pieces()[0].zoom(), 1.0);
    }
    void moviesAreCutExactly()
    {
        // Two cameras of ten seconds, 20 pictures a second; brightness tells the time, and the
        // second is brighter. The second hums from second 5 on.
        QTemporaryDir dir;
        QList<Footage> cams;
        for (int c = 0; c < 2; ++c) {
            Footage f;
            f.channel = c;
            f.path = dir.filePath(QString::number(c) + ".mp4");
            f.size = {320, 180};
            f.fps = 20;
            f.seconds = 10;
            f.sound = c == 1;
            for (int s = 0; s < 10; ++s)
                f.clock.add(s * 1'000'000, 1'000'000 + s * 1000 + (s % 2 ? 0 : 0));
            f.clock.setStretches({{0, 1'000'000, 1'000'000}});
            MovieWriter w(f.path, f.size, 20, f.sound);
            for (int i = 0; i < 200; ++i) {
                AVFrame *a = w.canvas();
                fill(a, i / 2 + 20 + c * 110);
                w.picture();
                std::vector<float> hum(2400 * 2);
                for (int k = 0; k < 2400; ++k)
                    hum[size_t(k) * 2] = hum[size_t(k) * 2 + 1] = i < 100 ? 0.f : 0.5f * float(std::sin((i * 2400 + k) * 0.06));
                w.sound(hum.data(), 2400);
            }
            w.finish();
            cams << f;
        }
        const auto quiet = [](double) { return true; };
        movie::Plan p;
        p.cameras = cams;
        p.edit = Edit({1'000'000, 1'010'000}, {1'000'000, 1'010'000}, 0);
        QVERIFY(p.edit.split(1'002'000) && p.edit.split(1'006'000));
        QVERIFY(p.edit.setRemoved(1, true) && p.edit.show(2, 1));
        p.size = {320, 180};
        p.fps = 20;
        const QString out = dir.filePath("movie.mp4");
        QCOMPARE(movie::render(p, out, quiet), 6.0);
        VideoSource v(out);
        for (double s : {0.0, 1.0, 1.95, 2.0, 2.05, 4.5, 5.95, 0.5}) { // the last goes back
            const double at = s < 2 ? s : s + 4;
            const int want = int(at * 20 + 0.01) / 2 + 20 + (s < 2 ? 0 : 110);
            const AVFrame *a = v.at(qint64(s * 1e6));
            QVERIFY(a);
            QVERIFY2(qAbs(middle(a) - want) <= 1, qPrintable(QString("%1 s: %2, not %3").arg(s).arg(middle(a)).arg(want)));
        }
        const auto loud = [&](double s) {
            AudioSource a(out);
            std::vector<float> b(9600, 0.f);
            a.mix(qint64(s * 1e6), b.data(), 4800, 1);
            float top = 0;
            for (float x : b)
                top = std::max(top, std::abs(x));
            return top;
        };
        QVERIFY(loud(1.0) < 0.05f);
        QVERIFY(loud(3.0) > 0.4f);
        p.edit.setMuted(1, true);
        movie::render(p, dir.filePath("mute.mp4"), quiet);
        QVERIFY(!VideoSource(dir.filePath("mute.mp4")).hasSound());
        // Side by side.
        p.edit = Edit({1'000'000, 1'010'000}, {1'000'000, 1'001'000}, Edit::All);
        p.places = {QRectF(0, 0, 0.5, 1), QRectF(0.5, 0, 0.5, 1)};
        movie::render(p, dir.filePath("both.mp4"), quiet);
        VideoSource both(dir.filePath("both.mp4"));
        const AVFrame *a = both.at(0);
        QVERIFY(a);
        QVERIFY(qAbs(middle(a, 80) - 20) <= 1 && qAbs(middle(a, 240) - 130) <= 1 && qAbs(middle(a, 80, 10) - 16) <= 1);
        // Zoomed in on the right half of a picture that is dark on the left and bright on the right.
        {
            Footage f = cams[0];
            f.path = dir.filePath("halves.mp4");
            MovieWriter w(f.path, f.size, 20, false);
            for (int i = 0; i < 40; ++i) {
                AVFrame *half = w.canvas();
                fill(half, 40);
                for (int y = 0; y < 180; ++y)
                    memset(half->data[0] + y * half->linesize[0] + 160, 200, 160);
                w.picture();
            }
            w.finish();
            f.seconds = 2;
            p.cameras = {f};
            p.edit = Edit({1'000'000, 1'002'000}, {1'000'000, 1'002'000}, 0);
            QVERIFY(p.edit.split(1'001'000) && p.edit.setView(1, QRectF(0.5, 0.25, 0.5, 0.5)));
            movie::render(p, dir.filePath("zoom.mp4"), quiet);
            VideoSource z(dir.filePath("zoom.mp4"));
            const AVFrame *b = z.at(500'000);
            QVERIFY(qAbs(middle(b, 80) - 40) <= 2 && qAbs(middle(b, 240) - 200) <= 2);
            b = z.at(1'500'000);
            for (int x : {6, 80, 240, 314})
                for (int y : {6, 90, 174})
                    QVERIFY2(qAbs(middle(b, x, y) - 200) <= 3, qPrintable(QString("%1,%2: %3").arg(x).arg(y).arg(middle(b, x, y))));
        }
        // An original starts on the key frame before and is not re-encoded.
        const double secs = movie::copyPart(cams[1].path, dir.filePath("part.mp4"), 5'000'000, 7'000'000, quiet);
        QVERIFY2(secs > 1.94 && secs < 4.06, qPrintable(QString::number(secs)));
        VideoSource part(dir.filePath("part.mp4"));
        QVERIFY(qAbs(middle(part.at(0)) - int((7 - secs) * 10 + 130.01)) <= 1);
        QVERIFY(qAbs(middle(part.at(qint64(secs * 1e6) - 50'000)) - (69 + 130)) <= 1);
        QVERIFY(part.hasSound());
        VideoSource again(cams[0].path, true);
        const auto pic = movie::thumbnail(again, 4'500'000, 90);
        QCOMPARE(pic.height, 90);
        QCOMPARE(pic.rgb.size(), pic.width * 90 * 3);
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, movie::render(p, dir.filePath("no.mp4"), [](double) { return false; }));
    }
    void aesRoundTrip()
    {
        const QByteArray key(16, 'k'), text = "<?xml version=\"1.0\"?><body>caf\xc3\xa9</body>";
        const QByteArray e = bc::aesCrypt(text, key, true);
        QCOMPARE(e.size(), text.size());
        QVERIFY(e != text);
        QCOMPARE(bc::aesCrypt(e, key, false), text);
    }
    void xorIsItsOwnInverse()
    {
        const QByteArray text(1000, 'x');
        QCOMPARE(bc::xorCrypt(bc::xorCrypt(text, 250), 250), text);
    }
    void boxesFromAFrameHeader()
    {
        const auto rec = [](char tag, const QByteArray &v) { return QByteArray(1, tag) + char(v.size() & 255) + char(v.size() >> 8) + v; };
        const auto num = [](std::initializer_list<int> l) { QByteArray b; for (int v : l) { b += char(v & 255); b += char(v >> 8); } return b; };
        const QByteArray time = rec(1, QByteArray::fromHex("a086010000000000")); // 100000
        const QByteArray person = rec(1, time + rec(3, num({200, 100})) + rec(4, num({20, 10, 60, 90, 88})));
        const QByteArray plain = rec(1, person + rec(3, time + rec(3, num({200, 100}))));
        const auto wrap = [&](const QByteArray &block, bool raw) {
            const quint32 n = quint32(block.size()) | (raw ? 0x80000000u : 0);
            QByteArray f = QByteArray::fromHex("04224d186040") + char(0);
            for (int i = 0; i < 4; ++i) f += char(n >> (8 * i));
            f += block + QByteArray(4, 0);
            return rec(char(0xff), rec(1, rec(1, QByteArray::fromHex("f049020000000000"))) + rec(2, rec(1, "lz4 ") + rec(2, f)));
        };
        const auto b = boxes::parse(wrap(plain, true), false);
        QVERIFY(b.known);
        QCOMPARE(b.lagUs, 50000);
        QCOMPARE(b.boxes.size(), 1);
        QCOMPARE(b.boxes[0].kind, int(Detection::Person));
        QCOMPARE(b.boxes[0].confidence, 88);
        QVERIFY(qAbs(b.boxes[0].rect.x() - 0.1) < 1e-9 && qAbs(b.boxes[0].rect.bottom() - 0.9) < 1e-9);
        QCOMPARE(boxes::parse(QByteArray(8, 1) + wrap(plain, true), true).boxes.size(), 1);
        // "abcabcabcabc!" packed: three letters, a copy that overlaps itself, a last letter.
        const QByteArray packed = QByteArray::fromHex("35") + "abc" + QByteArray::fromHex("0300") + QByteArray::fromHex("10") + "!";
        QCOMPARE(boxes::unpackLz4(QByteArray::fromHex("04224d18604000") + QByteArray::fromHex("08000000") + packed + QByteArray(4, 0)), QByteArray("abcabcabcabc!"));
        // Damaged data must neither crash nor invent a box outside the picture.
        QRandomGenerator rng(7);
        const QByteArray good = wrap(plain, true);
        for (int i = 0; i < 20000; ++i) {
            QByteArray bad = good.left(rng.bounded(int(good.size()) + 1));
            for (int k = 0; k < 3 && !bad.isEmpty(); ++k)
                bad[rng.bounded(int(bad.size()))] = char(rng.bounded(256));
            if (i % 2 && bad.size() > 37)
                bad[36] = char(quint8(bad[36]) & 0x7f); // read it as packed rather than plain
            for (const Box &x : boxes::parse(bad, i % 3 == 0).boxes)
                QVERIFY(QRectF(0, 0, 1, 1).contains(x.rect));
        }
    }
    void eventPicturesAreAboutTheRightThing()
    {
        using namespace eventpictures;
        const QList<Box> all{{Detection::Vehicle, QRectF(0.1, 0.1, 0.6, 0.6), 99}, {Detection::Person, QRectF(0.8, 0.4, 0.05, 0.2), 60}, {Detection::Person, QRectF(0.5, 0.4, 0.1, 0.4), 60}};
        QCOMPARE(subject(all, Detection::Person | Detection::Vehicle), &all[2]); // the nearer person, not the parked car
        QCOMPARE(subject(all, Detection::Vehicle), &all[0]);
        QCOMPARE(subject(all, Detection::Visitor), &all[2]);
        QCOMPARE(subject(all, Detection::Animal), nullptr);
        QCOMPARE(subject({}, Detection::Person), nullptr);
        for (const QSize &size : {QSize(3840, 2160), QSize(2560, 1920), QSize(600, 800)})
            for (const QRectF &box : {QRectF(0, 0, 0.02, 0.03), QRectF(0.95, 0.9, 0.05, 0.1), QRectF(0.4, 0.3, 0.2, 0.4), QRectF(0, 0, 1, 1)}) {
                const QRectF r = around(box, size);
                QVERIFY(QRectF(-1e-9, -1e-9, 1 + 2e-9, 1 + 2e-9).contains(r));
                QVERIFY(qAbs(r.width() * size.width() / (r.height() * size.height()) - 16.0 / 9) < 1e-6);
                QVERIFY(r.height() >= 0.299 || qAbs(r.width() - 1) < 1e-9);
                QVERIFY(r.adjusted(-1e-9, -1e-9, 1e-9, 1e-9).contains(QPointF(qBound(0.0, box.center().x(), 1.0), box.top())));
            }
    }
    void alertsAreNews()
    {
        using namespace alerts;
        // As a recorder sends it: either field can be the one that knows.
        const auto all = parse("<?xml version=\"1.0\"?> <body> <AlarmEventList version=\"1.1\"> <AlarmEvent version=\"1.1\"> <channelId>0</channelId> <status>none</status> <AItype>dog_cat</AItype> <recording>0</recording> <timeStamp>0</timeStamp> </AlarmEvent> "
                               "<AlarmEvent version=\"1.1\"> <channelId>1</channelId> <status>MD</status> <AItype>none</AItype> </AlarmEvent> <AlarmEvent version=\"1.1\"> <channelId>2</channelId> <status>none</status> <AItype>none</AItype> </AlarmEvent> "
                               "<AlarmEvent version=\"1.1\"> <channelId>7</channelId> <status>MD,visitor</status> <AItype>people,vehicle</AItype> </AlarmEvent> </AlarmEventList> </body>");
        QCOMPARE(all.size(), 4);
        QCOMPARE(all[0].kinds, int(Detection::Animal));
        QCOMPARE(all[1].kinds, int(Detection::Motion));
        QCOMPARE(all[2].kinds, 0);
        QCOMPARE(all[3].kinds, Detection::Motion | Detection::Visitor | Detection::Person | Detection::Vehicle);
        QVERIFY(parse("<body><AlarmEvent><channelId>1").isEmpty() && parse("").isEmpty());

        Rules r;
        Judge j;
        const QDateTime t(QDate(2025, 3, 12), QTime(12, 0));
        QCOMPARE(j.due({1, Detection::Person}, r, t), 0); // off
        r.on = true;
        r.kinds[2] = Detection::Vehicle | Detection::Animal;
        j.reset();
        QCOMPARE(j.due({1, Detection::Motion}, r, t), 0);
        QCOMPARE(j.due({1, Detection::Motion | Detection::Person}, r, t), int(Detection::Person));
        QCOMPARE(j.due({1, Detection::Person}, r, t.addSecs(500)), 0); // still there
        QCOMPARE(j.due({1, 0}, r, t.addSecs(501)), 0);
        QCOMPARE(j.due({1, Detection::Person}, r, t.addSecs(502)), int(Detection::Person));
        j.due({1, 0}, r, t.addSecs(503));
        QCOMPARE(j.due({1, Detection::Person}, r, t.addSecs(561)), 0); // too soon
        QCOMPARE(j.due({2, Detection::Vehicle}, r, t), int(Detection::Vehicle));
        QCOMPARE(j.due({2, Detection::Vehicle | Detection::Animal | Detection::Person}, r, t.addSecs(5)), int(Detection::Animal)); // something else
        r.quiet = true;
        for (const auto &[h, quiet] : {std::pair(21, false), {22, true}, {23, true}, {3, true}, {7, false}, {12, false}})
            QCOMPARE(r.isQuiet(QTime(h, 0)), quiet);
        QCOMPARE(j.due({3, Detection::Person}, r, QDateTime(t.date(), QTime(23, 0))), 0);
        r.from = QTime(9, 0);
        r.to = QTime(17, 0);
        QVERIFY(r.isQuiet(QTime(12, 0)) && !r.isQuiet(QTime(17, 0)) && !r.isQuiet(QTime(8, 59)));
        QCOMPARE(Rules::readKinds(r.kindsText()), r.kinds);
        QCOMPARE(Rules::readKinds("1:2 x 3: :4 5:0"), (QHash<int, int>{{1, 2}, {5, 0}}));
    }
    void followsWhatMattersMost()
    {
        constexpr int person = Detection::Person, animal = Detection::Animal, motion = Detection::Motion, vehicle = Detection::Vehicle;
        Follow f;
        QCOMPARE(f.at(0), -1);
        f.see({1, motion}, 1000);
        QCOMPARE(f.at(1000), 1);
        f.see({2, animal | motion}, 2000);
        QCOMPARE(f.at(2000), 1); // not yet
        QCOMPARE(f.at(5000), 2);
        f.see({3, animal}, 6000);
        QCOMPARE(f.at(12000), 2); // no better than what is there
        f.see({1, person}, 12500);
        QCOMPARE(f.at(12500), 1);
        f.see({4, vehicle}, 13000);
        QCOMPARE(f.at(20000), 1);
        f.see({1, 0}, 21000); // recognition comes and goes
        QCOMPARE(f.at(24000), 1);
        f.see({1, person}, 25000);
        QCOMPARE(f.at(30000), 1);
        f.see({1, 0}, 31000);
        QCOMPARE(f.at(36000), 1);
        QCOMPARE(f.at(37500), 4); // the vehicle is still there
        f.see({2, 0}, 38000);
        f.see({3, 0}, 38000);
        f.see({4, 0}, 38000);
        QCOMPARE(f.at(43900), 4);
        QCOMPARE(f.at(60000), 4); // lingers
        QCOMPARE(f.at(64000), -1);
        // Whoever rings comes at once, and beats a choice made by hand; nothing else does.
        f.pin(2, 70000);
        f.see({1, person}, 71000);
        QCOMPARE(f.at(75000), 2);
        f.see({5, Detection::Visitor | person}, 75500);
        QCOMPARE(f.at(75500), 5);
        // An end that never came doesn't hold the picture for good.
        f.reset();
        f.see({1, person}, 100000);
        QCOMPARE(f.at(100000), 1);
        QCOMPARE(f.at(270000), 1);
        f.at(281000);
        QCOMPARE(f.at(302000), -1);
        f.setMotion(false);
        f.see({2, motion}, 310000);
        QCOMPARE(f.at(310000), -1);
        f.see({2, motion | animal}, 311000);
        QCOMPARE(f.at(311000), 2);
    }
    void camerasSayWhatTheyRecognise()
    {
        const auto undo = qScopeGuard([] { NvrHttp::standIn = {}; });
        NvrHttp::standIn = [](const QString &, const QJsonObject &) -> QJsonObject {
            const QJsonObject yes{{"permit", 6}, {"ver", 1}}, no{{"permit", 0}, {"ver", 0}};
            const QJsonArray all{QJsonObject{{"supportAiPeople", yes}, {"supportAiDogCat", yes}, {"supportAiVehicle", no}}, QJsonObject{{"supportAi", no}, {"supportAiPeople", no}}, QJsonObject()};
            return {{"code", 0}, {"value", QJsonObject{{"Ability", QJsonObject{{"abilityChn", all}}}}}};
        };
        QCOMPARE(NvrHttp({}, {}).recognises(), (QHash<int, int>{{0, Detection::Person | Detection::Animal}, {1, 0}}));
    }
    void headerRejectsHostileLengths()
    {
        bc::Header h;
        QByteArray f = bc::frame(1, 2, "ab", "cd");
        QCOMPARE(int(bc::parseHeader(f, h)), int(bc::Parse::Ok));
        QCOMPARE(h.bodyLength, 4u);
        QCOMPARE(h.payloadOffset, 2u);
        for (int n = 0; n < 24; ++n)
            QCOMPARE(int(bc::parseHeader(f.left(n), h)), int(bc::Parse::NeedMore));
        QByteArray big = f; qToLittleEndian<quint32>(0xffffffff, big.data() + 8);
        QCOMPARE(int(bc::parseHeader(big, h)), int(bc::Parse::Invalid));
        QByteArray off = f; qToLittleEndian<quint32>(5, off.data() + 20);
        QCOMPARE(int(bc::parseHeader(off, h)), int(bc::Parse::Invalid));
    }
    void framesSurviveAnySplit()
    {
        const QByteArray s = "junk" + videoFrame(true, 0xfffffff0u, "KEYFRAME!") + videoFrame(false, 0x0000c340u, "p");
        for (int step : {1, 3, 7, 64, 4096}) {
            QList<MediaFrame> got;
            MediaParser p([&](MediaFrame &&f) { got << f; });
            for (qsizetype i = 0; i < s.size(); i += step)
                p.feed(s.mid(i, step));
            QCOMPARE(got.size(), 2);
            QCOMPARE(got[0].data, QByteArray("KEYFRAME!"));
            QVERIFY(got[0].key);
            QCOMPARE(got[1].us, qint64(0xc350)); // the clock wrapped between the two
        }
    }
    void garbageNeverCrashes()
    {
        QRandomGenerator rng(42);
        const QList<QByteArray> marks{"00dc", "01dc", "05wb", "1001", "01wb"};
        for (int i = 0; i < 3000; ++i) {
            QByteArray d;
            for (int j = 0; j < 20; ++j) {
                d += marks[rng.bounded(marks.size())];
                for (int k = rng.bounded(40); k > 0; --k) d += char(rng.bounded(256));
            }
            MediaParser p([](MediaFrame &&) {});
            for (qsizetype at = 0; at < d.size(); at += 13) p.feed(d.mid(at, 13));
            bc::Header h;
            bc::parseHeader(d, h);
        }
    }
    void readsDetections()
    {
        const QByteArray t = "<year>2025</year><month>3</month><day>9</day><hour>14</hour><minute>5</minute>";
        bool done = false;
        const auto list = recordings::parseDetections("<?xml version=\"1.0\"?><body><alarmVideoInfo><bFinished>0</bFinished><alarmVideoList>"
            "<alarmVideo><fileName>x</fileName><startTime>" + t + "<second>39</second></startTime><endTime>" + t
            + "<second>49</second></endTime><alarmType>md, people</alarmType></alarmVideo></alarmVideoList></alarmVideoInfo></body>", &done);
        QVERIFY(!done);
        QCOMPARE(list.size(), 1);
        QCOMPARE(list[0].kinds, int(Detection::Motion | Detection::Person));
        QCOMPARE(list[0].start, QDateTime(QDate(2025, 3, 9), QTime(14, 5, 39)));
    }

    void tellsHowMuchItTakes()
    {
        const auto n = health::now();
        QVERIFY(n.memory > 1'000'000 && n.memory < 10'000'000'000 && n.files > 0);
#ifndef Q_OS_WIN
        QVERIFY(n.swapped >= 0 && n.kernel > 1'000'000);
        std::vector<std::unique_ptr<QFile>> files;
        for (int i = 0; i < 10; ++i) {
            files.push_back(std::make_unique<QFile>("/dev/null"));
            QVERIFY(files.back()->open(QIODevice::ReadOnly));
        }
        QCOMPARE(health::now().files, n.files + 10);
#endif
        QVERIFY(QRegularExpression("^\\d+ MB, .*\\d+ open files$").match(health::line()).hasMatch());
    }

    void clocksAreComparedAsShown()
    {
        const QDate day(2026, 3, 8); // summer time begins in New York: 2:30 doesn't exist there
        const auto at = [&](int h, int m, int s) { return QDateTime(day, QTime(h, m, s)); };
        QCOMPARE(secondsAhead(day, QTime(1, 0, 2), at(1, 0, 0), at(1, 0, 4)), 0); // while waiting for the answer
        QCOMPARE(secondsAhead(day, QTime(1, 0, 45), at(1, 0, 0), at(1, 0, 4)), 41);
        QCOMPARE(secondsAhead(day, QTime(0, 59, 0), at(1, 0, 0), at(1, 0, 4)), -60);
        QCOMPARE(secondsAhead(day, QTime(2, 30, 0), at(1, 30, 0), at(1, 30, 0)), 3600);
        QCOMPARE(secondsAhead(day.addDays(-1), QTime(23, 59, 50), at(0, 0, 10), at(0, 0, 10)), -20);
        QCOMPARE(secondsAhead(QDate(), QTime(), at(1, 0, 0), at(1, 0, 0)), 0); // it didn't say
        // From a device in another time zone the times are off by hours, though both clocks are right.
        const QDateTime now(day, QTime(18, 0), QTimeZone::UTC), there = now.toOffsetFromUtc(-5 * 3600);
        const QDateTime here = now.toLocalTime();
        QCOMPARE(secondsAhead(there.date(), there.time(), here, here), qint64(-5 * 3600 - here.offsetFromUtc()));
    }
};
QTEST_GUILESS_MAIN(TestCore)
#include "test_core.moc"
