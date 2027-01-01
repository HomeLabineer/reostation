// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Answers like a recorder and plays made-up footage, so ReoStation can be shown and tested without anyone's
// cameras. Nothing here talks to a real device. Type `help` while it runs.
#include "BcCodec.h"
#include "Footage.h"
#include "Stamp.h"

#include <QCommandLineParser>
#include <QGuiApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QHostAddress>
#include <QJsonDocument>
#include <QMap>
#include <QProcess>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSocketNotifier>
#include <QSslCertificate>
#include <QSslKey>
#include <QSslServer>
#include <QSslSocket>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTextStream>
#include <QTimer>
#include <QUrlQuery>
#include <cstdio>
#include <algorithm>
#include <functional>
#include <map>
#include <utility>
#include <unistd.h>

static void say(const QString &s)
{
    QTextStream(stdout) << s << Qt::endl;
}

static QByteArray tag(const QByteArray &xml, const char *name, qsizetype from = 0)
{
    const QByteArray open = QByteArray("<") + name + '>';
    const auto a = xml.indexOf(open, from);
    const auto b = a < 0 ? -1 : xml.indexOf(QByteArray("</") + name + '>', a);
    return b < 0 ? QByteArray() : xml.mid(a + open.size(), b - a - open.size());
}

static const QByteArray kXml = "<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n";

// What the live cameras show. All of them count the same pictures, so an event is at the same moment on each.
class Stage : public QObject
{
    Q_OBJECT
public:
    explicit Stage(Footage &f) : m(f), m_stamp(f.fps)
    {
        m_began = QDateTime::currentDateTime();
        m_clock.start();
    }
    int linger = 0; // seconds that a scene goes on after its end
    bool ptz = false;
    int searches = 0; // opened and not closed again
    int sirens = 0;   // sounded so far
    int restarts = 0; // of single cameras
    bool hub = false; // passes restarts on to its cameras
    QString uid = QStringLiteral("DEMO");
    int said = 0;     // messages played at the door
    bool old = false; // firmware that only knows the weak encryption
    int wrong = 0;    // sign-ins with a wrong password
    int ahead = 0;    // seconds its clock is wrong
    int clocks = 0;   // times someone asked for it
    struct Count {
        int now = 0, most = 0, all = 0;
        void add(QTcpSocket *s)
        {
            ++all;
            most = qMax(most, ++now);
            QObject::connect(s, &QTcpSocket::disconnected, s, [this] { --now; });
        }
    } viewers, rtsp; // connections
    QSet<QString> broken; // ways that show no live video: native, rtsp
    int signIns = 0, streams = 0; // on the native protocol: so far, and live ones running now
    int held = 0;     // times a native viewer didn't take its live video fast enough
    bool handles = true; // several live streams go side by side on one connection; if not, only the newest does
    bool oneStream = false; // a connection with a live stream gets no other
    QSet<int> mute;   // cameras that show nothing live, without a word about it. Native protocol only
    bool gone = false; // as without a network: nothing comes or goes, but nobody is told
    QSet<int> offline;
    QSet<int> noTalk; // cameras without a loudspeaker
    QSet<int> full; // no place left to play recordings of these cameras
    QSet<QString> refuses; // settings it says no to, as "SetImage 2" for the second camera
    QString cut; // the same, once: it does as told, but the line breaks before it can say so
    QStringList written; // settings that were changed, in order
    int played = 0; // recordings asked for
    QString password = QStringLiteral("demo");
    std::function<bool(const QString &line)> order; // what can be typed, also as a web command
    std::function<void()> openWeb;
    std::function<Labels(int cam)> labels; // what the camera is set to write into its picture

    void setClock(const QDateTime &t) { m_began = t.addMSecs(-m_clock.elapsed()); } // what live pictures say
    qint64 now() const { return m_clock.elapsed() * m.fps / 1000; }
    void setTime(const QString &t) { m_times.append({nextGroup(), t}); }
    bool play(const QString &scene)
    {
        const auto s = m.scenes.constFind(scene);
        if (s == m.scenes.constEnd())
            return false;
        const qint64 at = nextGroup();
        m_times.append({at, s->time});
        m_plays.append({at, scene});
        const auto in = [&](double seconds) { return int((at - now()) * 1000 / m.fps + seconds * 1000); };
        if (s->ring >= 0)
            QTimer::singleShot(in(s->ring), this, [this] { ring(); });
        for (int ch = 0; ch < m.cams.size(); ++ch) { // the doorbell says who it sees
            const auto t = m.cams[ch].scenes.constFind(scene);
            if (t == m.cams[ch].scenes.constEnd() || t->seen.isEmpty())
                continue;
            const auto frames = t->seen.keys();
            const int first = *std::min_element(frames.begin(), frames.end());
            static const char *const names[] = {"", "people", "vehicle", "dog_cat"};
            const QByteArray what = names[t->seen[first].first().kind];
            QTimer::singleShot(in(double(first) / m.fps), this, [this, ch, what] { emit event(ch, "MD", what); });
            QTimer::singleShot(in(double(s->frames) / m.fps), this, [this, ch] { emit event(ch, "none", "none"); });
        }
        return true;
    }
    void ring()
    {
        emit event(0, "MD,visitor", "people");
        QTimer::singleShot(2000, this, [this] { emit event(0, "MD", "people"); });
    }

    struct Shown {
        const Take *take;
        int frame;
        QString time;
    };
    Shown at(int cam, qint64 g) const
    {
        const Cam &c = m.cams[cam];
        QString time = QStringLiteral("day");
        for (const auto &t : m_times)
            if (t.first <= g)
                time = t.second;
        for (auto p = m_plays.crbegin(); p != m_plays.crend(); ++p)
            if (p->first <= g) {
                const auto t = c.scenes.constFind(p->second);
                // Whole groups only: the next thing has to begin with a key frame.
                const int whole = t == c.scenes.constEnd() ? 0 : t->frames / Footage::kGroup * Footage::kGroup;
                if (g - p->first < whole)
                    return {&*t, int(g - p->first), time};
                if (whole && g - p->first < whole + qint64(linger) * m.fps) // whoever is there stays, and does the last bit again
                    return {&*t, whole - Footage::kGroup + int((g - p->first) % Footage::kGroup), time};
                break;
            }
        const Take &t = *c.live.constFind(time);
        return {&t, int(g % t.frames), time};
    }

    // A live picture with the camera's own name and time in it.
    QByteArray picture(int cam, int stream, qint64 g)
    {
        const qint64 group = g / Footage::kGroup;
        const auto what = [&](qint64 n) {
            const Shown s = at(cam, n * Footage::kGroup);
            return Stamp::Group{s.take->track[stream].get(), s.frame, m_began.addMSecs(n * Footage::kGroup * 1000 / m.fps), labels(cam)};
        };
        return m_stamp.get(cam, stream, group, what(group), what(group + 1)).at(g % Footage::kGroup);
    }

signals:
    void stick(int camera); // its live streams show nothing any more, until someone asks for them again
    void back();            // from being gone
    void event(int channel, const QByteArray &status, const QByteArray &ai, const QByteArray &smart = {});

private:
    qint64 nextGroup() const { return (now() / Footage::kGroup + 1) * Footage::kGroup; }
    Footage &m;
    Stamp m_stamp;
    QDateTime m_began;
    QElapsedTimer m_clock;
    QList<std::pair<qint64, QString>> m_times, m_plays;
};

// One viewer on the native protocol.
class Viewer : public QObject
{
    Q_OBJECT
public:
    Viewer(QTcpSocket *s, Footage &f, Stage &stage, const QString &user, const QString &password, bool single)
        : QObject(s), m_socket(s), m(f), m_stage(stage), m_user(user), m_password(password), m_single(single)
    {
        connect(s, &QTcpSocket::readyRead, this, &Viewer::read);
        connect(s, &QTcpSocket::bytesWritten, this, &Viewer::pump);
        connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
        connect(&stage, &Stage::event, this, [this](int ch, const QByteArray &status, const QByteArray &ai, const QByteArray &smart) {
            if (m_listening)
                reply(33, m_listening, 200, kXml + "<body>\n<AlarmEventList version=\"1.1\">\n<AlarmEvent version=\"1.1\">\n<channelId>" + QByteArray::number(ch)
                      + "</channelId>\n<status>" + status + "</status>\n<AItype>" + ai + "</AItype>\n"
                      + (smart.isEmpty() ? QByteArray() : "<smartAiTypeList>\n<smartAiType>\n<type>" + smart + "</type>\n<index>1</index>\n</smartAiType>\n</smartAiTypeList>\n") + "</AlarmEvent>\n</AlarmEventList>\n</body>\n");
        });
        connect(&stage, &Stage::back, this, &Viewer::read);
        connect(&stage, &Stage::stick, this, [this](int cam) {
            for (auto &[handle, p] : m_playing)
                p.stuck |= p.live && p.cam == cam && p.stream == 1;
        });
        m_tick.setInterval(1000 / m.fps / 2);
        connect(&m_tick, &QTimer::timeout, this, &Viewer::pump);
    }
    ~Viewer() override
    {
        m_playing.clear();
        tally();
    }

private:
    struct Playing {
        quint32 command = 0, id = 0;
        int cam = 0, stream = 0;
        bool live = false;
        qint64 next = 0;     // live: which picture; recorded: how many were sent
        int part = 0, frame = 0; // recorded: where in the recordings
        QDateTime end;
        int sent = 0; // messages
        bool stuck = false;
    };

    void read()
    {
        if (m_stage.gone)
            return;
        m_in += m_socket->readAll();
        bc::Header h;
        for (;;) {
            const auto p = bc::parseHeader(m_in, h);
            if (p == bc::Parse::Invalid)
                return m_socket->abort();
            if (p != bc::Parse::Ok || m_in.size() < qsizetype(h.size) + h.bodyLength)
                return;
            const QByteArray body = m_in.mid(h.size, h.bodyLength);
            m_in.remove(0, h.size + h.bodyLength);
            handle(h, body);
        }
    }

    void reply(quint32 command, quint32 id, quint16 status, const QByteArray &xml, const QByteArray &ext = {})
    {
        const auto enc = [&](const QByteArray &d) { return d.isEmpty() ? d : m_key.isEmpty() ? bc::xorCrypt(d, quint8(id)) : bc::aesCrypt(d, m_key, true); };
        QByteArray f = bc::frame(command, id, enc(ext), enc(xml));
        f[16] = char(status & 0xff);
        f[17] = char(status >> 8);
        m_socket->write(f);
    }

    void media(Playing &p, const QByteArray &data)
    {
        static const QByteArray ext = kXml + "<Extension version=\"1.1\">\n<binaryData>1</binaryData>\n</Extension>\n";
        constexpr qsizetype most = 40'000;
        for (qsizetype at = 0; at < data.size(); at += most) { // what goes on from the message before has no extension, and now and then others don't
            const bool bare = at || (p.live && p.sent % 3 == 2);
            QByteArray f = bc::frame(p.command, p.id, bare ? QByteArray() : bc::aesCrypt(ext, m_key, true), data.mid(at, most));
            f[16] = char(200);
            m_socket->write(f);
            ++p.sent;
        }
    }

    void tally()
    {
        const int now = int(std::ranges::count_if(m_playing, [](const auto &i) { return i.second.live; }));
        m_stage.streams += now - std::exchange(m_tallied, now);
    }

    void handle(const bc::Header &h, const QByteArray &body)
    {
        const quint32 id = h.messageId, cmd = h.command;
        if (cmd == 1 && h.size == 20) {
            m_nonce = QString::number(QRandomGenerator::global()->generate64(), 16);
            if (m_stage.old) { // the short header says which encryption it offers
                QByteArray f = bc::legacyHello(id);
                f[16] = char(0x01);
                f[17] = char(0xdd);
                m_socket->write(f);
                return;
            }
            return reply(1, id, 200, kXml + "<body>\n<Encryption version=\"1.1\">\n<type>md5</type>\n<nonce>" + m_nonce.toLatin1() + "</nonce>\n</Encryption>\n</body>\n");
        }
        if (cmd == 1) {
            const QByteArray xml = bc::xorCrypt(body, quint8(id));
            const bool ok = !m_nonce.isEmpty() && tag(xml, "userName") == bc::hashString(m_user + m_nonce).toLatin1()
                && tag(xml, "password") == bc::hashString(m_stage.password + m_nonce).toLatin1();
            m_stage.wrong += !ok;
            if (!ok)
                return reply(1, id, 401, {});
            reply(1, id, 200, kXml + "<body>\n<DeviceInfo version=\"1.1\">\n<channelNum>" + QByteArray::number(m.cams.size()) + "</channelNum>\n</DeviceInfo>\n</body>\n");
            m_key = bc::hashString(m_nonce + u'-' + m_stage.password).left(16).toLatin1();
            ++m_stage.signIns;
            return;
        }
        if (m_key.isEmpty())
            return m_socket->abort();
        const QByteArray ext = h.payloadOffset ? bc::aesCrypt(body.left(h.payloadOffset), m_key, false) : QByteArray();
        if (cmd == 202) // someone is talking; there is no one to hear it
            return;
        const QByteArray xml = bc::aesCrypt(body.mid(h.payloadOffset), m_key, false);
        const int ch = (ext.contains("<channelId>") ? tag(ext, "channelId") : tag(xml, "channelId")).toInt();
        const bool known = ch >= 0 && ch < m.cams.size();
        switch (cmd) {
        case 3:
        case 143:
            return known ? begin(cmd, id, ch, xml) : reply(cmd, id, 400, {});
        case 144:
            m_playing.erase(kRecorded);
            return reply(cmd, id, 200, {});
        case 4: {
            const QByteArray handle = tag(xml, "handle"); // without one, all of them
            std::map<int, Playing> over;
            for (auto i = m_playing.begin(); i != m_playing.end();)
                if (const auto it = i++; it->second.live && (handle.isEmpty() || !m_stage.handles || it->first == handle.toInt()))
                    over.insert(m_playing.extract(it));
            tally();
            reply(cmd, id, 200, {});
            for (auto &[key, p] : over) // was on its way
                media(p, packFrame(QByteArray(200, 'x'), false, 0, 0, nullptr));
            return;
        }
        case 10:
            if (m_stage.noTalk.contains(ch))
                return reply(cmd, id, 400, {});
            return reply(cmd, id, 200, kXml + "<body>\n<TalkAbility version=\"1.1\">\n<duplexList>\n<duplex>FDX</duplex>\n</duplexList>\n<audioStreamModeList>\n"
                         "<audioStreamMode>followVideoStream</audioStreamMode>\n</audioStreamModeList>\n<audioConfigList>\n<audioConfig>\n<audioType>adpcm</audioType>\n"
                         "<sampleRate>16000</sampleRate>\n<samplePrecision>16</samplePrecision>\n<lengthPerEncoder>1024</lengthPerEncoder>\n<soundTrack>mono</soundTrack>\n"
                         "</audioConfig>\n</audioConfigList>\n</TalkAbility>\n</body>\n");
        case 31:
            m_listening = id;
            return reply(cmd, id, 200, {});
        case 36:
            if (xml.contains("<HttpsPort") && tag(xml, "enable") == "1")
                m_stage.openWeb();
            return reply(cmd, id, 200, {});
        case 122: {
            if (m_single)
                return reply(cmd, id, 400, {});
            const int cpu = 18 + int(QRandomGenerator::global()->bounded(9));
            return reply(cmd, id, 200, kXml + "<body>\n<SystemLoad version=\"1.1\">\n<cpuUseRate>" + QByteArray::number(cpu) + "</cpuUseRate>\n<netDataRate>"
                         + QByteArray::number(26'000'000 + QRandomGenerator::global()->bounded(4'000'000)) + "</netDataRate>\n</SystemLoad>\n</body>\n");
        }
        case 23:
            ++m_stage.restarts;
            say(ext.contains("<channelId>") ? QStringLiteral("Asked to restart camera %1").arg(ch + 1) : QStringLiteral("Asked to restart"));
            return reply(cmd, id, 200, {});
        case 80:
            return reply(cmd, id, 200, kXml + "<body>\n<VersionInfo version=\"1.1\">\n<type>" + (m_single ? "Demo Camera" : "RLN-Demo") + "</type>\n</VersionInfo>\n</body>\n");
        case 114:
            return reply(cmd, id, 200, kXml + "<body>\n<Uid version=\"1.1\">\n<uid>" + m_stage.uid.toLatin1() + "</uid>\n</Uid>\n</body>\n");
        case 199: {
            QByteArray items;
            for (qsizetype i = 0; i < m.cams.size(); ++i)
                items += "<item>\n<chnID>" + QByteArray::number(i) + "</chnID>\n<noAudio>0</noAudio>\n" + (m_stage.hub ? "<reboot>1</reboot>\n" : "") + "</item>\n";
            return reply(cmd, id, 200, kXml + "<body>\n<Support version=\"1.1\">\n<reboot>1</reboot>\n" + items + "</Support>\n</body>\n");
        }
        case 272:
            m_stage.searches += known;
            m_from = time(xml, "startTime");
            m_to = time(xml, "endTime");
            return reply(cmd, id, known ? 200 : 400, kXml + "<body>\n<findAlarmVideo version=\"1.1\">\n<fileHandle>1</fileHandle>\n</findAlarmVideo>\n</body>\n");
        case 274:
            --m_stage.searches;
            return reply(cmd, id, 200, {});
        case 273:
            return known ? reply(cmd, id, 200, found(m.cams[ch])) : reply(cmd, id, 400, {});
        default: // 11, 93, 201, 274 and whatever else only wants a yes
            return reply(cmd, id, 200, {});
        }
    }

    static QDateTime time(const QByteArray &xml, const char *name)
    {
        const QByteArray t = tag(xml, name);
        return QDateTime(QDate(tag(t, "year").toInt(), tag(t, "month").toInt(), tag(t, "day").toInt()),
                         QTime(tag(t, "hour").toInt(), tag(t, "minute").toInt(), tag(t, "second").toInt()));
    }
    static QByteArray timeXml(const char *name, const QDateTime &t)
    {
        return QByteArray("<") + name + t.toString(QStringLiteral("'>\n<year>'yyyy'</year>\n<month>'M'</month>\n<day>'d'</day>\n<hour>'H'</hour>\n<minute>'m'</minute>\n<second>'s'</second>\n</'")).toLatin1() + name + ">\n";
    }

    QByteArray found(const Cam &c) const
    {
        QByteArray list;
        for (const Found &f : c.found)
            if (f.end >= m_from && f.start <= m_to)
                list += "<alarmVideo>\n" + timeXml("startTime", f.start) + timeXml("endTime", f.end) + "<alarmType>" + f.types.toLatin1() + "</alarmType>\n</alarmVideo>\n";
        return kXml + "<body>\n<alarmVideoInfo version=\"1.1\">\n<bFinished>1</bFinished>\n<alarmVideoList>\n" + list + "</alarmVideoList>\n</alarmVideoInfo>\n</body>\n";
    }

    void begin(quint32 cmd, quint32 id, int ch, const QByteArray &xml)
    {
        const QByteArray kind = tag(xml, "streamType");
        if (cmd == 3 && m_stage.broken.contains(QStringLiteral("native")))
            return reply(cmd, id, 400, {});
        if (kind == "externStream" || kind == "mobileStream") { // the second lens
            if (!m_stage.ptz || ch != m.cams.size() - 1)
                return reply(cmd, id, 400, {});
            ch = 0;
        }
        if (cmd == 3 && m_stage.oneStream && std::ranges::any_of(m_playing, [](const auto &i) { return i.second.live; }))
            return reply(cmd, id, 400, {});
        auto p = std::make_unique<Playing>();
        p->command = cmd;
        p->id = id;
        p->cam = ch;
        p->live = cmd == 3;
        p->stream = kind == "subStream" || kind == "mobileStream";
        if (p->live) {
            p->next = m_stage.now() / Footage::kGroup * Footage::kGroup;
        } else {
            const QDateTime from = time(xml, "startTime");
            p->end = time(xml, "endTime");
            ++m_stage.played;
            const auto &all = m.cams[ch].recordings;
            while (p->part < all.size() && all[p->part].start.addMSecs(qint64(all[p->part].take.frames) * 1000 / m.fps) <= from)
                ++p->part;
            if (p->part == all.size() || all[p->part].start > p->end)
                return reply(cmd, id, 400, {});
            if (m_stage.full.contains(ch))
                return reply(cmd, id, 400, {});
            p->frame = int(qMax<qint64>(0, all[p->part].start.secsTo(from)) * m.fps) / Footage::kGroup * Footage::kGroup;
        }
        // A new stream silently takes the place of the one with the same handle.
        Playing &now = m_playing[cmd == 143 ? kRecorded : m_stage.handles ? tag(xml, "handle").toInt() : 0] = std::move(*p);
        tally();
        reply(cmd, id, 200, {});
        QByteArray head = "1002";
        const QSize size = m.cams[ch].size[now.stream];
        const quint32 rest[] = {32, quint32(size.width()), quint32(size.height()), quint32(m.fps) << 8, 0, 0, 0};
        head.append(reinterpret_cast<const char *>(rest), sizeof rest);
        media(now, head);
        if (now.live)
            m_tick.start();
        pump();
    }

    void pump()
    {
        for (bool more = !m_stage.gone; more;) { // a picture of each in turn
            more = false;
            for (auto i = m_playing.begin(); i != m_playing.end();) {
                if (m_socket->bytesToWrite() >= 1'500'000) {
                    m_stage.held += i->second.live;
                    return;
                }
                const auto it = i++;
                const Step s = step(it->second);
                more |= s == Step::Sent;
                if (s == Step::Over)
                    m_playing.erase(it);
            }
        }
    }

    enum class Step { Sent, Waiting, Over };
    Step step(Playing &p)
    {
        const Cam &c = m.cams[p.cam];
        const Take *take;
        int frame;
        QString daytime;
        QDateTime when;
        if (p.live) {
            if (p.next > m_stage.now())
                return Step::Waiting;
            if (p.stuck || m_stage.mute.contains(p.cam)) {
                p.next = m_stage.now() / Footage::kGroup * Footage::kGroup + Footage::kGroup; // goes on with a whole one
                return Step::Waiting;
            }
            const auto s = m_stage.at(p.cam, p.next);
            take = s.take;
            frame = s.frame;
            daytime = s.time;
            when = QDateTime::currentDateTime().addSecs(m_stage.ahead);
        } else {
            if (p.part < c.recordings.size() && p.frame >= c.recordings[p.part].take.frames) {
                ++p.part;
                p.frame = 0;
            }
            if (p.part < c.recordings.size())
                when = c.recordings[p.part].start.addMSecs(qint64(p.frame) * 1000 / m.fps);
            if (!when.isValid() || when >= p.end) {
                reply(p.command, p.id, 200, {}); // nothing more to come
                return Step::Over;
            }
            take = &c.recordings[p.part].take;
            frame = p.frame++;
            daytime = c.recordings[p.part].time;
        }
        const Track &t = *take->track[p.stream];
        const auto &pic = t.pictures[frame];
        const QList<Seen> none, seen = take->seen.value(frame);
        // Only Clear carries boxes, and only now and then, like the cameras do it.
        const bool tell = p.stream == 0 && frame % 2 == 0;
        const QByteArray data = p.live ? m_stage.picture(p.cam, p.stream, p.next) : t.data.sliced(pic.at, pic.size).toByteArray();
        media(p, packFrame(data, pic.key, quint32(p.next * 1'000'000 / m.fps), quint32(when.toSecsSinceEpoch()), tell ? (seen.isEmpty() ? &none : &seen) : nullptr));
        ++p.next;
        // Sound comes in its own pieces, 15.625 a second.
        const auto piece = [&](qint64 picture) { return picture * 16000 / 1024 / m.fps; };
        if (const auto &sound = c.sound.value(daytime); !sound.isEmpty())
            for (qint64 s = piece(p.next - 1); s < piece(p.next); ++s)
                media(p, packSound(sound[s % sound.size()]));
        return Step::Sent;
    }

    static constexpr int kRecorded = -1;
    QTcpSocket *m_socket;
    Footage &m;
    Stage &m_stage;
    QString m_user, m_password, m_nonce;
    bool m_single;
    QByteArray m_in, m_key;
    quint32 m_listening = 0;
    QDateTime m_from, m_to;
    std::map<int, Playing> m_playing; // by handle
    int m_tallied = 0;
    QTimer m_tick;
};

// One viewer of live video over RTSP, inside the same connection. No password: it is only made-up footage.
class Rtsp : public QObject
{
    Q_OBJECT
public:
    Rtsp(QTcpSocket *s, Footage &f, Stage &stage) : QObject(s), m_socket(s), m(f), m_stage(stage)
    {
        connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
        connect(s, &QTcpSocket::readyRead, this, &Rtsp::read);
        connect(&stage, &Stage::back, this, &Rtsp::read);
        m_tick.setInterval(1000 / m.fps / 2);
        connect(&m_tick, &QTimer::timeout, this, &Rtsp::pump);
    }

private:
    void read()
    {
        if (m_stage.gone)
            return;
        m_in += m_socket->readAll();
        for (;;) {
            if (m_in.startsWith('$')) { // the viewer's reports; nobody reads them
                const qsizetype n = m_in.size() < 4 ? -1 : 4 + (quint8(m_in[2]) << 8 | quint8(m_in[3]));
                if (n < 0 || m_in.size() < n)
                    return;
                m_in.remove(0, n);
                continue;
            }
            const auto end = m_in.indexOf("\r\n\r\n");
            if (end < 0)
                return;
            const QString q = QString::fromUtf8(m_in.left(end));
            m_in.remove(0, end + 4);
            answer(q);
        }
    }

    void answer(const QString &q)
    {
        static const QRegularExpression first(QStringLiteral("^(\\w+) (\\S+)")), seq(QStringLiteral("CSeq: *(\\d+)"), QRegularExpression::CaseInsensitiveOption),
            path(QStringLiteral("/Preview_(\\d+)_(main|sub|autotrack)")), ways(QStringLiteral("interleaved=(\\d+)-(\\d+)"));
        const auto f = first.match(q);
        const QString verb = f.captured(1), url = f.captured(2);
        const auto say = [&](const char *status, const QByteArray &headers = {}, const QByteArray &body = {}) {
            m_socket->write(QByteArray("RTSP/1.0 ") + status + "\r\nCSeq: " + seq.match(q).captured(1).toLatin1() + "\r\nSession: 1\r\n" + headers
                            + (body.isEmpty() ? QByteArray() : "Content-Length: " + QByteArray::number(body.size()) + "\r\n") + "\r\n" + body);
        };
        if (const auto p = path.match(url); p.hasMatch()) {
            m_cam = p.captured(1).toInt() - 1;
            m_stream = p.captured(2) != u"main";
            if (p.captured(2) == u"autotrack")
                m_cam = m_stage.ptz && m_cam == m.cams.size() - 1 ? 0 : -1;
        }
        if (m_cam < 0 || m_cam >= m.cams.size())
            return say(verb == u"OPTIONS" ? "200 OK" : "404 Not Found");
        if (verb == u"OPTIONS")
            return say("200 OK", "Public: OPTIONS, DESCRIBE, SETUP, PLAY, TEARDOWN, GET_PARAMETER\r\n");
        if (verb == u"DESCRIBE") {
            const QByteArray first = m_stage.picture(m_cam, m_stream, m_stage.now() / Footage::kGroup * Footage::kGroup);
            QList<QByteArray> sets;
            for (const auto &n : units(first))
                if ((n[0] & 31) == 7 || (n[0] & 31) == 8)
                    sets << n.toByteArray().toBase64();
            return say("200 OK", "Content-Type: application/sdp\r\nContent-Base: " + url.toLatin1() + "/\r\n",
                       "v=0\r\no=- 0 0 IN IP4 127.0.0.1\r\ns=Demo\r\nt=0 0\r\nm=video 0 RTP/AVP 96\r\na=rtpmap:96 H264/90000\r\na=fmtp:96 packetization-mode=1;sprop-parameter-sets="
                           + sets.join(',') + "\r\na=control:track1\r\nm=audio 0 RTP/AVP 97\r\na=rtpmap:97 mpeg4-generic/16000/1\r\n"
                             "a=fmtp:97 streamtype=5;profile-level-id=1;mode=AAC-hbr;sizelength=13;indexlength=3;indexdeltalength=3;config=1408\r\na=control:track2\r\n");
        }
        if (verb == u"SETUP") {
            const auto w = ways.match(q);
            if (!w.hasMatch())
                return say("461 Unsupported Transport");
            (url.endsWith(u"track2") ? m_audio : m_video).way = w.captured(1).toInt();
            return say("200 OK", "Transport: RTP/AVP/TCP;unicast;interleaved=" + w.captured(1).toLatin1() + '-' + w.captured(2).toLatin1() + "\r\n");
        }
        if (verb == u"PLAY") {
            say("200 OK", "Range: npt=0.000-\r\n");
            m_next = m_stage.now() / Footage::kGroup * Footage::kGroup;
            m_first = m_next;
            m_tick.start();
            return pump();
        }
        if (verb == u"TEARDOWN") {
            m_tick.stop();
            say("200 OK");
            return m_socket->disconnectFromHost();
        }
        say("200 OK");
    }

    struct Way {
        int way = -1;
        quint16 count = 0;
    };

    // The parts of a picture, without the marks between them.
    static QList<QByteArrayView> units(QByteArrayView d)
    {
        QList<QByteArrayView> out;
        static const QByteArray mark("\0\0\1", 3);
        for (qsizetype at = d.indexOf(mark); at >= 0;) {
            const qsizetype next = d.indexOf(mark, at + 3);
            qsizetype end = next < 0 ? d.size() : next;
            while (end > at + 3 && next >= 0 && d[end - 1] == 0)
                --end;
            if (end > at + 3)
                out << d.sliced(at + 3, end - at - 3);
            at = next;
        }
        return out;
    }

    void packet(Way &w, int type, bool last, quint32 time, const QByteArray &data)
    {
        if (w.way < 0)
            return;
        QByteArray p;
        const auto be = [&](quint32 v, int bytes) {
            while (bytes--)
                p += char(v >> (8 * bytes));
        };
        p += '$';
        be(quint32(w.way), 1);
        be(quint32(12 + data.size()), 2);
        be(0x80, 1);
        be(quint32(type | (last ? 128 : 0)), 1);
        be(w.count++, 2);
        be(time, 4);
        be(quint32(type), 4);
        m_socket->write(p + data);
    }

    void pump()
    {
        for (; !m_stage.gone && m_next <= m_stage.now(); ++m_next) {
            if (m_socket->bytesToWrite() > 8'000'000)
                return m_socket->abort(); // it stopped listening
            const auto s = m_stage.at(m_cam, m_next);
            const QByteArray data = m_stage.picture(m_cam, m_stream, m_next);
            const quint32 time = quint32((m_next - m_first) * 90000 / m.fps);
            const auto all = units(data);
            for (qsizetype i = 0; i < all.size(); ++i) {
                const QByteArrayView n = all[i];
                const bool last = i + 1 == all.size();
                constexpr qsizetype most = 1400;
                if (n.size() <= most) {
                    packet(m_video, 96, last, time, n.toByteArray());
                    continue;
                }
                for (qsizetype at = 1; at < n.size(); at += most) { // in pieces
                    const bool end = at + most >= n.size();
                    QByteArray d;
                    d += char((n[0] & 0xe0) | 28);
                    d += char((n[0] & 31) | (at == 1 ? 0x80 : 0) | (end ? 0x40 : 0));
                    packet(m_video, 96, last && end, time, d + n.sliced(at, qMin(most, n.size() - at)).toByteArray());
                }
            }
            const auto piece = [&](qint64 picture) { return picture * 16000 / 1024 / m.fps; };
            if (const auto &sound = m.cams[m_cam].sound.value(s.time); !sound.isEmpty())
                for (qint64 k = piece(m_next); k < piece(m_next + 1); ++k) {
                    const QByteArray a = sound[k % sound.size()].mid(7); // without its own header
                    QByteArray d("\0\x10", 2);
                    d += char(a.size() >> 5);
                    d += char(a.size() << 3);
                    packet(m_audio, 97, true, quint32((k - piece(m_first)) * 1024), d + a);
                }
        }
    }

    QTcpSocket *m_socket;
    Footage &m;
    Stage &m_stage;
    QByteArray m_in;
    int m_cam = -1, m_stream = 1;
    qint64 m_next = 0, m_first = 0;
    Way m_video, m_audio;
    QTimer m_tick;
};

// The web API: sign-in, cameras, calendar and settings.
class Web : public QObject
{
    Q_OBJECT
public:
    Stage *stage = nullptr;
    Web(Footage &f, const QString &user, const QString &password, bool single, const QJsonObject &replies) : m(f), m_user(user), m_password(password), m_single(single), m_replies(replies) {}

    void serve(QTcpSocket *s)
    {
        auto in = std::make_shared<QByteArray>();
        connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
        connect(s, &QTcpSocket::readyRead, this, [=, this] {
            *in += s->readAll();
            for (;;) {
                const auto end = in->indexOf("\r\n\r\n");
                if (end < 0 || in->size() > 4'000'000)
                    return;
                static const QRegularExpression size(QStringLiteral("content-length: *(\\d+)"), QRegularExpression::CaseInsensitiveOption);
                const qsizetype n = size.match(QString::fromLatin1(in->left(end))).captured(1).toLongLong();
                if (in->size() < end + 4 + n)
                    return;
                const QByteArray target = in->left(in->indexOf("\r\n")).split(' ').value(1), body = in->mid(end + 4, n);
                in->remove(0, end + 4 + n);
                const QJsonObject q = QJsonDocument::fromJson(body).array().at(0).toObject();
                const QString token = QUrlQuery(QUrl(QString::fromLatin1(target))).queryItemValue(QStringLiteral("token"));
                QJsonObject a = answer(q["cmd"].toString(), q["param"].toObject(), token);
                if (a.contains("cut")) {
                    s->abort();
                    return;
                }
                a["cmd"] = q["cmd"];
                const QByteArray out = QJsonDocument(QJsonArray{a}).toJson(QJsonDocument::Compact);
                s->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " + QByteArray::number(out.size()) + "\r\n\r\n" + out);
            }
        });
    }

    Labels labels(int ch) const
    {
        const QJsonObject o = setting(QStringLiteral("GetOsd"), ch, QString()).value(u"value").toObject().value(u"Osd").toObject(), name = o["osdChannel"].toObject(), time = o["osdTime"].toObject();
        QList<QRectF> masks;
        const QJsonObject mask = setting(QStringLiteral("GetMask"), ch, QString()).value(u"value").toObject().value(u"Mask").toObject();
        if (mask["enable"].toInt())
            for (const QJsonValue a : mask["area"].toArray()) {
                const double w = a["screen"]["width"].toDouble(), h = a["screen"]["height"].toDouble();
                const QJsonValue b = a["block"];
                if (w > 0 && h > 0)
                    masks << QRectF(b["x"].toDouble() / w, b["y"].toDouble() / h, b["width"].toDouble() / w, b["height"].toDouble() / h);
            }
        return {name["enable"].toInt() != 0, time["enable"].toInt() != 0, name["pos"].toString(), time["pos"].toString(), name["name"].toString(), masks};
    }

private:
    static QJsonObject yes(const QJsonObject &value) { return {{"code", 0}, {"value", value}}; }
    static QJsonObject no(const char *why, int code) { return {{"code", 1}, {"error", QJsonObject{{"detail", QLatin1StringView(why)}, {"rspCode", code}}}}; }
    static QJsonObject time(const QDateTime &t)
    {
        return {{"year", t.date().year()}, {"mon", t.date().month()}, {"day", t.date().day()}, {"hour", t.time().hour()}, {"min", t.time().minute()}, {"sec", t.time().second()}};
    }
    static QDateTime time(const QJsonValue &o)
    {
        return QDateTime(QDate(o["year"].toInt(), o["mon"].toInt(), o["day"].toInt()), QTime(o["hour"].toInt(), o["min"].toInt(), o["sec"].toInt()));
    }

    QJsonObject answer(const QString &cmd, const QJsonObject &p, const QString &token)
    {
        if (cmd == u"Login") {
            const QJsonValue u = p["User"];
            if (u["userName"].toString() != m_user || (u["password"].toString() != stage->password && ++stage->wrong))
                return no("login failed", -7);
            m_tokens << QString::number(QRandomGenerator::global()->generate64(), 16);
            return yes({{"Token", QJsonObject{{"leaseTime", 3600}, {"name", m_tokens.last()}}}});
        }
        if (!m_tokens.contains(token))
            return no("please login first", -6);
        if (cmd == u"Logout") {
            m_tokens.removeAll(token);
            return yes({});
        }
        if (cmd == u"GetDevInfo")
            return yes({{"DevInfo", QJsonObject{{"model", m_single ? m.cams[0].model : QStringLiteral("Demo Recorder")}, {"name", m_single ? m.cams[0].name : QStringLiteral("Demo")}, {"type", m_single ? "IPC" : "NVR"}, {"firmVer", "v1.0.0"}, {"hardVer", "DEMO"}, {"channelNum", int(m.cams.size())}}}});
        if (cmd == u"GetTime") {
            ++stage->clocks;
            QJsonObject r = m_replies["GetTime"].toObject(), v = r["value"].toObject(), t = v["Time"].toObject();
            const QJsonObject now = time(QDateTime::currentDateTime().addSecs(stage->ahead));
            for (auto i = now.begin(); i != now.end(); ++i)
                t[i.key()] = *i;
            v["Time"] = t;
            r["value"] = v;
            r["code"] = 0;
            return r;
        }
        if (ptz)
            if (const QJsonObject a = turning(cmd, p); !a.isEmpty())
                return a;
        if (cmd == u"GetUser") {
            QJsonArray all;
            for (const auto &[name, level] : std::as_const(m_users))
                all << QJsonObject{{"userName", name}, {"level", level}};
            return yes({{"User", all}, {"CurUser", QJsonObject{{"User", m_user}}}});
        }
        if (cmd == u"AddUser" || cmd == u"DelUser") {
            const QJsonObject u = p["User"].toObject();
            const QString name = u["userName"].toString();
            const auto there = std::find_if(m_users.begin(), m_users.end(), [&](const auto &x) { return x.first == name; });
            if (cmd == u"DelUser") {
                if (there == m_users.end() || name == m_user)
                    return no("user error", -26);
                m_users.erase(there);
            } else {
                if (there != m_users.end() || name.isEmpty() || u["password"].toString().size() < 6)
                    return no("add user failed", -26);
                m_users.append({name, u["level"].toString()});
            }
            say(cmd + QStringLiteral(": ") + name);
            return yes({{"rspCode", 200}});
        }
        if (cmd == u"Format") {
            say(QStringLiteral("Erased disk %1").arg(p["HddInfo"].toObject()["id"].toArray().at(0).toInt() + 1));
            m_erased = true;
            return yes({{"rspCode", 200}});
        }
        if (cmd == u"Reboot") {
            say(QStringLiteral("Asked to restart"));
            return yes({{"rspCode", 200}});
        }
        if (cmd == u"CheckFirmware")
            return yes({{"newFirmware", 1}});
        if (cmd == u"UpgradeOnline") {
            m_update = 0;
            return yes({{"rspCode", 200}});
        }
        if (cmd == u"UpgradeStatus") {
            if (m_update < 0)
                return no("not support", -9);
            m_update = qMin(100, m_update + 40);
            return yes({{"Status", QJsonObject{{"Persent", m_update}, {"code", 0}}}});
        }
        if (cmd == u"DemoOrder" && p["line"].toString().startsWith(u"password"))
            m_tokens.clear();
        if (cmd == u"DemoOrder")
            return stage->order(p["line"].toString()) ? yes({{"searches", stage->searches}, {"wrong", stage->wrong}, {"sirens", stage->sirens}, {"said", stage->said}, {"restarts", stage->restarts}, {"clocks", stage->clocks},
                {"native", stage->viewers.now}, {"nativeMost", stage->viewers.most}, {"nativeAll", stage->viewers.all}, {"signIns", stage->signIns}, {"streams", stage->streams}, {"held", stage->held}, {"written", QJsonArray::fromStringList(stage->written)}, {"played", stage->played}, {"rtsp", stage->rtsp.now}, {"rtspMost", stage->rtsp.most}, {"rtspAll", stage->rtsp.all}}) : no("param error", -4);
        if (cmd == u"QuickReplyPlay") {
            ++stage->said;
            say(QStringLiteral("Camera %1 plays message %2").arg(p["channel"].toInt() + 1).arg(p["id"].toInt()));
            return yes({{"rspCode", 200}});
        }
        if (cmd == u"AudioAlarmPlay") {
            stage->sirens += p["alarm_mode"].toString() == u"times";
            say(QStringLiteral("Siren of camera %1: %2").arg(p["channel"].toInt() + 1).arg(p["alarm_mode"].toString() == u"times" ? QStringLiteral("sounds") : QStringLiteral("stops")));
            return yes({{"rspCode", 200}});
        }
        if (cmd == u"GetHddInfo")
            return yes({{"HddInfo", QJsonArray{QJsonObject{{"number", 0}, {"capacity", 3815447}, {"size", m_erased ? 3815447 : 1297251}, {"mount", 1}, {"format", 1}}}}});
        if (m_single && (cmd == u"GetChannelstatus" || cmd == u"GetChnTypeInfo" || cmd == u"GetBuzzerAlarmV20"))
            return no("not support", -9);
        if (cmd == u"GetChannelstatus") {
            QJsonArray all;
            for (int i = 0; i < m.cams.size(); ++i)
                all << QJsonObject{{"channel", i}, {"name", m.cams[i].name}, {"online", stage->offline.contains(i) ? 0 : 1}, {"uid", QStringLiteral("DEMO%1").arg(i)}, {"typeInfo", m.cams[i].model}};
            return yes({{"count", all.size()}, {"status", all}});
        }
        if (cmd == u"GetAbility") {
            QJsonObject r = m_replies["GetAbility"].toObject(), v = r["value"].toObject(), a = v["Ability"].toObject();
            const QJsonArray from = a["abilityChn"].toArray();
            QJsonArray chn;
            for (const Cam &c : m.cams)
                chn << from.at(c.like);
            if (ptz) {
                QJsonObject last = chn.last().toObject();
                for (const auto &[k, ver] : {std::pair("ptzType", 2), {"ptzPreset", 1}, {"ptzPatrol", 1}, {"aiTrack", 1}, {"supportPtzSpeed", 1}, {"supportAutoTrackStream", 1}})
                    last[QLatin1StringView(k)] = QJsonObject{{"permit", 7}, {"ver", ver}};
                chn[chn.size() - 1] = last;
            }
            if (battery >= 0 && battery < chn.size()) {
                QJsonObject one = chn[battery].toObject();
                one["battery"] = QJsonObject{{"permit", 6}, {"ver", 1}};
                chn[battery] = one;
            }
            for (int cam : std::as_const(stage->noTalk))
                if (cam >= 0 && cam < chn.size()) { // a recorder leaves out what a camera can't do
                    QJsonObject one = chn[cam].toObject();
                    for (const char *k : {"talk", "alarmAudio", "customAudio", "supportAudioAlarm", "supportQuickReplyPlay"})
                        one.remove(QLatin1StringView(k));
                    chn[cam] = one;
                }
            a["abilityChn"] = chn;
            v["Ability"] = a;
            return yes(v);
        }
        if (cmd == u"Search")
            return search(p["Search"].toObject());
        // The rest are settings: kept in memory, so a change shows until the program ends.
        const QJsonObject body = p.size() == 1 ? p.begin()->toObject() : QJsonObject();
        const int ch = channel(p, body);
        if (ch >= m.cams.size())
            return no("param error", -4);
        if (cmd == u"GetChnTypeInfo" && ch >= 0)
            return yes({{"typeInfo", m.cams[ch].model}, {"firmVer", "v1.0.0"}});
        const QString ai = (p.contains("ai_type") ? p["ai_type"] : body["ai_type"]).toString();
        if (cmd.startsWith(u"Get")) {
            QJsonObject r = setting(cmd, ch, ai);
            if (r.isEmpty())
                return no("not support", -9);
            r["code"] = 0;
            return r;
        }
        const QString what = QStringLiteral("%1 %2").arg(cmd).arg(ch + 1);
        if (stage->offline.contains(ch) || stage->refuses.contains(what))
            return no("set config failed", -13);
        if (cmd.startsWith(u"Set")) {
            stage->written << what;
            const QString get = QStringLiteral("Get") + cmd.mid(3);
            bool any = false;
            for (int c = 0; c < m.cams.size(); ++c) { // a setting of the whole recorder is answered through every camera
                if (ch >= 0 && c != ch)
                    continue;
                QJsonObject r = setting(get, c, ai);
                if (r.isEmpty())
                    continue;
                QJsonObject v = r["value"].toObject();
                merge(v, p);
                r["value"] = v;
                m_changed[key(get, c, ai, m_replies.contains(get))] = r;
                any = true;
            }
            // As a real recorder does it: a new motion zone goes over those for people, vehicles and animals.
            if (const QString all = p["MdAlarm"].toObject()["scope"].toObject()["table"].toString(); any && !all.isEmpty())
                for (const QString &type : {QStringLiteral("people"), QStringLiteral("vehicle"), QStringLiteral("dog_cat")}) {
                    const QString other = QStringLiteral("GetAiAlarm");
                    QJsonObject r = setting(other, ch, type);
                    if (r.isEmpty())
                        continue;
                    QJsonObject v = r["value"].toObject();
                    merge(v, {{"AiAlarm", QJsonObject{{"scope", QJsonObject{{"area", all}}}}}});
                    r["value"] = v;
                    m_changed[key(other, ch, type, m_replies.contains(other))] = r;
                }
            if (any && stage->cut == what) {
                stage->cut.clear();
                return {{"cut", 1}};
            }
            return any ? yes({{"rspCode", 200}}) : no("not support", -9);
        }
        return no("not support", -9);
    }

    // The motor, as far as words go.
    QJsonObject turning(const QString &cmd, const QJsonObject &p)
    {
        const QString key = p.size() == 1 && p.begin()->isObject() ? p.begin().key() : QString();
        const QJsonObject b = key.isEmpty() ? p : p.begin()->toObject();
        if (b["channel"].toInt(-1) != m.cams.size() - 1)
            return {};
        const auto done = [&](const QString &t) {
            say(t);
            return yes({{"rspCode", 200}});
        };
        if (cmd == u"PtzCtrl")
            return done(QStringLiteral("Motor: %1 %2").arg(b["op"].toString()).arg(b["id"].toInt(b["speed"].toInt())));
        if (cmd == u"GetPtzPreset")
            return yes({{"PtzPreset", m_presets}});
        if (cmd == u"GetPtzPatrol")
            return yes({{"PtzPatrol", m_patrols}});
        if (cmd == u"SetPtzPreset" || cmd == u"SetPtzPatrol") {
            QJsonArray &all = cmd == u"SetPtzPreset" ? m_presets : m_patrols;
            for (qsizetype i = 0; i < all.size(); ++i)
                if (all[i].toObject()["id"] == b["id"])
                    all.removeAt(i--);
            all.append(b);
            return done(QStringLiteral("Motor: %1 %2 \"%3\" %4").arg(key).arg(b["id"].toInt()).arg(b["name"].toString(), b["enable"].toInt() ? QStringLiteral("kept") : QStringLiteral("removed")));
        }
        if (cmd == u"GetZoomFocus") {
            QJsonObject a = yes({{"ZoomFocus", QJsonObject{{"channel", b["channel"]}, {"focus", QJsonObject{{"pos", m_focus}}}, {"zoom", QJsonObject{{"pos", 0}}}}}});
            a["range"] = QJsonObject{{"ZoomFocus", QJsonObject{{"focus", QJsonObject{{"pos", QJsonObject{{"min", 0}, {"max", 223}}}}}}}};
            return a;
        }
        if (cmd == u"StartZoomFocus") {
            m_focus = b["pos"].toInt();
            return done(QStringLiteral("Motor: %1 %2").arg(b["op"].toString()).arg(m_focus));
        }
        if (cmd == u"GetAutoFocus")
            return yes({{"AutoFocus", QJsonObject{{"disable", m_noAutoFocus}}}});
        if (cmd == u"SetAutoFocus") {
            m_noAutoFocus = b["disable"].toInt();
            return done(QStringLiteral("Motor: autofocus %1").arg(m_noAutoFocus ? QStringLiteral("off") : QStringLiteral("on")));
        }
        if (cmd == u"GetPtzGuard")
            return yes({{"PtzGuard", m_guard}});
        if (cmd == u"SetPtzGuard") {
            if (b.contains("benable"))
                m_guard["benable"] = b["benable"];
            if (b["bSaveCurrentPos"].toInt())
                m_guard["bexistPos"] = 1;
            return done(QStringLiteral("Motor: guard %1").arg(b["cmdStr"].toString()));
        }
        if (cmd == u"GetAiCfg")
            return yes({{"channel", b["channel"]}, {"aiTrack", 0}, {"bSmartTrack", m_tracking}});
        if (cmd == u"SetAiCfg") {
            m_tracking = b["bSmartTrack"].toInt();
            return done(QStringLiteral("Motor: tracking %1").arg(m_tracking ? QStringLiteral("on") : QStringLiteral("off")));
        }
        return {};
    }

    static int channel(const QJsonObject &p, const QJsonObject &body)
    {
        if (p.contains("channel"))
            return p["channel"].toInt();
        if (body.contains("channel"))
            return body["channel"].toInt();
        const QJsonObject s = body["schedule"].toObject();
        return s.contains("channel") ? s["channel"].toInt() : -1;
    }
    static QString key(const QString &get, int ch, const QString &ai, bool wide) { return wide ? get : QStringLiteral("%1-%2%3").arg(get).arg(ch).arg(ai); }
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
    static QJsonValue renumber(const QJsonValue &v, int ch)
    {
        if (v.isArray()) {
            QJsonArray a;
            for (const auto &e : v.toArray())
                a << renumber(e, ch);
            return a;
        }
        if (!v.isObject())
            return v;
        QJsonObject o = v.toObject();
        for (auto i = o.begin(); i != o.end(); ++i)
            *i = i.key() == u"channel" && i->isDouble() ? QJsonValue(ch) : renumber(*i, ch);
        return o;
    }

    QJsonObject setting(const QString &get, int ch, const QString &ai) const
    {
        const bool wide = m_replies.contains(get);
        if (const auto c = m_changed.constFind(key(get, ch, ai, wide)); c != m_changed.constEnd())
            return *c;
        if (wide)
            return m_replies[get].toObject();
        if (ch < 0)
            return {};
        const Cam &c = m.cams[ch];
        QJsonObject r = renumber(m_replies[key(get, c.like, ai, false)], ch).toObject();
        QJsonObject v = r["value"].toObject();
        if (get == u"GetEnc") {
            QJsonObject e = v["Enc"].toObject();
            for (int s : {0, 1}) {
                const char *k = s ? "subStream" : "mainStream";
                QJsonObject o = e[QLatin1StringView(k)].toObject();
                o["width"] = c.size[s].width();
                o["height"] = c.size[s].height();
                o["size"] = QStringLiteral("%1*%2").arg(c.size[s].width()).arg(c.size[s].height());
                o["frameRate"] = m.fps;
                o["vType"] = "h264";
                e[QLatin1StringView(k)] = o;
            }
            v["Enc"] = e;
        } else if (get == u"GetOsd") {
            merge(v, {{"Osd", QJsonObject{{"osdChannel", QJsonObject{{"name", c.name}, {"enable", 1}, {"pos", "Upper Left"}}}, // as in the recordings
                                          {"osdTime", QJsonObject{{"enable", 1}, {"pos", "Lower Left"}}}}}});
        }
        if (!r.isEmpty())
            r["value"] = v;
        return r;
    }

    QJsonObject search(const QJsonObject &q) const
    {
        const int ch = q["channel"].toInt(-1);
        if (ch < 0 || ch >= m.cams.size())
            return no("param error", -4);
        const QDateTime from = time(q["StartTime"]), to = time(q["EndTime"]);
        QJsonObject result{{"channel", ch}};
        if (q["onlyStatus"].toInt()) {
            QString table(from.date().daysInMonth(), u'0');
            for (const Recorded &r : m.cams[ch].recordings)
                if (r.start.date().year() == from.date().year() && r.start.date().month() == from.date().month())
                    table[r.start.date().day() - 1] = u'1';
            result["Status"] = QJsonArray{QJsonObject{{"year", from.date().year()}, {"mon", from.date().month()}, {"table", table}}};
        } else {
            QJsonArray files;
            for (const Recorded &r : m.cams[ch].recordings) {
                const QDateTime end = r.start.addMSecs(qint64(r.take.frames) * 1000 / m.fps);
                if (end > from && r.start < to)
                    files << QJsonObject{{"StartTime", time(r.start)}, {"EndTime", time(end)}, {"type", "main"}};
            }
            result["File"] = files;
        }
        return yes({{"SearchResult", result}});
    }

    Footage &m;
    QString m_user, m_password;
    bool m_single;
    QJsonObject m_replies;
    QHash<QString, QJsonObject> m_changed;
    QStringList m_tokens;
    QList<std::pair<QString, QString>> m_users{{QStringLiteral("admin"), QStringLiteral("admin")}, {QStringLiteral("homeassistant"), QStringLiteral("guest")}};
    bool m_erased = false;
    int m_update = -1; // percent, while there is one
    QJsonArray m_presets{QJsonObject{{"id", 1}, {"enable", 1}, {"name", "Shed"}}, QJsonObject{{"id", 2}, {"enable", 1}, {"name", "Gate"}}};
    QJsonArray m_patrols{QJsonObject{{"id", 1}, {"enable", 0}, {"name", ""}}, QJsonObject{{"id", 2}, {"enable", 0}, {"name", ""}}};
    QJsonObject m_guard{{"benable", 0}, {"bexistPos", 0}, {"timeout", 60}};
    int m_focus = 60, m_noAutoFocus = 0, m_tracking = 0;

public:
    bool ptz = false;
    int battery = -1;
};

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen"); // no window, only letters to draw
    QGuiApplication app(argc, argv);
    QCommandLineParser args;
    args.setApplicationDescription(QStringLiteral("A pretend recorder for ReoStation, playing made-up footage."));
    args.addHelpOption();
    args.addPositionalArgument(QStringLiteral("footage"), QStringLiteral("The folder tools/demo-set/make.py filled."));
    args.addOption({QStringLiteral("answers"), QStringLiteral("The recorder's stored answers."), QStringLiteral("file"), QStringLiteral("tests/data/recorder.json")});
    args.addOption({QStringLiteral("port"), QStringLiteral("For video."), QStringLiteral("number"), QStringLiteral("9000")});
    args.addOption({QStringLiteral("web-port"), QStringLiteral("For settings."), QStringLiteral("number"), QStringLiteral("8443")});
    args.addOption({QStringLiteral("rtsp-port"), QStringLiteral("For live video in Fluent."), QStringLiteral("number"), QStringLiteral("8554")});
    args.addOption({QStringLiteral("time"), QStringLiteral("What live video starts with: day or night."), QStringLiteral("time"), QStringLiteral("day")});
    args.addOption({QStringLiteral("single"), QStringLiteral("Be this one of the cameras, without a recorder."), QStringLiteral("number")});
    args.addOption({QStringLiteral("ptz"), QStringLiteral("The last camera turns, zooms and has a second lens. It only says what it would do; the lens shows the first camera.")});
    args.addOption({QStringLiteral("battery"), QStringLiteral("This camera, counted from 1, says it runs on a battery."), QStringLiteral("number")});
    args.addOption({QStringLiteral("clock"), QStringLiteral("The time that live pictures say it is at the start."), QStringLiteral("time")});
    args.addOption({QStringLiteral("ahead"), QStringLiteral("Its clock is this much ahead of the computer's."), QStringLiteral("seconds")});
    args.addOption({QStringLiteral("days"), QStringLiteral("The same recordings on this many days in a row."), QStringLiteral("number"), QStringLiteral("1")});
    args.addOption({QStringLiteral("linger"), QStringLiteral("People stay this much longer at the end of a scene."), QStringLiteral("seconds")});
    args.addOption({QStringLiteral("old"), QStringLiteral("Offer only outdated encryption, as firmware from years ago does.")});
    args.addOption({QStringLiteral("web-off"), QStringLiteral("Start with web access and RTSP off, as new cameras do.")});
    args.process(app);
    const QString folder = args.positionalArguments().value(0);
    // Not a secret: it only opens made-up footage, and only from this computer.
    const QString user = QStringLiteral("admin"), password = QStringLiteral("demo");
    try {
        Footage footage = Footage::load(folder);
        const bool single = args.isSet(QStringLiteral("single"));
        if (single)
            footage.cams = {footage.cams.value(args.value(QStringLiteral("single")).toInt())};
        for (Cam &c : footage.cams) {
            const auto recordings = std::exchange(c.recordings, {});
            const auto found = std::exchange(c.found, {});
            for (int back = args.value(QStringLiteral("days")).toInt() - 1; back >= 0; --back) {
                for (const Recorded &r : recordings)
                    c.recordings << Recorded{r.start.addDays(-back), r.time, r.take};
                for (const Found &f : found)
                    c.found << Found{f.start.addDays(-back), f.end.addDays(-back), f.types};
            }
        }
        QFile answers(args.value(QStringLiteral("answers")));
        if (!answers.open(QIODevice::ReadOnly))
            throw std::runtime_error("Could not read " + answers.fileName().toStdString());

        // The app remembers the certificate it saw first, so keep it.
        const QString crt = folder + QStringLiteral("/certificate.pem"), key = folder + QStringLiteral("/key.pem");
        if (!QFile::exists(crt) || !QFile::exists(key))
            QProcess::execute(QStringLiteral("openssl"), {"req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "3650", "-subj", "/CN=pretend-recorder", "-keyout", key, "-out", crt, "-batch", "-quiet"});
        QFile k(key);
        const auto certs = QSslCertificate::fromPath(crt);
        if (!k.open(QIODevice::ReadOnly) || certs.isEmpty())
            throw std::runtime_error("Could not make a certificate; is openssl installed?");
        QSslConfiguration ssl = QSslConfiguration::defaultConfiguration();
        ssl.setLocalCertificate(certs.first());
        ssl.setPrivateKey(QSslKey(&k, QSsl::Rsa));

        Stage stage(footage);
        stage.setTime(args.value(QStringLiteral("time")) == u"night" ? QStringLiteral("night") : QStringLiteral("day"));
        Web web(footage, user, password, single, QJsonDocument::fromJson(answers.readAll()).object());
        web.stage = &stage;
        web.battery = args.value(QStringLiteral("battery")).toInt() - 1;
        if (single)
            stage.uid = QStringLiteral("DEMO%1").arg(args.value(QStringLiteral("single")));
        if (const auto t = QDateTime::fromString(args.value(QStringLiteral("clock")), Qt::ISODate); t.isValid())
            stage.setClock(t);
        stage.ahead = args.value(QStringLiteral("ahead")).toInt();
        if (stage.ahead && !args.isSet(QStringLiteral("clock")))
            stage.setClock(QDateTime::currentDateTime().addSecs(stage.ahead));
        stage.linger = args.value(QStringLiteral("linger")).toInt();
        stage.old = args.isSet(QStringLiteral("old"));
        web.ptz = stage.ptz = args.isSet(QStringLiteral("ptz"));
        stage.labels = [&web](int cam) { return web.labels(cam); };
        QTcpServer native, rtsp;
        QSslServer https;
        https.setSslConfiguration(ssl);
        QObject::connect(&native, &QTcpServer::newConnection, &app, [&] {
            while (QTcpSocket *s = native.nextPendingConnection()) {
                stage.viewers.add(s);
                new Viewer(s, footage, stage, user, password, single);
            }
        });
        QObject::connect(&rtsp, &QTcpServer::newConnection, &app, [&] {
            while (QTcpSocket *s = rtsp.nextPendingConnection()) {
                if (stage.broken.contains(QStringLiteral("rtsp"))) {
                    s->abort();
                    s->deleteLater();
                    continue;
                }
                stage.rtsp.add(s);
                new Rtsp(s, footage, stage);
            }
        });
        QObject::connect(&https, &QTcpServer::pendingConnectionAvailable, &app, [&] {
            while (QTcpSocket *s = https.nextPendingConnection())
                web.serve(s);
        });
        const auto listen = [&](QTcpServer &s, const char *option) {
            if (!s.listen(QHostAddress::LocalHost, args.value(QLatin1StringView(option)).toUShort()))
                throw std::runtime_error(std::string("Port ") + args.value(QLatin1StringView(option)).toStdString() + ": " + s.errorString().toStdString());
        };
        listen(native, "port");
        const bool off = args.isSet(QStringLiteral("web-off"));
        if (!off) {
            listen(https, "web-port");
            listen(rtsp, "rtsp-port");
        }
        stage.openWeb = [&] {
            if (!https.isListening())
                listen(https, "web-port");
            say(QStringLiteral("Web access turned on"));
        };
        QStringList scenes = footage.scenes.keys();
        scenes.sort();
        const QString help = QStringLiteral("day | night | play %1 | ring | offline N | online N | zone N | password WORD | count | quit").arg(scenes.join(u'/'));
        say(QStringLiteral("Ready on 127.0.0.1, user admin, password demo.\nFor live video, type: ") + help);

        stage.order = [&](const QString &line) {
            const QString what = line.section(u' ', 0, 0), rest = line.section(u' ', 1).trimmed();
            if (line == u"quit")
                app.quit();
            else if (line == u"day" || line == u"night")
                stage.setTime(line);
            else if (line == u"ring")
                stage.ring();
            else if (what == u"offline") // a camera, counted from 1
                stage.offline << rest.toInt() - 1;
            else if (what == u"full") // as if others took up its places; without a number it has some again
                rest.isEmpty() ? stage.full.clear() : void(stage.full << rest.toInt() - 1);
            else if (what == u"refuse") // SetImage 2: the second camera takes no picture settings; without anything, all do again
                rest.isEmpty() ? stage.refuses.clear() : void(stage.refuses << rest);
            else if (what == u"ahead") // what its clock says from now on, in seconds
                stage.ahead = rest.toInt();
            else if (what == u"cut")
                stage.cut = rest;
            else if (what == u"hub")
                stage.hub = rest != u"off";
            else if (what == u"online")
                stage.offline.remove(rest.toInt() - 1);
            else if (what == u"recount")
                stage.viewers.most = stage.viewers.now, stage.viewers.all = 0, stage.rtsp.most = stage.rtsp.now, stage.rtsp.all = 0, stage.signIns = stage.held = 0;
            else if (what == u"break") { // native or rtsp shows no more live video, and hangs up on whoever watches
                stage.broken << rest;
                for (QTcpSocket *s : (rest == u"rtsp" ? rtsp : native).findChildren<QTcpSocket *>())
                    s->abort();
            } else if (what == u"stick") {
                emit stage.stick(rest.toInt() - 1);
            } else if (what == u"gone") { // live video, for so many seconds; settings still work, so that tests can go on
                stage.gone = true;
                native.close();
                rtsp.close();
                QTimer::singleShot(rest.toInt() * 1000, &app, [&] {
                    stage.gone = false;
                    if (!native.isListening())
                        listen(native, "port");
                    if (!rtsp.isListening())
                        listen(rtsp, "rtsp-port");
                    emit stage.back();
                });
            } else if (what == u"shut") { // nobody gets in on the native protocol any more, and those inside are thrown out
                native.close();
                for (QTcpSocket *s : native.findChildren<QTcpSocket *>())
                    s->abort();
            } else if (what == u"drop") { // hangs up on everyone, once
                for (QTcpServer *server : {&native, &rtsp})
                    for (QTcpSocket *s : server->findChildren<QTcpSocket *>())
                        s->abort();
            } else if (what == u"mend") { // and all of what follows
                if (!native.isListening() && !stage.gone)
                    listen(native, "port");
                stage.broken.clear(), stage.mute.clear(), stage.handles = true, stage.oneStream = false;
            } else if (what == u"notalk") // a camera without a loudspeaker
                stage.noTalk << rest.toInt() - 1;
            else if (what == u"cantalk") // all of them again
                stage.noTalk.clear();
            else if (what == u"mute")
                stage.mute << rest.toInt() - 1;
            else if (what == u"newest") // it doesn't look at the handles of live streams
                stage.handles = false;
            else if (what == u"single")
                stage.oneStream = true;
            else if (what == u"zone") // someone crosses a line in front of that camera
                emit stage.event(rest.toInt() - 1, "none", "none", "crossline");
            else if (what == u"password") { // and everyone is thrown out
                stage.password = rest;
                for (QTcpServer *server : {&native, &rtsp})
                    for (QTcpSocket *s : server->findChildren<QTcpSocket *>())
                        s->abort();
            } else if (line == u"look") { // the counts are in every answer to a web command
            } else if (what == u"count")
                say(QStringLiteral("Searches left open: %1, wrong sign-ins: %2").arg(stage.searches).arg(stage.wrong));
            else
                return what == u"play" && stage.play(rest);
            return true;
        };
        QByteArray typed;
        QSocketNotifier input(STDIN_FILENO, QSocketNotifier::Read);
        QObject::connect(&input, &QSocketNotifier::activated, &app, [&] {
            char b[512];
            const auto n = ::read(STDIN_FILENO, b, sizeof b);
            if (n <= 0)
                return input.setEnabled(false);
            typed.append(b, n);
            for (qsizetype i; (i = typed.indexOf('\n')) >= 0; typed.remove(0, i + 1)) {
                const QString line = QString::fromUtf8(typed.left(i)).trimmed();
                if (!line.isEmpty() && !stage.order(line))
                    say(help);
            }
        });
        return app.exec();
    } catch (const std::exception &e) {
        fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}

#include "main.moc"
