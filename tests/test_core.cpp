#include "DeviceSettings.h"
#include "StreamClock.h"
#include "Movie.h"
#include "Boxes.h"
#include "Ptz.h"
#include "Talk.h"
#include "BcSession.h"
#include "BcCodec.h"
#include "MediaParser.h"
#include "Recordings.h"
#include <QRandomGenerator>
#include <QtEndian>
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

class TestCore : public QObject
{
    Q_OBJECT
    // A recorder that answers from recorded replies and keeps what it is told.
    struct StandIn {
        QJsonObject replies;
        QList<std::pair<QString, QJsonObject>> sent;
        bool deaf = false; // says yes and changes nothing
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
        NvrHttp::readOnly = true;
        const auto back = qScopeGuard([] { NvrHttp::readOnly = false; });
        QVERIFY_THROWS_EXCEPTION(bc::Error, ptz::move(h, 1, "Left", 0));
    }
    // FFmpeg must hear in the packets what went in.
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
        QCOMPARE(device::save(http, *g, {{"osdChannel.enable", 0}}), QStringList{"Write the name on the picture"});
        NvrHttp::readOnly = true;
        const auto sent = nvr.sent.size();
        QVERIFY_THROWS_EXCEPTION(bc::Error, device::save(http, *g, {{"osdChannel.enable", 0}}));
        NvrHttp::readOnly = false;
        QCOMPARE(nvr.sent.size(), sent);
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
};
QTEST_GUILESS_MAIN(TestCore)
#include "test_core.moc"
