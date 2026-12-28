// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Recordings.h"
#include "Devices.h"
#include "Remuxer.h"

#include <QScopeGuard>
#include <QFile>
#include <QFileInfo>
#include <QXmlStreamReader>

namespace recordings {

static QByteArray timeXml(const char *name, const QDateTime &t)
{
    const auto n = [](int v) { return QByteArray::number(v); };
    return QByteArray("<") + name + ">\n<year>" + n(t.date().year()) + "</year>\n<month>" + n(t.date().month())
        + "</month>\n<day>" + n(t.date().day()) + "</day>\n<hour>" + n(t.time().hour()) + "</hour>\n<minute>"
        + n(t.time().minute()) + "</minute>\n<second>" + n(t.time().second()) + "</second>\n</" + name + ">\n";
}

static QByteArray uidXml(const Camera &c)
{
    return c.uid.isEmpty() ? QByteArray() : "<uid>" + c.uid.toHtmlEscaped().toUtf8() + "</uid>\n";
}

static const QByteArray kHead = "<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n<body>\n";

int kindsFromText(const QByteArray &t)
{
    int k = 0;
    if (t.contains("people") || t.contains("face"))
        k |= Detection::Person;
    if (t.contains("vehicle"))
        k |= Detection::Vehicle;
    if (t.contains("dog_cat"))
        k |= Detection::Animal;
    if (t.contains("visitor"))
        k |= Detection::Visitor;
    if (t.contains("package"))
        k |= Detection::Package;
    for (const char *zone : {"crossline", "intrusion", "loitering", "legacy", "loss"})
        if (t.contains(zone))
            k |= Detection::Zone;
    if (t.contains("md") || t.contains("pir"))
        k |= Detection::Motion;
    return k ? k : int(Detection::Other);
}

static QDateTime readTime(QXmlStreamReader &x)
{
    int y = 0, mo = 0, d = 0, h = 0, mi = 0, s = 0;
    while (x.readNextStartElement()) {
        const auto name = x.name().toString();
        const int v = x.readElementText().toInt();
        if (name == u"year") y = v;
        else if (name == u"month") mo = v;
        else if (name == u"day") d = v;
        else if (name == u"hour") h = v;
        else if (name == u"minute") mi = v;
        else if (name == u"second") s = v;
    }
    return QDateTime(QDate(y, mo, d), QTime(h, mi, s));
}

QList<Detection> parseDetections(const QByteArray &xml, bool *finished)
{
    QList<Detection> out;
    *finished = true;
    QXmlStreamReader x(xml);
    while (!x.atEnd()) {
        if (x.readNext() != QXmlStreamReader::StartElement)
            continue;
        if (x.name() == u"bFinished") {
            *finished = x.readElementText().toInt() != 0;
        } else if (x.name() == u"alarmVideo") {
            Detection d;
            while (x.readNextStartElement()) {
                if (x.name() == u"startTime")
                    d.start = readTime(x);
                else if (x.name() == u"endTime")
                    d.end = readTime(x);
                else if (x.name() == u"alarmType")
                    d.kinds = kindsFromText(x.readElementText().toUtf8());
                else
                    x.skipCurrentElement();
            }
            if (d.start.isValid() && d.end.isValid() && d.end >= d.start)
                out << d;
        }
    }
    return out;
}

QList<Detection> detections(bc::Session &s, const Camera &cam, const QDateTime &start, const QDateTime &end)
{
    const QByteArray ch = "<channelId>" + QByteArray::number(devices::wire(cam.channel)) + "</channelId>\n";
    const QByteArray opened = s.requestAnyway(272, cam.channel,
        kHead + "<findAlarmVideo version=\"1.1\">\n" + ch + uidXml(cam)
            + "<logicChnBitmap>255</logicChnBitmap>\n<streamType>0</streamType>\n<notSearchVideo>0</notSearchVideo>\n"
            + timeXml("startTime", start) + timeXml("endTime", end)
            + "<alarmType>md, pir, io, people, face, vehicle, dog_cat, visitor, other, package, cry, crossline, "
              "intrusion, loitering, legacy, loss</alarmType>\n</findAlarmVideo>\n</body>", 30000);
    const auto a = opened.indexOf("<fileHandle>"), b = opened.indexOf("</fileHandle>");
    if (a < 0 || b < a) {
        if (s.cancelled())
            throw bc::Cancelled();
        return {};
    }
    const QByteArray next = kHead + "<findAlarmVideo version=\"1.1\">\n" + ch + opened.mid(a, b - a) + "</fileHandle>\n</findAlarmVideo>\n</body>";
    // The recorder keeps a search open until it is told, and some never forget one.
    const auto close = qScopeGuard([&] { s.goodbye(274, cam.channel, next); });
    if (s.cancelled())
        throw bc::Cancelled();
    QList<Detection> out;
    try {
        for (int page = 0; page < 200; ++page) {
            bool finished = true;
            const auto part = parseDetections(s.request(273, cam.channel, next, 30000), &finished);
            out += part;
            if (finished || part.isEmpty())
                break;
        }
    } catch (const bc::Cancelled &) {
        throw;
    } catch (const bc::Error &) {
        if (out.isEmpty())
            throw;
    }
    return out;
}

// The second lens uses what would otherwise be the streams in between.
static QByteArray streamName(const Camera &cam, bool mainStream)
{
    return devices::secondLens(cam.channel) ? mainStream ? "externStream" : "mobileStream" : mainStream ? "mainStream" : "subStream";
}

void fetch(bc::Session &s, const Camera &cam, const QDateTime &start, const QDateTime &end, bool mainStream,
           const std::function<bool(const QByteArray &)> &sink)
{
    s.stream(143, 144, cam.channel,
             kHead + "<FileInfoList version=\"1.1\">\n<FileInfo>\n" + uidXml(cam)
                 + "<logicChnBitmap>255</logicChnBitmap>\n<channelId>" + QByteArray::number(devices::wire(cam.channel))
                 + "</channelId>\n<supportSub>" + (mainStream ? "0" : "1") + "</supportSub>\n<streamType>"
                 + streamName(cam, mainStream) + "</streamType>\n" + timeXml("startTime", start)
                 + timeXml("endTime", end) + "</FileInfo>\n</FileInfoList>\n</body>", sink);
}

QByteArray preview(const Camera &cam, bool mainStream)
{
    const bool lens = devices::secondLens(cam.channel); // only its full quality is known to come live
    const int wire = devices::wire(cam.channel);
    return kHead + "<Preview version=\"1.1\">\n<channelId>" + QByteArray::number(wire) + "</channelId>\n<handle>"
        + QByteArray::number(lens ? 1024 : mainStream ? 0 : 256 + wire) + "</handle>\n<streamType>"
        + (lens ? "externStream" : streamName(cam, mainStream)) + "</streamType>\n</Preview>\n</body>";
}

void live(bc::Session &s, const Camera &cam, const std::function<bool(const QByteArray &)> &sink)
{
    s.stream(3, 4, cam.channel, preview(cam, true), sink);
}

Clip save(const bc::Endpoint &ep, const Camera &cam, const QDateTime &start, const QDateTime &end, bool mainStream,
          const QString &path, const std::function<bool(double)> &progress)
{
    if (QFileInfo::exists(path))
        throw bc::Error(QStringLiteral("%1 already exists").arg(path));
    const QString part = path + QStringLiteral(".part");
    const double wanted = qMax<qint64>(1, start.secsTo(end));
    Clip clip;
    clip.path = path;
    try {
        bc::Session s(ep);
        s.login();
        Remuxer out = Remuxer::toFile(part);
        QDateTime expected = start;
        qint64 firstUs = -1;
        MediaParser parser([&](MediaFrame &&f) {
            if (f.kind == MediaFrame::Video && f.key) {
                if (firstUs < 0)
                    firstUs = f.us;
                if (const QDateTime t = readClock(f.wallClock, expected); t.isValid() && t >= start.addSecs(-60) && t <= end.addSecs(60)) {
                    expected = t;
                    clip.clock.add(f.us - firstUs, t.toMSecsSinceEpoch());
                }
            }
            out.add(std::move(f));
        });
        bool stopped = false;
        fetch(s, cam, start, end, mainStream, [&](const QByteArray &d) {
            parser.feed(d);
            stopped = !progress(qMin(1.0, double(out.durationUs()) / 1e6 / wanted));
            return !stopped;
        });
        if (stopped)
            throw bc::Cancelled();
        out.finish();
        clip.seconds = double(out.durationUs()) / 1e6;
        clip.audio = out.hasAudio();
    } catch (...) {
        QFile::remove(part);
        throw;
    }
    if (!QFile::rename(part, path)) {
        QFile::remove(part);
        throw bc::Error(QStringLiteral("Couldn't save %1. Check your free disk space and folder permissions.").arg(path));
    }
    return clip;
}

} // namespace recordings
