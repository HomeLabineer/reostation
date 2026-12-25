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
    if (!a.places)
        return a;
    const QJsonObject which{{"channel", channel}};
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
    if (ver("ptzPatrol") > 0)
        a.patrols = list("GetPtzPatrol", "PtzPatrol", nullptr);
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

}
