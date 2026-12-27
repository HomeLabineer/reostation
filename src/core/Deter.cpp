#include "Deter.h"

namespace deter {

Able read(NvrHttp &http, int channel)
{
    const QJsonObject can = http.abilities(channel);
    const auto ver = [&](const char *k) { return can[QLatin1StringView(k)].toObject()["ver"].toInt(); };
    Able a;
    a.siren = ver("supportAudioAlarm") > 0 || ver("alarmAudio") > 0;
    if (ver("floodLight") > 0 || ver("supportFLswitch") > 0)
        try {
            const QJsonObject l = http.read(QStringLiteral("GetWhiteLed"), {{"channel", channel}}).value["WhiteLed"].toObject();
            a.light = l.contains("state");
            a.lit = l["state"].toInt() == 1;
        } catch (const NvrHttp::Refused &) { // it only says it had one
        }
    return a;
}

void setLight(NvrHttp &http, int channel, bool on)
{
    http.write(QStringLiteral("SetWhiteLed"), {{"WhiteLed", QJsonObject{{"channel", channel}, {"state", on ? 1 : 0}}}});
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
