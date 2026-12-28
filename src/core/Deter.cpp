// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Deter.h"
#include "Devices.h"

namespace deter {

std::optional<bool> talks(const QJsonArray &all, int channel)
{
    const QString key = QStringLiteral("talk");
    const auto has = [](const QJsonObject &can, const char *k) { return can[QLatin1StringView(k)].toObject()["ver"].toInt() > 0; };
    const QJsonObject can = all.at(devices::wire(channel)).toObject();
    if (can.contains(key))
        return has(can, "talk");
    // Recorders leave out what a camera can't do. But old firmware may leave this out for all of them, and
    // a camera with a loudspeaker may well be able to.
    const bool known = std::any_of(all.begin(), all.end(), [&](const QJsonValue &v) { return v.toObject().contains(key); });
    if (can.isEmpty() || !known || has(can, "supportAudioAlarm") || has(can, "alarmAudio") || has(can, "supportQuickReplyPlay"))
        return {};
    return false;
}

// alone: only this camera is asked about, on purpose, so its battery may be used
static Able read(NvrHttp &http, int channel, const QJsonArray &all, bool alone)
{
    const QJsonObject can = all.at(devices::wire(channel)).toObject();
    const auto ver = [&](const char *k) { return can[QLatin1StringView(k)].toObject()["ver"].toInt(); };
    Able a;
    a.talks = talks(all, channel);
    a.siren = ver("supportAudioAlarm") > 0 || ver("alarmAudio") > 0;
    if (!alone && (ver("battery") > 0 || ver("supportBattery") > 0)) { // a question would wake it up
        a.light = ver("floodLight") > 0 || ver("supportFLswitch") > 0;
        return a;
    }
    if (ver("supportQuickReplyPlay") > 0) {
        a.speaks = true;
        try {
            for (const auto &v : http.read(QStringLiteral("GetAudioFileList"), {{"channel", channel}}).value["AudioFileList"].toArray())
                if (const QJsonObject o = v.toObject(); o["id"].isDouble())
                    a.messages.append({o["id"].toInt(), o["fileName"].toString()});
        } catch (const NvrHttp::Refused &) {
            a.speaks = false;
        }
    }
    if (ver("floodLight") > 0 || ver("supportFLswitch") > 0)
        try {
            const QJsonObject l = http.read(QStringLiteral("GetWhiteLed"), {{"channel", channel}}).value["WhiteLed"].toObject();
            a.light = l.contains("state");
            a.lit = l["state"].toInt() == 1;
        } catch (const NvrHttp::Refused &) { // it only says it had one
        }
    return a;
}

Able read(NvrHttp &http, int channel) { return read(http, channel, http.allAbilities(), true); }

QHash<int, Able> readAll(NvrHttp &http, const QList<int> &channels)
{
    QHash<int, Able> out;
    const QJsonArray can = http.allAbilities();
    for (int ch : channels)
        try {
            out[ch] = read(http, ch, can, channels.size() == 1);
        } catch (const bc::Rejected &) {
            throw;
        } catch (const bc::Error &) {
        }
    return out;
}

void setLight(NvrHttp &http, int channel, bool on)
{
    http.write(QStringLiteral("SetWhiteLed"), {{"WhiteLed", QJsonObject{{"channel", channel}, {"state", on ? 1 : 0}}}});
}

void say(NvrHttp &http, int channel, int message)
{
    http.write(QStringLiteral("QuickReplyPlay"), {{"id", message}, {"channel", channel}});
}

void sound(NvrHttp &http, int channel)
{
    http.write(QStringLiteral("AudioAlarmPlay"), {{"channel", channel}, {"alarm_mode", "times"}, {"times", 3}});
}

void hush(NvrHttp &http, int channel)
{
    http.write(QStringLiteral("AudioAlarmPlay"), {{"channel", channel}, {"alarm_mode", "manul"}, {"manual_switch", 0}}); // its spelling
}

}
