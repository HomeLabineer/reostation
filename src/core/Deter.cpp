// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Deter.h"
#include "Devices.h"

namespace deter {

// alone: only this camera is asked about, on purpose, so its battery may be used
static Able read(NvrHttp &http, int channel, const QJsonObject &can, bool alone)
{
    const auto ver = [&](const char *k) { return can[QLatin1StringView(k)].toObject()["ver"].toInt(); };
    Able a;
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

Able read(NvrHttp &http, int channel) { return read(http, channel, http.abilities(channel), true); }

QHash<int, Able> readAll(NvrHttp &http, const QList<int> &channels)
{
    QHash<int, Able> out;
    const QJsonArray can = http.allAbilities();
    for (int ch : channels)
        try {
            out[ch] = read(http, ch, can.at(devices::wire(ch)).toObject(), channels.size() == 1);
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
