// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Ptz.h"

#include <QJsonArray>
#include <QSet>

namespace ptz {

static constexpr int kFirst = 1, kLast = 64;

Able read(NvrHttp &http, int channel)
{
    const QJsonObject can = http.abilities(channel);
    const auto ver = [&](const char *k) { return can[QLatin1StringView(k)].toObject()["ver"].toInt(); };
    Able a;
    // ptzCtrl is no use for telling: some fixed cameras claim it.
    const int type = ver("ptzType");
    a.zoom = type == 1 || type == 2 || type == 5;
    a.tilt = type == 2 || type == 3 || type == 5 || type == 6;
    a.pan = a.tilt || type == 7;
    a.speed = (type == 2 || type == 3) && (!can.contains(QStringLiteral("supportPtzSpeed")) || ver("supportPtzSpeed") > 0);
    a.places = a.pan && ver("ptzPreset") > 0;
    if (!a.any())
        return a;
    const QJsonObject which{{"channel", channel}};
    const auto ask = [&](const char *command) {
        try {
            return http.read(QString::fromLatin1(command), which);
        } catch (const NvrHttp::Refused &) { // it doesn't have that
            return NvrHttp::Setting();
        }
    };
    if (a.zoom) {
        const auto z = ask("GetZoomFocus");
        const QJsonObject focus = z.value["ZoomFocus"].toObject()["focus"].toObject();
        QJsonObject range = z.range["ZoomFocus"].toObject()["focus"].toObject();
        if (range["pos"].isObject())
            range = range["pos"].toObject();
        a.focusAt = focus["pos"].toInt();
        a.focusMin = range["min"].toInt();
        a.focusMax = range["max"].toInt();
        a.focus = focus.contains("pos") && a.focusMax > a.focusMin;
        if (const auto f = ask("GetAutoFocus").value["AutoFocus"].toObject(); f.contains("disable"))
            a.autoFocus = f["disable"].toInt() == 0;
    }
    if (a.pan) {
        if (const auto g = ask("GetPtzGuard").value["PtzGuard"].toObject(); g.contains("benable"))
            a.guard = Able::Guard{g["bexistPos"].toInt() == 1, g["benable"].toInt() == 1, g["timeout"].toInt(60)};
        if (ver("aiTrack") > 0) {
            const auto t = ask("GetAiCfg").value;
            if (const char *k = t.contains("bSmartTrack") ? "bSmartTrack" : "aiTrack"; t.contains(QLatin1StringView(k)))
                a.tracks = t[QLatin1StringView(k)].toInt() != 0;
        }
    }
    if (!a.places)
        return a;
    const auto list = [&](const char *command, const char *key, QSet<int> *taken) {
        QList<Place> out;
        try {
            const auto all = http.read(QString::fromLatin1(command), which).value[QLatin1StringView(key)].toArray();
            for (const auto &v : all) {
                const QJsonObject o = v.toObject();
                if (o["enable"].toInt() != 1)
                    continue;
                const int id = o["id"].toInt();
                const QString name = o["name"].toString();
                out << Place{id, name.isEmpty() ? QString::number(id) : name};
                if (taken)
                    taken->insert(id);
            }
        } catch (const NvrHttp::Refused &) { // it can still be turned by hand
        }
        return out;
    };
    QSet<int> taken;
    a.saved = list("GetPtzPreset", "PtzPreset", &taken);
    if (ver("ptzPatrol") > 0) {
        QSet<int> used;
        a.patrols = list("GetPtzPatrol", "PtzPatrol", &used);
        // It names the places it has for them, used or not.
        const auto all = ask("GetPtzPatrol").value["PtzPatrol"].toArray();
        for (const auto &v : all)
            if (const int id = v.toObject()["id"].toInt(-1); id >= 0 && !used.contains(id) && a.freePatrol < 0)
                a.freePatrol = id;
    }
    for (int i = kFirst; i <= kLast && a.freeId < 0; ++i)
        if (!taken.contains(i))
            a.freeId = i;
    return a;
}

QString direction(int x, int y)
{
    const QString side = x < 0 ? QStringLiteral("Left") : x > 0 ? QStringLiteral("Right") : QString();
    return side + (y < 0 ? QStringLiteral("Down") : y > 0 ? QStringLiteral("Up") : QString());
}

static void control(NvrHttp &http, int channel, const QString &op, const QJsonObject &more = {})
{
    QJsonObject p = more;
    p["channel"] = channel;
    p["op"] = op;
    http.write(QStringLiteral("PtzCtrl"), p);
}

void move(NvrHttp &http, int channel, const QString &op, int speed) { control(http, channel, op, speed > 0 ? QJsonObject{{"speed", speed}} : QJsonObject()); }
void stop(NvrHttp &http, int channel) { control(http, channel, QStringLiteral("Stop")); }
void go(NvrHttp &http, int channel, int place) { control(http, channel, QStringLiteral("ToPos"), {{"id", place}}); }
void patrol(NvrHttp &http, int channel, int id, bool on) { control(http, channel, on ? QStringLiteral("StartPatrol") : QStringLiteral("StopPatrol"), {{"id", id}}); }

static void setPlace(NvrHttp &http, int channel, const Place &p, bool on)
{
    http.write(QStringLiteral("SetPtzPreset"), {{"PtzPreset", QJsonObject{{"channel", channel}, {"enable", on ? 1 : 0}, {"id", p.id}, {"name", p.name}}}});
}
void savePlace(NvrHttp &http, int channel, const Place &p) { setPlace(http, channel, p, true); }
void removePlace(NvrHttp &http, int channel, const Place &p) { setPlace(http, channel, p, false); }


void savePatrol(NvrHttp &http, int channel, int id, const QString &name, const QList<Place> &places, int seconds)
{
    QJsonArray stops;
    for (const Place &p : places.mid(0, 16)) // no more fit
        stops << QJsonObject{{"id", p.id}, {"dwellTime", qBound(1, seconds, 30)}, {"speed", 32}};
    http.write(QStringLiteral("SetPtzPatrol"), {{"PtzPatrol", QJsonObject{{"channel", channel}, {"enable", 1}, {"id", id}, {"running", 0}, {"name", name}, {"preset", stops}}}});
}
void removePatrol(NvrHttp &http, int channel, const Place &p)
{
    http.write(QStringLiteral("SetPtzPatrol"), {{"PtzPatrol", QJsonObject{{"channel", channel}, {"enable", 0}, {"id", p.id}, {"running", 0}, {"name", p.name}}}});
}

void focusAt(NvrHttp &http, int channel, int position)
{
    http.write(QStringLiteral("StartZoomFocus"), {{"ZoomFocus", QJsonObject{{"channel", channel}, {"op", "FocusPos"}, {"pos", position}}}});
}
void setAutoFocus(NvrHttp &http, int channel, bool on)
{
    http.write(QStringLiteral("SetAutoFocus"), {{"AutoFocus", QJsonObject{{"channel", channel}, {"disable", on ? 0 : 1}}}});
}

static void setGuard(NvrHttp &http, int channel, const QString &command, const QJsonObject &more)
{
    QJsonObject g = more;
    g["channel"] = channel;
    g["cmdStr"] = command;
    http.write(QStringLiteral("SetPtzGuard"), {{"PtzGuard", g}});
}
void setGuardHere(NvrHttp &http, int channel) { setGuard(http, channel, QStringLiteral("setPos"), {{"bSaveCurrentPos", 1}, {"benable", 1}}); }
void setGuard(NvrHttp &http, int channel, bool on) { setGuard(http, channel, QStringLiteral("setPos"), {{"benable", on ? 1 : 0}}); }
void goToGuard(NvrHttp &http, int channel) { setGuard(http, channel, QStringLiteral("toPos"), {}); }

void setTracking(NvrHttp &http, int channel, bool on)
{
    // Newer ones have a switch of its own, and keep in the other how they follow.
    const auto now = http.read(QStringLiteral("GetAiCfg"), {{"channel", channel}}).value;
    http.write(QStringLiteral("SetAiCfg"), {{"channel", channel}, {now.contains("bSmartTrack") ? QStringLiteral("bSmartTrack") : QStringLiteral("aiTrack"), on ? 1 : 0}});
}

}
