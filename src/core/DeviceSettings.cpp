// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "DeviceSettings.h"
#include "Devices.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QRegularExpression>
#include <QThread>

namespace device {

static QString tr(const char *s) { return QCoreApplication::translate("DeviceSettings", s); }

QJsonValue at(const QJsonValue &root, const QString &path)
{
    QJsonValue v = root;
    if (!path.isEmpty())
        for (const QString &p : path.split(u'.'))
            v = v.toObject().value(p);
    return v;
}

static QJsonObject with(QJsonObject o, const QString &path, const QJsonValue &v)
{
    const qsizetype dot = path.indexOf(u'.');
    if (dot < 0) {
        o[path] = v;
    } else {
        const QString first = path.left(dot);
        o[first] = with(o.value(first).toObject(), path.mid(dot + 1), v);
    }
    return o;
}

QString hoursOf(const QString &t)
{
    if (t.size() != 168)
        return QStringLiteral("days");
    const QString day = t.left(24);
    for (int d = 1; d < 7; ++d)
        if (QStringView(t).mid(d * 24, 24) != day)
            return QStringLiteral("days");
    if (!day.contains(u'1'))
        return {};
    if (!day.contains(u'0'))
        return QStringLiteral("0-24");
    int from = -1, to = -1, starts = 0;
    for (int h = 0; h < 24; ++h) {
        const bool on = day[h] == u'1', before = day[(h + 23) % 24] == u'1';
        if (on && !before) {
            from = h;
            ++starts;
        }
        if (!on && before)
            to = h;
    }
    return starts == 1 ? QStringLiteral("%1-%2").arg(from).arg(to == 0 ? 24 : to) : QStringLiteral("days");
}

QString tableOf(const QString &hours)
{
    if (hours.size() == 168)
        return hours;
    QString day(24, u'0');
    if (!hours.isEmpty()) {
        const int from = hours.section(u'-', 0, 0).toInt(), to = hours.section(u'-', 1).toInt();
        for (int h = 0; h < 24; ++h)
            if (from < to ? h >= from && h < to : h >= from || h < to)
                day[h] = u'1';
    }
    return day.repeated(7);
}

// ---- What is offered -------------------------------------------------------------------------

struct Want {
    const char *path, *label;
    const char *ability = nullptr; // hidden when the camera lacks it
    const char *hint = nullptr;
    const char *risk = nullptr;
    bool riskOnlyOff = false;
    Field::Kind kind = Field::Info; // Info: whatever the range says
};

static Group group(const char *title, const char *command, const char *key, Group::Style style, std::initializer_list<Want> wants)
{
    Group g;
    g.title = tr(title);
    g.command = QString::fromLatin1(command);
    g.key = QString::fromLatin1(key);
    g.style = style;
    for (const Want &w : wants) {
        Field f;
        f.path = QString::fromLatin1(w.path);
        f.label = tr(w.label);
        f.hint = w.hint ? tr(w.hint) : QString();
        f.risk = w.risk ? tr(w.risk) : QString();
        f.riskOnlyOff = w.riskOnlyOff;
        f.kind = w.kind;
        if (w.ability)
            f.choices = {{QString::fromLatin1(w.ability), {}}}; // until describe() has looked at it
        g.fields << f;
    }
    return g;
}

static QList<Group> cameraGroups()
{
    static const char *stops = "This camera's video will pause for a moment.";
    QList<Group> all{
        group("Name and on-screen text", "Osd", "Osd", Group::Whole, {
            {"osdChannel.name", "Camera name", "osd"},
            {"osdChannel.enable", "Show camera name on video", "osd", "The name becomes a permanent part of every recording."},
            {"osdChannel.pos", "Name position", "osd"},
            {"osdTime.enable", "Show date and time on video", "osd", nullptr, "New recordings won't show the date and time.", true},
            {"osdTime.pos", "Date and time position", "osd"},
            {"watermark", "Show Reolink logo", "waterMark"}}),
        group("Picture", "Image", "Image", Group::Whole, {
            {"bright", "Brightness", "ispBright"}, {"contrast", "Contrast", "ispContrast"}, {"saturation", "Color intensity", "ispSatruation"},
            {"hue", "Hue", "ispHue"}, {"sharpen", "Sharpness", "ispSharpen"}}),
        group("Picture", "Isp", "Isp", Group::Whole, {
            {"dayNight", "Day/night mode", "ispDayNight"},
            {"dayNightThreshold", "Night mode threshold", "ispDayNight", "Higher values switch to black and white while it's still brighter outside."},
            {"exposure", "Exposure", "ispExposureMode"}, {"hdr", "HDR"}, {"backLight", "Backlight", "ispBackLight"},
            {"antiFlicker", "Flicker reduction", "ispAntiFlick"}, {"nr3d", "Noise reduction", "isp3Dnr"},
            {"mirroring", "Flip horizontally", "ispMirror"}, {"rotation", "Flip vertically", "ispFlip"}}),
        group("Clear video", "Enc", "Enc", Group::Whole, {
            {"mainStream.size", "Resolution", "enc", nullptr, stops}, {"mainStream.frameRate", "Frames per second", "enc", nullptr, stops},
            {"mainStream.bitRate", "Bitrate", "enc", "Higher values look better but use more storage.", stops},
            {"audio", "Record sound", "enc", nullptr, "New recordings from this camera will have no sound.", true}}),
        group("Fluent video", "Enc", "Enc", Group::Whole, {
            {"subStream.size", "Resolution", "enc", nullptr, stops}, {"subStream.frameRate", "Frames per second", "enc", nullptr, stops},
            {"subStream.bitRate", "Bitrate", "enc", nullptr, stops}}),
        group("Lights", "IrLights", "IrLights", Group::Parts, {{"state", "Infrared lights", "ledControl"}}),
        group("Lights", "WhiteLed", "WhiteLed", Group::Parts, {
            {"mode", "Floodlight at night", "floodLight"}, {"bright", "Floodlight brightness", "supportFLBrightness"},
            {"LightingSchedule.StartHour", "Floodlight schedule: start", "supportFLSchedule", "Only used when the floodlight is set to a schedule."},
            {"LightingSchedule.EndHour", "Floodlight schedule: end", "supportFLSchedule"},
            {"wlAiDetectType.people", "Turn on for people", "floodLight"}, {"wlAiDetectType.vehicle", "Turn on for vehicles", "floodLight"},
            {"wlAiDetectType.dog_cat", "Turn on for animals", "floodLight"}}),
        group("Lights", "PowerLed", "PowerLed", Group::Leaves, {{"state", "Status light", "ledControl"}, {"eDoorbellLightState", "Doorbell button light", "supportDoorbellLight"}}),
        group("Detection", "MdAlarm", "MdAlarm", Group::Leaves, {{"newSens.sensDef", "Motion sensitivity", "supportMd", "Higher values pick up smaller movements."}}),
    };
    const struct { const char *type, *ability, *sens, *stay; } kinds[] = {
        {"people", "supportAiPeople", "People: sensitivity", "People: detection delay (seconds)"},
        {"vehicle", "supportAiVehicle", "Vehicles: sensitivity", "Vehicles: detection delay (seconds)"},
        {"dog_cat", "supportAiDogCat", "Animals: sensitivity", "Animals: detection delay (seconds)"}};
    for (const auto &k : kinds) {
        Group g = group("Detection", "AiAlarm", "AiAlarm", Group::Leaves, {{"sensitivity", k.sens, k.ability}, {"stay_time", k.stay, k.ability}});
        g.aiType = QString::fromLatin1(k.type);
        all << g;
    }
    // Drawn on the picture, see ZoneEditor.
    all << group("Doorbell", "AutoReply", "AutoReply", Group::Leaves, {
        {"fileId", "Automatic reply", "supportAutoReply", "Plays this message if no one answers the doorbell."},
        {"timeout", "Reply delay (seconds)", "supportAutoReply"}});
    all << group("Detection zones", "MdAlarm", "MdAlarm", Group::Leaves, {{"scope.table", "Motion", "supportMd", nullptr, nullptr, false, Field::Zone}});
    const struct { const char *type, *ability, *label; } zones[] = {
        {"people", "supportAiPeople", "People"}, {"vehicle", "supportAiVehicle", "Vehicles"}, {"dog_cat", "supportAiDogCat", "Animals"}};
    for (const auto &z : zones) {
        Group g = group("Detection zones", "AiAlarm", "AiAlarm", Group::Leaves, {{"scope.area", z.label, z.ability, nullptr, nullptr, false, Field::Zone}});
        g.aiType = QString::fromLatin1(z.type);
        all << g;
    }
    all << group("Privacy masks", "Mask", "Mask", Group::Whole, {
        {"enable", "Use privacy masks", "mask"},
        {"area", "Masked areas", "mask", nullptr, "Masked areas are hidden in live video and all new recordings. You can't recover what's behind a mask later.", false, Field::Masks}});
    all << group("Recording", "RecV20", "Rec", Group::Whole, {
               {"scheduleEnable", "Record this camera", "recSchedule", nullptr, "The recorder will stop recording this camera.", true},
               {"postRec", "Recording time after motion stops", "recCfg"},
               {"schedule.table.*", "Record", "recSchedule", nullptr, "Nothing will be recorded during the hours you remove."}})
        << group("Alerts", "PushV20", "Push", Group::Parts, {{"scheduleEnable", "Phone notifications"}, {"schedule.table.*", "Phone"}})
        << group("Alerts", "EmailV20", "Email", Group::Parts, {{"scheduleEnable", "Email alerts"}, {"schedule.table.*", "Email"}})
        << group("Alerts", "FtpV20", "Ftp", Group::Parts, {{"scheduleEnable", "FTP uploads"}, {"schedule.table.*", "FTP"}})
        << group("Alerts", "BuzzerAlarmV20", "Buzzer", Group::Parts, {{"scheduleEnable", "Beep on the recorder"}, {"schedule.table.*", "Beep"}})
        << group("Alerts", "AudioAlarmV20", "Audio", Group::Parts, {
               {"enable", "Camera siren", "supportAudioAlarm"}, {"schedule.table.*", "Siren", "supportAudioAlarm"}});
    return all;
}

static QList<Group> recorderGroups()
{
    static const char *kAddressRisk = "The recorder's address will change. You'll need to update everything that connects to it, such as ReoStation and Home Assistant. If the address is wrong, you can only fix it with a monitor and mouse connected to the recorder.";
    static const char *others = "Other programs that use this, such as Home Assistant, will lose access to your cameras.";
    QList<Group> all{
        group("Recording", "RecV20", "Rec", Group::Parts, {
            {"enable", "Record cameras", nullptr, "Turns recording on or off for all cameras.", "The recorder will stop recording all cameras.", true},
            {"packTime", "Recording file length"}}),
        group("Clock", "Time", "", Group::Whole, {
            {"Time.timeZone", "Time zone", nullptr, nullptr, "New recordings will use the new time. Older ones keep their original time."},
            {"Dst.enable", "Daylight saving time", nullptr, nullptr, "New recordings will use the new time. Older ones keep their original time."},
            {"Time.timeFmt", "Date format"}, {"Time.hourFmt", "Time format"}}),
        group("Clock", "Ntp", "Ntp", Group::Whole, {{"enable", "Set the clock automatically"}, {"server", "Time server"}, {"interval", "Time check interval (minutes)"}}),
        group("Email alerts", "EmailV20", "Email", Group::Parts, {
            {"enable", "Email alerts"}, {"smtpServer", "Mail server"}, {"smtpPort", "Port"}, {"ssl", "Encrypt the connection"},
            {"userName", "From address"}, {"password", "Password", nullptr, nullptr, nullptr, false, Field::Secret}, {"nickName", "From name"},
            {"addr1", "To"}, {"addr2", "Additional recipient"}, {"addr3", "Additional recipient"}, {"interval", "Minimum time between emails"}}),
        group("FTP uploads", "FtpV20", "Ftp", Group::Parts, {
            {"enable", "Upload recordings"}, {"server", "Server"}, {"port", "Port"}, {"anonymous", "Allow anonymous uploads"},
            {"userName", "Username"}, {"password", "Password", nullptr, nullptr, nullptr, false, Field::Secret}, {"remoteDir", "Folder"}, {"maxSize", "Maximum file size (MB)"}}),
        group("Other alerts", "PushV20", "Push", Group::Parts, {{"enable", "Phone notifications"}}),
        group("Other alerts", "BuzzerAlarmV20", "Buzzer", Group::Parts, {
            {"enable", "Beep on detections"}, {"diskErrorAlert", "Beep when a disk fails"}, {"diskFullAlert", "Beep when disks are full"},
            {"nvrDisconnectAlert", "Beep if the network connection drops"}, {"ipConflictAlert", "Beep if another device uses the same IP address"}}),
        group("Maintenance", "AutoMaint", "AutoMaint", Group::Whole, {
            {"enable", "Restart automatically", nullptr, "Recording stops for about two minutes during each restart."},
            {"weekDay", "Restart day"}, {"hour", "Restart time"}}),
        group("Maintenance", "AutoUpgrade", "AutoUpgrade", Group::Whole, {{"enable", "Install firmware updates automatically"}}),
        group("Network", "LocalLink", "LocalLink", Group::Whole, {
            {"type", "IP address assignment", nullptr, nullptr, kAddressRisk},
            {"static.ip", "IP address", nullptr, nullptr, kAddressRisk, false, Field::Address},
            {"static.mask", "Subnet mask", nullptr, nullptr, kAddressRisk, false, Field::Address},
            {"static.gateway", "Router", nullptr, nullptr, kAddressRisk, false, Field::Address},
            {"dns.auto", "Get DNS servers from the router"},
            {"dns.dns1", "Primary DNS server", nullptr, nullptr, nullptr, false, Field::Address}, {"dns.dns2", "Secondary DNS server", nullptr, nullptr, nullptr, false, Field::Address}}),
        group("Network", "P2p", "P2p", Group::Whole, {
            {"enable", "Allow remote access through Reolink", nullptr, "Lets the Reolink app connect when you're away from home.", "The Reolink app won't be able to connect when you're away from home.", true}}),
        group("Network", "Upnp", "Upnp", Group::Whole, {
            {"enable", "Open router ports automatically (UPnP)", nullptr, "Leave this off for better security. Turning it on can expose the recorder to the internet."}}),
        group("Network", "NetPort", "NetPort", Group::Whole, {
            {"rtspEnable", "RTSP", nullptr, "Lets other programs, such as Home Assistant, stream your video.", others, true}, {"rtspPort", "RTSP port", nullptr, nullptr, others},
            {"onvifEnable", "ONVIF", nullptr, "Lets software from other brands find your cameras.", others, true}, {"onvifPort", "ONVIF port", nullptr, nullptr, others},
            {"rtmpEnable", "RTMP", nullptr, nullptr, others, true}, {"rtmpPort", "RTMP port", nullptr, nullptr, others},
            {"httpEnable", "Unencrypted web access (HTTP)", nullptr, "Encrypted access (HTTPS) stays on because ReoStation needs it.", others, true}}),
    };
    for (Group &g : all)
        g.wide = true;
    return all;
}

// ---- From the device's answer to fields -------------------------------------------------------

static bool hasAbility(const QJsonObject &abilities, const QString &name)
{
    return abilities.isEmpty() || abilities.value(name).toObject().value(QStringLiteral("ver")).toInt() > 0;
}

static QString zoneText(int seconds) // the recorder counts westwards
{
    const int m = qAbs(seconds) / 60;
    return QStringLiteral("UTC%1%2:%3").arg(seconds > 0 ? QStringLiteral("−") : QStringLiteral("+")).arg(m / 60, 2, 10, QLatin1Char('0')).arg(m % 60, 2, 10, QLatin1Char('0'));
}

static QString choiceText(const QString &command, const QString &path, const QJsonValue &v)
{
    static const QHash<QString, const char *> words{
        {QStringLiteral("Auto"), "Automatic"}, {QStringLiteral("Color"), "Always color"}, {QStringLiteral("Black&White"), "Always black and white"},
        {QStringLiteral("LowNoise"), "Less noise"}, {QStringLiteral("Anti-Smearing"), "Less motion blur"},
        {QStringLiteral("BackLightControl"), "Brighten the foreground"}, {QStringLiteral("DynamicRangeControl"), "Balance light and dark areas"},
        {QStringLiteral("Upper Left"), "Top left"}, {QStringLiteral("Top Center"), "Top center"}, {QStringLiteral("Upper Right"), "Top right"},
        {QStringLiteral("Lower Left"), "Bottom left"}, {QStringLiteral("Bottom Center"), "Bottom center"}, {QStringLiteral("Lower Right"), "Bottom right"},
        {QStringLiteral("50HZ"), "50 Hz"}, {QStringLiteral("60HZ"), "60 Hz"}, {QStringLiteral("Other"), "Outdoors"}};
    if (path == u"eDoorbellLightState") {
        const QString s = v.toString();
        return s == u"KeepOff" ? tr("Always off") : s == u"KeepOn" ? tr("Always on") : s == u"On" ? tr("On at night only") : s == u"Off" ? tr("Automatic") : s;
    }
    if (path.endsWith(u"bitRate"))
        return QStringLiteral("%1 kbit/s").arg(v.toInt());
    if (path == u"hdr")
        return v.toInt() == 0 ? tr("Off") : v.toInt() == 1 ? tr("Automatic") : tr("On");
    if (path.endsWith(u"size"))
        return v.toString().replace(u'*', QStringLiteral(" × "));
    if (v.isString() && command != u"Time")
        if (const char *w = words.value(v.toString()))
            return tr(w);
    return v.isString() ? v.toString() : QString::number(v.toInt());
}

// The entries of an encoding range are shared by all cameras; a bit per camera says whose they are.
static QList<QJsonObject> encodings(const QJsonObject &range, int channel)
{
    QList<QJsonObject> out;
    const auto list = range.value(QStringLiteral("Enc")).toArray();
    for (const auto &e : list)
        if (const auto bits = e.toObject().value(QStringLiteral("chnBit")); bits.isUndefined() || (devices::wire(channel) < 63 && (bits.toInteger() >> devices::wire(channel)) & 1))
            out << e.toObject();
    return out;
}

static QJsonObject encoding(const QJsonObject &range, int channel, const QString &stream, const QString &mainSize, const QString &size)
{
    for (const auto &e : encodings(range, channel))
        if (e.value(QStringLiteral("mainStream")).toObject().value(QStringLiteral("size")) == mainSize
            && (stream == u"mainStream" || e.value(stream).toObject().value(QStringLiteral("size")) == size))
            return e.value(stream).toObject();
    return {};
}

static void addChoice(Field &f, const QString &command, const QJsonValue &v)
{
    for (const auto &c : std::as_const(f.choices))
        if (c.first == v)
            return;
    f.choices << std::pair(v, choiceText(command, f.path, v));
}

static bool fillField(Field &f, const Group &g, const QJsonValue &range, const QJsonObject &ranges, const QJsonObject &body, const QJsonObject &abilities)
{
    if (f.kind == Field::Address)
        return f.value.isString();
    if (g.command == u"LocalLink" && f.path == u"type") {
        f.kind = Field::Choice;
        f.choices = {{QStringLiteral("DHCP"), tr("Automatic (DHCP)")}, {QStringLiteral("Static"), tr("Manual (static IP)")}};
        return true;
    }
    if (g.command == u"AutoMaint" && f.path == u"weekDay") {
        f.kind = Field::Choice;
        f.choices = {{QStringLiteral("Everyday"), tr("Every day")}};
        for (const char *d : {"Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"})
            f.choices << std::pair(QJsonValue(QString::fromLatin1(d)), tr(d));
        return true;
    }
    if (g.command == u"AutoMaint" && f.path == u"hour") {
        f.kind = Field::Choice;
        for (int h = 0; h < 24; ++h)
            f.choices << std::pair(QJsonValue(h), QStringLiteral("%1:%2").arg(h, 2, 10, QLatin1Char('0')).arg(body.value(QStringLiteral("min")).toInt(), 2, 10, QLatin1Char('0')));
        return true;
    }
    if (g.command == u"AutoReply" && f.path == u"fileId")
        return true; // see replies()
    if (g.command == u"AutoReply" && f.path == u"timeout") {
        f.kind = Field::Number; // the device names no limits
        f.min = 1;
        f.max = qMax(60, f.value.toInt());
        return true;
    }
    if (f.kind == Field::Secret) {
        f.maxLength = range.toObject().value(QStringLiteral("maxLen")).toInt(127);
        f.value = QString(); // never shown; empty means unchanged
        return true;
    }
    const auto choose = [&](std::initializer_list<std::pair<int, const char *>> all) {
        f.kind = Field::Choice;
        for (const auto &[v, text] : all)
            f.choices << std::pair(QJsonValue(v), tr(text));
    };
    if (f.path == u"Time.timeZone") {
        f.kind = Field::Choice;
        const int lo = range.toObject().value(QStringLiteral("min")).toInt(), hi = range.toObject().value(QStringLiteral("max")).toInt();
        for (int s = hi; s >= lo; s -= 1800)
            f.choices << std::pair(QJsonValue(s), zoneText(s));
    } else if (f.path == u"Time.hourFmt") {
        choose({{0, "24-hour clock"}, {1, "12-hour clock"}});
    } else if (g.command == u"WhiteLed" && f.path == u"mode") {
        choose({{0, "Off"}});
        if (hasAbility(abilities, QStringLiteral("supportFLIntelligent")))
            f.choices << std::pair(QJsonValue(1), tr("When something is detected"));
        if (hasAbility(abilities, QStringLiteral("supportFLSchedule")))
            f.choices << std::pair(QJsonValue(3), tr("On a schedule"));
        if (hasAbility(abilities, QStringLiteral("supportFLKeepOn")))
            f.choices << std::pair(QJsonValue(2), tr("All night"));
    } else if (f.path.startsWith(u"LightingSchedule.")) {
        f.kind = Field::Choice;
        for (int h = 0; h < 24; ++h)
            f.choices << std::pair(QJsonValue(h), QStringLiteral("%1:00").arg(h, 2, 10, QLatin1Char('0')));
        const int minute = at(body, QString(f.path).replace(QStringLiteral("Hour"), QStringLiteral("Min"))).toInt();
        if (minute) // a time this list can't show: leave it alone
            return false;
    } else if (g.command == u"Enc" && f.path.contains(u'.')) {
        f.kind = Field::Choice;
        const QString stream = f.path.section(u'.', 0, 0), what = f.path.section(u'.', 1);
        const QString mainSize = at(body, QStringLiteral("mainStream.size")).toString();
        if (what == u"size") {
            for (const auto &e : encodings(ranges, g.channel))
                if (stream == u"mainStream" || e.value(QStringLiteral("mainStream")).toObject().value(QStringLiteral("size")) == mainSize)
                    addChoice(f, g.command, e.value(stream).toObject().value(QStringLiteral("size")));
        } else {
            const auto list = encoding(ranges, g.channel, stream, mainSize, at(body, stream + QStringLiteral(".size")).toString()).value(what).toArray();
            for (const auto &v : list)
                addChoice(f, g.command, v);
        }
        if (f.choices.isEmpty())
            return false;
    } else if (range == QStringLiteral("boolean") || (range.isUndefined() && (f.value == 0 || f.value == 1))) {
        f.kind = Field::Switch;
    } else if (range.isArray()) {
        f.kind = Field::Choice;
        const auto list = range.toArray();
        for (const auto &v : list)
            if (v.toString() != u"Other Configuration") // a place picked by hand; kept if it is set
                addChoice(f, g.command, v);
        if (f.choices.isEmpty())
            return false;
        if (f.choices.size() == 2 && f.choices[0].first == QStringLiteral("On") && f.choices[1].first == QStringLiteral("Off"))
            f.choices = {{QStringLiteral("On"), tr("On")}, {QStringLiteral("Off"), tr("Off")}};
    } else if (range.isObject() && range.toObject().contains(QStringLiteral("maxLen"))) {
        f.kind = Field::Text;
        f.maxLength = range.toObject().value(QStringLiteral("maxLen")).toInt();
    } else if (range.isObject() && range.toObject().contains(QStringLiteral("max"))) {
        f.kind = Field::Number;
        f.min = range.toObject().value(QStringLiteral("min")).toInt();
        f.max = range.toObject().value(QStringLiteral("max")).toInt();
        if (f.max <= f.min)
            return false;
    } else {
        return false;
    }
    if (f.kind == Field::Choice)
        addChoice(f, g.command, f.value); // what is set now is always in the list
    if (f.path == u"newSens.sensDef") // the device counts the other way
        f.value = f.min + f.max - f.value.toInt();
    return true;
}

static QString tableName(const QString &k)
{
    static const QHash<QString, const char *> names{{QStringLiteral("TIMING"), "all the time"}, {QStringLiteral("MD"), "for any motion"}, {QStringLiteral("AI_PEOPLE"), "for people"},
        {QStringLiteral("AI_VEHICLE"), "for vehicles"}, {QStringLiteral("AI_DOG_CAT"), "for animals"}, {QStringLiteral("VISITOR"), "when the doorbell rings"}, {QStringLiteral("AI_FACE"), "for faces"},
        {QStringLiteral("AI_PACKAGE"), "for packages"}};
    const char *n = names.value(k);
    return n ? tr(n) : QString();
}

// A camera that watches everything may answer with nothing at all. Null if it makes no sense.
static QJsonValue zoneOf(const QJsonValue &v, int columns, int rows)
{
    const qsizetype cells = qsizetype(columns) * rows;
    const QString s = v.toString();
    if (columns < 2 || rows < 2 || cells > 100000)
        return {};
    if (s.isEmpty())
        return QString(cells, u'1');
    if (s.size() != cells || s.count(u'0') + s.count(u'1') != cells)
        return {};
    return s;
}

static QJsonArray masksOf(const QJsonValue &v)
{
    QJsonArray out;
    for (const auto &one : v.toArray()) {
        const QJsonObject b = one.toObject().value(QStringLiteral("block")).toObject(), s = one.toObject().value(QStringLiteral("screen")).toObject();
        const double w = s.value(QStringLiteral("width")).toDouble(), h = s.value(QStringLiteral("height")).toDouble();
        const double bw = b.value(QStringLiteral("width")).toDouble(), bh = b.value(QStringLiteral("height")).toDouble();
        if (w > 0 && h > 0 && bw > 0 && bh > 0)
            out << QJsonArray{b.value(QStringLiteral("x")).toDouble() / w, b.value(QStringLiteral("y")).toDouble() / h, bw / w, bh / h};
    }
    return out;
}

static bool sameMasks(const QJsonArray &a, const QJsonArray &b)
{
    if (a.size() != b.size())
        return false;
    // In any order, each only once, and to within what rounding does.
    QList<QJsonValue> left(b.begin(), b.end());
    for (const auto &x : a) {
        const auto same = std::find_if(left.begin(), left.end(), [&](const QJsonValue &y) {
            for (int i = 0; i < 4; ++i)
                if (qAbs(x.toArray()[i].toDouble() - y.toArray()[i].toDouble()) > 0.008)
                    return false;
            return true;
        });
        if (same == left.end())
            return false;
        left.erase(same);
    }
    return true;
}

Group describe(const Group &wanted, const QJsonObject &value, const QJsonObject &range, const QJsonObject &abilities)
{
    Group g = wanted;
    g.fields.clear();
    const QJsonObject body = g.key.isEmpty() ? value : value.value(g.key).toObject();
    for (Field f : wanted.fields) {
        if (!f.choices.isEmpty() && !g.wide && !hasAbility(abilities, f.choices[0].first.toString()))
            continue;
        f.choices.clear();
        if (f.path.endsWith(u".*")) {
            const QString base = f.path.chopped(2);
            const QJsonObject tables = at(body, base).toObject();
            for (const char *k : {"TIMING", "MD", "AI_PEOPLE", "AI_VEHICLE", "AI_DOG_CAT", "AI_PACKAGE", "AI_FACE", "VISITOR"}) {
                const QString key = QString::fromLatin1(k);
                if (!tables.value(key).isString())
                    continue;
                Field t = f;
                t.kind = Field::Hours;
                t.path = base + u'.' + key;
                t.label = tr("%1 %2").arg(f.label, tableName(key));
                const QString table = tables.value(key).toString();
                t.value = hoursOf(table);
                if (t.value.toString() == u"days" && table.size() == 168)
                    t.value = table;
                g.fields << t;
            }
            continue;
        }
        f.value = at(body, f.path);
        f.idle = f.path == u"newSens.sensDef" && body.contains(QStringLiteral("useNewSens")) && !body.value(QStringLiteral("useNewSens")).toInt();
        if (f.kind == Field::Zone) {
            const QJsonObject scope = body.value(QStringLiteral("scope")).toObject();
            f.columns = scope.value(QStringLiteral("cols")).toInt();
            f.rows = scope.value(QStringLiteral("rows")).toInt();
            f.value = zoneOf(f.value, f.columns, f.rows);
            if (f.value.isString())
                g.fields << f;
            continue;
        }
        if (f.kind == Field::Masks) {
            f.max = at(range.value(g.key), QStringLiteral("maxAreas")).toInt(4);
            const QJsonObject screen = f.value.toArray().first().toObject().value(QStringLiteral("screen")).toObject();
            f.columns = screen.value(QStringLiteral("width")).toInt();
            f.rows = screen.value(QStringLiteral("height")).toInt();
            f.value = masksOf(f.value);
            g.fields << f;
            continue;
        }
        if (f.value.isUndefined() || f.value.isNull())
            continue;
        if (fillField(f, g, at(g.key.isEmpty() ? QJsonValue(range) : range.value(g.key), f.path), range, body, abilities))
            g.fields << f;
    }
    return g;
}

// ---- Saving ----------------------------------------------------------------------------------

static QJsonValue raw(const Group &g, const QString &path, const QJsonValue &v)
{
    for (const Field &f : g.fields)
        if (f.path == path) {
            if (path == u"newSens.sensDef")
                return f.min + f.max - v.toInt();
            if (f.kind == Field::Hours)
                return tableOf(v.toString());
            if (f.kind == Field::Masks) {
                const int w = f.columns > 0 ? f.columns : 1280, h = f.rows > 0 ? f.rows : 720;
                QJsonArray out;
                for (const auto &one : v.toArray()) {
                    const QJsonArray r = one.toArray();
                    const int x = qBound(0, qRound(r[0].toDouble() * w), w - 1), y = qBound(0, qRound(r[1].toDouble() * h), h - 1);
                    out << QJsonObject{{"screen", QJsonObject{{"width", w}, {"height", h}}},
                                       {"block", QJsonObject{{"x", x}, {"y", y}, {"width", qBound(1, qRound(r[2].toDouble() * w), w - x)}, {"height", qBound(1, qRound(r[3].toDouble() * h), h - y)}}}};
                }
                return out;
            }
        }
    return v;
}

QJsonObject request(const Group &g, const QJsonObject &now, const Changes &changes, const QJsonObject &range)
{
    const QJsonObject before = g.key.isEmpty() ? now : now.value(g.key).toObject();
    QJsonObject body = before;
    for (auto c = changes.begin(); c != changes.end(); ++c)
        body = with(body, c.key(), raw(g, c.key(), c.value()));
    if (g.command == u"Enc")
        for (const QString &stream : {QStringLiteral("mainStream"), QStringLiteral("subStream")}) {
            const bool own = changes.contains(stream + QStringLiteral(".size"));
            if (!own && !changes.contains(QStringLiteral("mainStream.size")))
                continue;
            // Another size comes with its own rates; ones it doesn't have go to its usual ones.
            QJsonObject s = body.value(stream).toObject();
            const QString mainSize = at(body, QStringLiteral("mainStream.size")).toString();
            QJsonObject e = encoding(range, g.channel, stream, mainSize, s.value(QStringLiteral("size")).toString());
            if (e.isEmpty()) // this small size doesn't go with the new large one
                for (const auto &x : encodings(range, g.channel))
                    if (e.isEmpty() && at(x, QStringLiteral("mainStream.size")).toString() == mainSize)
                        e = x.value(stream).toObject();
            for (const char *k : {"size", "width", "height"})
                if (e.contains(QLatin1StringView(k)))
                    s[QLatin1StringView(k)] = e.value(QLatin1StringView(k));
            for (const char *k : {"bitRate", "frameRate", "vType", "profile"}) {
                const auto allowed = e.value(QLatin1StringView(k)).toArray();
                if (allowed.isEmpty() || allowed.contains(s.value(QLatin1StringView(k))))
                    continue;
                const auto usual = e.value(QStringLiteral("default")).toObject().value(QLatin1StringView(k));
                s[QLatin1StringView(k)] = usual.isUndefined() ? allowed.first() : usual;
            }
            const auto gop = e.value(QStringLiteral("gop")).toObject();
            if (!gop.isEmpty())
                s[QStringLiteral("gop")] = qBound(gop.value(QStringLiteral("min")).toInt(), s.value(QStringLiteral("gop")).toInt(), gop.value(QStringLiteral("max")).toInt());
            body[stream] = s;
        }

    if (g.style != Group::Whole) {
        QJsonObject part;
        for (auto c = changes.begin(); c != changes.end(); ++c) {
            const QString first = c.key().section(u'.', 0, 0);
            if (g.style == Group::Leaves)
                part = with(part, c.key(), raw(g, c.key(), c.value()));
            else
                part[first] = body.value(first);
        }
        if (g.command == u"AutoReply" && changes.contains(QStringLiteral("fileId"))) {
            const bool on = changes.value(QStringLiteral("fileId")).toInt() >= 0;
            part[QStringLiteral("enable")] = on ? 1 : 0;
            if (!on)
                part.remove(QStringLiteral("fileId"));
        }
        if (g.command == u"MdAlarm" && changes.contains(QStringLiteral("newSens.sensDef")))
            part[QStringLiteral("useNewSens")] = 1;
        for (const Field &f : g.fields)
            if (f.kind == Field::Zone && changes.contains(f.path)) {
                QJsonObject scope = part.value(QStringLiteral("scope")).toObject();
                scope[QStringLiteral("cols")] = f.columns;
                scope[QStringLiteral("rows")] = f.rows;
                part[QStringLiteral("scope")] = scope;
            }
        if (!g.aiType.isEmpty())
            part[QStringLiteral("ai_type")] = g.aiType;
        body = part;
    }
    // Some answers name camera 0 whichever was asked about, so the camera is always put in anew.
    if (g.command == u"LocalLink") // the rest is for reading
        body = QJsonObject{{QStringLiteral("type"), body.value(QStringLiteral("type"))}, {QStringLiteral("static"), body.value(QStringLiteral("static"))}, {QStringLiteral("dns"), body.value(QStringLiteral("dns"))}};
    if (g.wide) {
        if (g.style == Group::Parts)
            body.remove(QStringLiteral("schedule"));
    } else if (before.contains(QStringLiteral("schedule"))) {
        QJsonObject s = body.value(QStringLiteral("schedule")).toObject();
        s[QStringLiteral("channel")] = g.channel;
        body[QStringLiteral("schedule")] = s;
    } else {
        body[QStringLiteral("channel")] = g.channel;
    }
    return g.key.isEmpty() ? body : QJsonObject{{g.key, body}};
}

static bool kept(const Group &g, const Field &f, const QJsonObject &body, const QJsonValue &wanted)
{
    const QJsonValue now = at(body, f.path);
    if (g.command == u"AutoReply" && f.path == u"fileId" && wanted.toInt() < 0)
        return !body.value(QStringLiteral("enable")).toInt();
    if (f.kind == Field::Zone)
        return zoneOf(now, f.columns, f.rows) == wanted;
    if (f.kind == Field::Masks) // boxes that stay behind but are switched off hide nothing
        return sameMasks(masksOf(now), wanted.toArray()) || (wanted.toArray().isEmpty() && !body.value(QStringLiteral("enable")).toInt());
    return now == raw(g, f.path, wanted);
}

static bool needsCamera(const Group &g) { return !g.wide || g.command.endsWith(u"V20"); }

static QJsonObject question(const Group &g)
{
    // A recorder's web service can fall over when a command that wants a camera is sent without one.
    QJsonObject p;
    if (needsCamera(g))
        p[QStringLiteral("channel")] = g.channel;
    if (!g.aiType.isEmpty())
        p[QStringLiteral("ai_type")] = g.aiType;
    return p;
}

static void pause(int ms)
{
    if (!NvrHttp::standIn)
        QThread::msleep(ulong(ms));
}

// The messages a doorbell can answer with. They are recorded in the Reolink app.
static void replies(NvrHttp &http, Group &g, const QJsonObject &now)
{
    QJsonArray all;
    try {
        all = http.read(QStringLiteral("GetAudioFileList"), {{"channel", g.channel}}).value.value(QStringLiteral("AudioFileList")).toArray();
    } catch (const NvrHttp::Refused &) {
    }
    for (Field &f : g.fields)
        if (f.path == u"fileId") {
            f.choices = {{QJsonValue(-1), tr("Off")}};
            for (const auto &v : std::as_const(all)) {
                const QJsonObject o = v.toObject();
                const QString name = o.value(QStringLiteral("fileName")).toString();
                f.choices << std::pair(o.value(QStringLiteral("id")), name.isEmpty() ? tr("Message %1").arg(o.value(QStringLiteral("id")).toInt()) : name);
            }
            f.kind = Field::Choice;
            f.value = now.value(QStringLiteral("enable")).toInt() ? now.value(QStringLiteral("fileId")) : QJsonValue(-1);
            if (all.isEmpty()) {
                f.kind = Field::Info;
                f.value = tr("No messages yet. To record one, open the doorbell's settings in the Reolink app.");
            }
        }
    if (all.isEmpty())
        g.fields.removeIf([](const Field &f) { return f.path == u"timeout"; });
}

QString called(QString t, bool single)
{
    if (single)
        for (const auto &[many, one] : {std::pair("Record cameras", "Record"), {"Turns recording on or off for all cameras.", "Saves recordings to the camera's memory card."}, {"recording all cameras", "recording"},
                                        {"you can only fix it with a monitor and mouse connected to the recorder", "you may have to reset the camera to reach it again"},
                                        {"whole recorder", "whole camera"}, {"the recorder", "the camera"}, {"The recorder", "The camera"}, {"your recorder", "your camera"}})
            t.replace(QLatin1StringView(many), QLatin1StringView(one));
    return t;
}

Page load(NvrHttp &http, int camera, int any, bool single, const QSet<QString> &only, const QJsonObject &known)
{
    Page page;
    const QJsonObject abilities = camera < 0 ? QJsonObject() : known.isEmpty() ? http.abilities(camera) : known;
    QHash<QString, NvrHttp::Setting> seen; // two groups can come from one answer
    for (Group g : camera < 0 ? recorderGroups() : cameraGroups()) {
        if (!only.isEmpty() && !only.contains(idOf(g)))
            continue;
        g.channel = camera < 0 ? any : camera;
        if (g.channel < 0 && needsCamera(g))
            continue;
        if (!g.wide && std::none_of(g.fields.begin(), g.fields.end(), [&](const Field &f) {
                return f.choices.isEmpty() || hasAbility(abilities, f.choices[0].first.toString());
            }))
            continue;
        const QString id = idOf(g);
        if (!seen.contains(id)) {
            try {
                seen[id] = http.read(QStringLiteral("Get") + g.command, question(g));
            } catch (const NvrHttp::Refused &) { // this device doesn't have it
                seen[id] = {};
                if (!single && !page.missing.contains(g.title)) // a camera simply has less
                    page.missing << g.title;
            }
            pause(60); // it is a small computer with recording to do
        }
        const auto &s = seen[id];
        g = describe(g, s.value, s.range, abilities);
        if (g.command == u"AutoReply")
            replies(http, g, s.value.value(g.key).toObject());
        for (Field &f : g.fields)
            if (f.kind == Field::Masks && f.columns <= 0) { // no mask yet to tell in which size they count
                const QJsonValue size = at(seen.value(QStringLiteral("Enc")).value, QStringLiteral("Enc.mainStream"));
                f.columns = at(size, QStringLiteral("width")).toInt();
                f.rows = at(size, QStringLiteral("height")).toInt();
                if (const QString t = at(size, QStringLiteral("size")).toString(); f.columns <= 0 && t.contains(u'*')) {
                    f.columns = t.section(u'*', 0, 0).toInt();
                    f.rows = t.section(u'*', 1, 1).toInt();
                }
            }
        for (Field &f : g.fields) {
            f.label = called(f.label, single);
            f.hint = called(f.hint, single);
            f.risk = called(f.risk, single);
        }
        if (!g.fields.isEmpty())
            page.groups << g;
    }
    return page;
}

// Some recorders lay a new motion zone over the zones for people, vehicles and animals as well, so the
// ones that were there are kept to be put back.
struct Zones {
    QList<std::pair<Group, QString>> all;

    static QString read(NvrHttp &http, const Group &g, QJsonObject *value = nullptr)
    {
        const QJsonObject now = http.read(QStringLiteral("Get") + g.command, question(g)).value;
        if (value)
            *value = now;
        return at(now.value(g.key), QStringLiteral("scope.area")).toString();
    }
    void keep(NvrHttp &http, int channel)
    {
        for (const char *type : {"people", "vehicle", "dog_cat"}) {
            Group g;
            g.command = g.key = QStringLiteral("AiAlarm");
            g.channel = channel;
            g.aiType = QString::fromLatin1(type);
            g.style = Group::Leaves;
            try {
                QJsonObject value;
                const QString area = read(http, g, &value);
                Field f;
                f.path = QStringLiteral("scope.area");
                f.kind = Field::Zone;
                f.columns = at(value.value(g.key), QStringLiteral("scope.cols")).toInt();
                f.rows = at(value.value(g.key), QStringLiteral("scope.rows")).toInt();
                g.fields << f;
                if (!area.isEmpty())
                    all.append({g, area});
            } catch (const NvrHttp::Refused &) { // this camera doesn't tell them apart
            }
            pause(60);
        }
    }
    void putBack(NvrHttp &http) const
    {
        for (const auto &[g, area] : all) {
            QJsonObject value;
            if (read(http, g, &value) != area)
                http.write(QStringLiteral("Set") + g.command, request(g, value, {{QStringLiteral("scope.area"), area}}));
            pause(60);
        }
    }
};

// Whether the device has it now; the labels of what it did not keep.
static QStringList lookAfter(NvrHttp &http, const Group &g, const Changes &changes)
{
    QStringList lost;
    for (int tries = 0; tries < 4; ++tries) { // some changes take a moment to show
        pause(tries ? 1000 : 300);
        const auto after = http.read(QStringLiteral("Get") + g.command, question(g));
        const QJsonObject body = g.key.isEmpty() ? after.value : after.value.value(g.key).toObject();
        lost.clear();
        for (const Field &f : g.fields)
            if (changes.contains(f.path) && f.kind != Field::Secret && !kept(g, f, body, changes.value(f.path)))
                lost << f.label;
        if (lost.isEmpty())
            break;
    }
    return lost;
}

QStringList save(NvrHttp &http, const Group &g, const Changes &changes)
{
    Zones zones;
    if (g.command == u"MdAlarm" && changes.contains(QStringLiteral("scope.table")))
        zones.keep(http, g.channel);
    const auto now = http.read(QStringLiteral("Get") + g.command, question(g));
    http.write(QStringLiteral("Set") + g.command, request(g, now.value, changes, now.range));
    zones.putBack(http);
    if (g.command == u"LocalLink") // it may answer somewhere else from now on
        return {};
    return lookAfter(http, g, changes);
}

bool takesAway(const Field &f, const QJsonValue &v)
{
    if (f.kind == Field::Masks)
        return !v.toArray().isEmpty();
    if (f.kind == Field::Hours) {
        const QString before = tableOf(f.value.toString()), after = tableOf(v.toString());
        if (f.value.toString() == u"days")
            return true;
        for (int i = 0; i < 168; ++i)
            if (before[i] == u'1' && after[i] == u'0')
                return true;
        return false;
    }
    return !f.riskOnlyOff || !v.toInt();
}

// ---- To other cameras ------------------------------------------------------------------------

bool copyable(const Group &g, const Field &f)
{
    if (g.wide || (f.kind != Field::Switch && f.kind != Field::Choice && f.kind != Field::Number && f.kind != Field::Hours))
        return false;
    const QString &c = g.command, &p = f.path;
    if (c == u"Osd")
        return p != u"osdChannel.name";
    if (c == u"Isp") // which way is up depends on how it was put up
        return p != u"mirroring" && p != u"rotation";
    if (c == u"Enc") // sizes and rates hang together, and differ from model to model
        return p == u"audio";
    if (c == u"MdAlarm")
        return p == u"newSens.sensDef";
    if (c == u"AiAlarm")
        return p == u"sensitivity" || p == u"stay_time";
    static const QSet<QString> whole{QStringLiteral("Image"), QStringLiteral("IrLights"), QStringLiteral("WhiteLed"), QStringLiteral("PowerLed"),
        QStringLiteral("RecV20"), QStringLiteral("PushV20"), QStringLiteral("EmailV20"), QStringLiteral("FtpV20"), QStringLiteral("BuzzerAlarmV20"), QStringLiteral("AudioAlarmV20")};
    return whole.contains(c);
}

static bool sameSetting(const Group &a, const Field &f, const Group &b, const Field &g)
{
    return a.command == b.command && a.aiType == b.aiType && a.title == b.title && a.wide == b.wide && f.path == g.path;
}

Place counterpart(const Page &page, const Group &g, const Field &f)
{
    for (const Group &other : page.groups)
        for (const Field &o : other.fields)
            if (sameSetting(g, f, other, o))
                return {&other, &o};
    return {};
}

// Hours nobody could read are "days", and turning that back into a table would switch on every hour.
static bool readable(const QString &hours)
{
    if (hours.size() == 168)
        return hours.count(u'0') + hours.count(u'1') == 168;
    static const QRegularExpression span(QStringLiteral("^([01]?\\d|2[0-3])-([1-9]|1\\d|2[0-4])$"));
    return hours.isEmpty() || span.match(hours).hasMatch();
}

bool accepts(const Group &fromGroup, const Field &from, const Group &toGroup, const Field &to)
{
    if (!sameSetting(fromGroup, from, toGroup, to) || from.kind != to.kind || !copyable(fromGroup, from) || !copyable(toGroup, to) || from.idle || to.idle)
        return false;
    switch (from.kind) {
    case Field::Choice:
        return std::any_of(to.choices.begin(), to.choices.end(), [&](const auto &c) { return c.first == from.value; });
    case Field::Number: // the same number means something else on another scale
        return from.min == to.min && from.max == to.max && from.value.toInt() >= to.min && from.value.toInt() <= to.max;
    case Field::Hours:
        return readable(from.value.toString()) && readable(to.value.toString());
    default:
        return true;
    }
}

QJsonValue carried(const Field &from, const Field &to)
{
    if (from.kind == Field::Switch) // some devices say true, others 1
        return to.value.isBool() ? QJsonValue(from.value.toInt() || from.value.toBool()) : QJsonValue(from.value.toInt() || from.value.toBool() ? 1 : 0);
    return from.value;
}

// Whether the answer still says what the field was read with.
static bool still(const Group &g, const Field &f, const QJsonObject &body)
{
    const QJsonValue now = at(body, f.path);
    return f.kind == Field::Hours ? now.toString() == tableOf(f.value.toString()) : now == raw(g, f.path, f.value);
}

Copied copy(NvrHttp &http, const Group &to, const Changes &wanted)
{
    Copied done;
    try {
        const auto now = http.read(QStringLiteral("Get") + to.command, question(to));
        const QJsonObject body = to.key.isEmpty() ? now.value : now.value.value(to.key).toObject();
        Changes send;
        for (const Field &f : to.fields) {
            if (!wanted.contains(f.path) || kept(to, f, body, wanted.value(f.path)))
                continue;
            if (still(to, f, body))
                send[f.path] = wanted.value(f.path);
            else
                done.changed << f.label;
        }
        if (send.isEmpty())
            return done;
        const auto labels = [&] {
            QStringList l;
            for (const Field &f : to.fields)
                if (send.contains(f.path))
                    l << f.label;
            return l;
        };
        try {
            http.write(QStringLiteral("Set") + to.command, request(to, now.value, send, now.range));
        } catch (const NvrHttp::Refused &) {
            done.refused = labels();
            return done;
        } catch (const bc::Error &e) { // nobody knows whether it arrived
            done.unsure = true;
            done.error = QString::fromUtf8(e.what());
            return done;
        }
        try {
            done.refused = lookAfter(http, to, send);
        } catch (const bc::Error &e) {
            done.unsure = true;
            done.error = QString::fromUtf8(e.what());
        }
    } catch (const NvrHttp::Refused &) {
        for (const Field &f : to.fields)
            if (wanted.contains(f.path))
                done.refused << f.label;
    } catch (const bc::Error &e) {
        done.error = QString::fromUtf8(e.what());
    }
    return done;
}

} // namespace device
