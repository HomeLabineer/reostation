// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Footage.h"

#include <QDir>
#include <QJsonDocument>
#include <QtEndian>
#include <stdexcept>

static std::shared_ptr<Track> track(const QString &path)
{
    static QHash<QString, std::shared_ptr<Track>> known;
    if (const auto t = known.value(path))
        return t;
    auto t = std::make_shared<Track>();
    t->file = std::make_unique<QFile>(path);
    uchar *p = t->file->open(QIODevice::ReadOnly) ? t->file->map(0, t->file->size()) : nullptr;
    if (!p)
        throw std::runtime_error("Could not read " + path.toStdString());
    t->data = QByteArrayView(p, t->file->size());
    static const QByteArray mark("\0\0\0\1\x09", 5); // before every picture
    for (qsizetype at = t->data.indexOf(mark); at >= 0;) {
        const qsizetype next = t->data.indexOf(mark, at + 5);
        const qsizetype size = (next < 0 ? t->data.size() : next) - at;
        t->pictures.append({at, size, t->data.sliced(at, qMin<qsizetype>(size, 64)).contains(QByteArrayView("\0\0\1\x67", 4))});
        at = next;
    }
    known[path] = t;
    return t;
}

static Take take(const QString &folder, const QJsonObject &o)
{
    Take t;
    t.track[0] = track(folder + u'/' + o["main"].toString());
    t.track[1] = track(folder + u'/' + o["sub"].toString());
    t.frames = o["frames"].toInt();
    for (const auto &k : t.track)
        if (k->pictures.size() < t.frames)
            throw std::runtime_error("Pictures are missing in " + k->file->fileName().toStdString());
    const QJsonObject boxes = o["boxes"].toObject();
    for (auto f = boxes.begin(); f != boxes.end(); ++f) {
        const QJsonObject kinds = f->toObject();
        for (auto k = kinds.begin(); k != kinds.end(); ++k) {
            const QJsonArray b = k->toArray();
            t.seen[f.key().toInt()] << Seen{k.key() == u"people" ? 1 : k.key() == u"vehicle" ? 2 : 3, b[0].toDouble(), b[1].toDouble(), b[2].toDouble(), b[3].toDouble(), b[4].toInt()};
        }
    }
    return t;
}

Footage Footage::load(const QString &folder)
{
    QFile f(folder + QStringLiteral("/footage.json"));
    if (!f.open(QIODevice::ReadOnly))
        throw std::runtime_error("No footage in " + folder.toStdString() + "; make it with tools/demo-set/make.py");
    const QJsonObject all = QJsonDocument::fromJson(f.readAll()).object();
    Footage out;
    out.fps = all["fps"].toInt(15);
    for (const QJsonValue v : all["scenes"].toArray())
        out.scenes[v["id"].toString()] = {v["time"].toString(), v["frames"].toInt(), v["ring"].toDouble(-1)};
    for (const QJsonValue v : all["cameras"].toArray()) {
        Cam c;
        c.name = v["name"].toString();
        c.model = v["model"].toString();
        c.like = v["like"].toInt();
        c.size[0] = QSize(v["main"][0].toInt(), v["main"][1].toInt());
        c.size[1] = QSize(v["sub"][0].toInt(), v["sub"][1].toInt());
        const auto each = [&](const char *key, QHash<QString, Take> &into) {
            const QJsonObject o = v[QLatin1StringView(key)].toObject();
            for (auto i = o.begin(); i != o.end(); ++i)
                into[i.key()] = take(folder, i->toObject());
        };
        const QJsonObject sound = v["sound"].toObject();
        for (auto i = sound.begin(); i != sound.end(); ++i) {
            QFile aac(folder + u'/' + i->toString());
            const QByteArray d = aac.open(QIODevice::ReadOnly) ? aac.readAll() : QByteArray();
            for (qsizetype at = 0; at + 7 <= d.size();) {
                const int n = (quint8(d[at + 3]) & 3) << 11 | quint8(d[at + 4]) << 3 | quint8(d[at + 5]) >> 5;
                if (n < 7)
                    break;
                c.sound[i.key()] << d.mid(at, n);
                at += n;
            }
        }
        each("live", c.live);
        each("scenes", c.scenes);
        for (const QJsonValue r : v["recordings"].toArray())
            c.recordings << Recorded{QDateTime::fromString(r["start"].toString(), Qt::ISODate), r["time"].toString(), take(folder, r.toObject())};
        for (const QJsonValue d : v["detections"].toArray())
            c.found << Found{QDateTime::fromString(d["start"].toString(), Qt::ISODate), QDateTime::fromString(d["end"].toString(), Qt::ISODate), d["types"].toString()};
        out.cams << c;
    }
    return out;
}

template <typename T> static void put(QByteArray &out, T v)
{
    char b[sizeof(T)];
    qToLittleEndian<T>(v, b);
    out.append(b, sizeof(T));
}

static QByteArray record(int tag, const QByteArray &value)
{
    QByteArray out(1, char(tag));
    put<quint16>(out, quint16(value.size()));
    return out + value;
}

static QByteArray number(quint32 v)
{
    QByteArray out;
    put<quint32>(out, v);
    return out;
}

// See src/core/Boxes.cpp for the reading side.
static QByteArray packBoxes(const QList<Seen> &seen, quint32 us)
{
    constexpr int w = 1000, h = 1000;
    QByteArray groups;
    for (int kind = 1; kind <= 3; ++kind) {
        QByteArray size, group = record(1, number(us));
        put<quint16>(size, w);
        put<quint16>(size, h);
        group += record(3, size);
        for (const Seen &s : seen)
            if (s.kind == kind) {
                QByteArray b;
                for (double v : {s.x0 * w, s.y0 * h, s.x1 * w, s.y1 * h})
                    put<quint16>(b, quint16(qRound(v)));
                put<quint16>(b, quint16(s.confidence));
                group += record(4, b);
            }
        groups += record(kind, group);
    }
    const QByteArray plain = record(1, groups);
    QByteArray lz4 = number(0x184D2204) + QByteArray("\x60\x40\x82", 3); // stored as it is, which the format allows
    lz4 += number(quint32(plain.size()) | 0x80000000u) + plain + number(0);
    return record(0xff, record(1, record(1, number(us))) + record(2, record(2, lz4)));
}

QByteArray packSound(const QByteArray &frame)
{
    QByteArray out("05wb");
    put<quint16>(out, quint16(frame.size()));
    put<quint16>(out, quint16(frame.size()));
    return (out + frame).append((8 - frame.size() % 8) % 8, '\0');
}

QByteArray packFrame(QByteArrayView picture, bool key, quint32 us, quint32 clock, const QList<Seen> *seen)
{
    QByteArray extra;
    if (key)
        extra = number(clock) + number(0);
    if (seen)
        extra += packBoxes(*seen, us);
    QByteArray out(key ? "00dcH264" : "01dcH264");
    out += number(quint32(picture.size())) + number(quint32(extra.size())) + number(us) + number(0) + extra;
    out += picture;
    out.append((8 - picture.size() % 8) % 8, '\0');
    return out;
}
