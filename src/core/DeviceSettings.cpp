#include "DeviceSettings.h"

#include <QCoreApplication>
#include <QJsonArray>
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
    static const char *stops = "Pictures from this camera stop for a moment while it changes.";
    QList<Group> all{
        group("Name and labels", "Osd", "Osd", Group::Whole, {
            {"osdChannel.name", "Camera name", "osd"},
            {"osdChannel.enable", "Write the name on the picture", "osd", "Burned into recordings as well."},
            {"osdChannel.pos", "Name position", "osd"},
            {"osdTime.enable", "Write the date and time on the picture", "osd", nullptr, "Recordings made from now on won't show when they were made.", true},
            {"osdTime.pos", "Date position", "osd"},
            {"watermark", "Reolink logo", "waterMark"}}),
        group("Picture", "Image", "Image", Group::Whole, {
            {"bright", "Brightness", "ispBright"}, {"contrast", "Contrast", "ispContrast"}, {"saturation", "Colour", "ispSatruation"},
            {"hue", "Hue", "ispHue"}, {"sharpen", "Sharpness", "ispSharpen"}}),
        group("Picture", "Isp", "Isp", Group::Whole, {
            {"dayNight", "Day and night", "ispDayNight"},
            {"dayNightThreshold", "Switch to night at", "ispDayNight", "Higher switches to black and white while there is still more light."},
            {"exposure", "Exposure", "ispExposureMode"}, {"hdr", "HDR"}, {"backLight", "Against the light", "ispBackLight"},
            {"antiFlicker", "Flicker from lamps", "ispAntiFlick"}, {"nr3d", "Reduce noise", "isp3Dnr"},
            {"mirroring", "Mirror left and right", "ispMirror"}, {"rotation", "Turn upside down", "ispFlip"}}),
        group("Clear video", "Enc", "Enc", Group::Whole, {
            {"mainStream.size", "Size", "enc", nullptr, stops}, {"mainStream.frameRate", "Pictures a second", "enc", nullptr, stops},
            {"mainStream.bitRate", "Data rate", "enc", "More looks better and fills the disks sooner.", stops},
            {"audio", "Record sound", "enc", nullptr, "Recordings from this camera will have no sound.", true}}),
        group("Fluent video", "Enc", "Enc", Group::Whole, {
            {"subStream.size", "Size", "enc", nullptr, stops}, {"subStream.frameRate", "Pictures a second", "enc", nullptr, stops},
            {"subStream.bitRate", "Data rate", "enc", nullptr, stops}}),
        group("Lights", "IrLights", "IrLights", Group::Parts, {{"state", "Infrared light", "ledControl"}}),
        group("Lights", "WhiteLed", "WhiteLed", Group::Parts, {
            {"mode", "Spotlight at night", "floodLight"}, {"bright", "Spotlight brightness", "supportFLBrightness"},
            {"LightingSchedule.StartHour", "Spotlight on from", "supportFLSchedule", "Used when it follows a schedule."},
            {"LightingSchedule.EndHour", "Spotlight on until", "supportFLSchedule"},
            {"wlAiDetectType.people", "Light up for people", "floodLight"}, {"wlAiDetectType.vehicle", "Light up for vehicles", "floodLight"},
            {"wlAiDetectType.dog_cat", "Light up for animals", "floodLight"}}),
        group("Lights", "PowerLed", "PowerLed", Group::Leaves, {{"state", "Status light", "ledControl"}, {"eDoorbellLightState", "Button light", "supportDoorbellLight"}}),
        group("Detection", "MdAlarm", "MdAlarm", Group::Leaves, {{"newSens.sensDef", "Motion sensitivity", "supportMd", "Higher notices smaller movements."}}),
    };
    const struct { const char *type, *ability, *sens, *stay; } kinds[] = {
        {"people", "supportAiPeople", "People: sensitivity", "People: seconds before it counts"},
        {"vehicle", "supportAiVehicle", "Vehicles: sensitivity", "Vehicles: seconds before it counts"},
        {"dog_cat", "supportAiDogCat", "Animals: sensitivity", "Animals: seconds before it counts"}};
    for (const auto &k : kinds) {
        Group g = group("Detection", "AiAlarm", "AiAlarm", Group::Leaves, {{"sensitivity", k.sens, k.ability}, {"stay_time", k.stay, k.ability}});
        g.aiType = QString::fromLatin1(k.type);
        all << g;
    }
    all << group("Recording", "RecV20", "Rec", Group::Whole, {
               {"scheduleEnable", "Record this camera", "recSchedule", nullptr, "The recorder stops recording this camera.", true},
               {"postRec", "Keep recording after movement for", "recCfg"},
               {"schedule.table.*", "Record", "recSchedule", nullptr, "Footage from the hours you take away won't be recorded."}})
        << group("Alerts", "PushV20", "Push", Group::Parts, {{"scheduleEnable", "Send to phones"}, {"schedule.table.*", "Phone"}})
        << group("Alerts", "EmailV20", "Email", Group::Parts, {{"scheduleEnable", "Send emails"}, {"schedule.table.*", "Email"}})
        << group("Alerts", "FtpV20", "Ftp", Group::Parts, {{"scheduleEnable", "Upload by FTP"}, {"schedule.table.*", "FTP"}})
        << group("Alerts", "BuzzerAlarmV20", "Buzzer", Group::Parts, {{"scheduleEnable", "Beep the recorder"}, {"schedule.table.*", "Beep"}})
        << group("Alerts", "AudioAlarmV20", "Audio", Group::Parts, {
               {"enable", "Sound the camera's siren", "supportAudioAlarm"}, {"schedule.table.*", "Siren", "supportAudioAlarm"}});
    return all;
}

static QList<Group> recorderGroups()
{
    static const char *others = "Other programs that reach your cameras this way, such as Home Assistant, lose them.";
    QList<Group> all{
        group("Recording", "RecV20", "Rec", Group::Parts, {
            {"enable", "Record cameras", nullptr, "The switch for the whole recorder.", "The recorder stops recording every camera.", true},
            {"packTime", "Length of each recorded file"}}),
        group("Clock", "Time", "", Group::Whole, {
            {"Time.timeZone", "Time zone", nullptr, nullptr, "New recordings get the new time. Older ones keep theirs."},
            {"Dst.enable", "Summer time", nullptr, nullptr, "New recordings get the new time. Older ones keep theirs."},
            {"Time.timeFmt", "Date format"}, {"Time.hourFmt", "Clock"}}),
        group("Clock", "Ntp", "Ntp", Group::Whole, {{"enable", "Set the clock from the internet"}, {"server", "Time server"}, {"interval", "Minutes between checks"}}),
        group("Alerts by email", "EmailV20", "Email", Group::Parts, {
            {"enable", "Send emails"}, {"smtpServer", "Mail server"}, {"smtpPort", "Port"}, {"ssl", "Encrypt"},
            {"userName", "Sender's address"}, {"password", "Password", nullptr, nullptr, nullptr, false, Field::Secret}, {"nickName", "Sender's name"},
            {"addr1", "Send to"}, {"addr2", "Also to"}, {"addr3", "Also to"}, {"interval", "At most one every"}}),
        group("Upload by FTP", "FtpV20", "Ftp", Group::Parts, {
            {"enable", "Upload recordings"}, {"server", "Server"}, {"port", "Port"}, {"anonymous", "Without signing in"},
            {"userName", "User"}, {"password", "Password", nullptr, nullptr, nullptr, false, Field::Secret}, {"remoteDir", "Folder"}, {"maxSize", "Largest file, MB"}}),
        group("Alerts elsewhere", "PushV20", "Push", Group::Parts, {{"enable", "Send to phones"}}),
        group("Alerts elsewhere", "BuzzerAlarmV20", "Buzzer", Group::Parts, {
            {"enable", "Beep for detections"}, {"diskErrorAlert", "Beep when a disk fails"}, {"diskFullAlert", "Beep when the disks are full"},
            {"nvrDisconnectAlert", "Beep when the network is gone"}, {"ipConflictAlert", "Beep when another device uses its address"}}),
        group("Network", "P2p", "P2p", Group::Whole, {
            {"enable", "Reach it through Reolink", nullptr, "Lets the Reolink app find the recorder when you are away.", "The Reolink app can no longer reach the recorder from outside your home.", true}}),
        group("Network", "Upnp", "Upnp", Group::Whole, {
            {"enable", "Open ports in the router (UPnP)", nullptr, "Safer off: it can make the recorder reachable from the internet."}}),
        group("Network", "NetPort", "NetPort", Group::Whole, {
            {"rtspEnable", "RTSP", nullptr, "Video for other programs.", others, true}, {"rtspPort", "RTSP port", nullptr, nullptr, others},
            {"onvifEnable", "ONVIF", nullptr, "Lets other brands' software find the cameras.", others, true}, {"onvifPort", "ONVIF port", nullptr, nullptr, others},
            {"rtmpEnable", "RTMP", nullptr, nullptr, others, true}, {"rtmpPort", "RTMP port", nullptr, nullptr, others},
            {"httpEnable", "Web page without encryption (HTTP)", nullptr, "The encrypted one stays on: Porchlight needs it.", others, true}}),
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
        {QStringLiteral("Auto"), "Automatic"}, {QStringLiteral("Color"), "Always colour"}, {QStringLiteral("Black&White"), "Always black and white"},
        {QStringLiteral("LowNoise"), "Less noise"}, {QStringLiteral("Anti-Smearing"), "Less motion blur"},
        {QStringLiteral("BackLightControl"), "Brighten what is in front"}, {QStringLiteral("DynamicRangeControl"), "Even out light and dark"},
        {QStringLiteral("Upper Left"), "Top left"}, {QStringLiteral("Top Center"), "Top centre"}, {QStringLiteral("Upper Right"), "Top right"},
        {QStringLiteral("Lower Left"), "Bottom left"}, {QStringLiteral("Bottom Center"), "Bottom centre"}, {QStringLiteral("Lower Right"), "Bottom right"},
        {QStringLiteral("50HZ"), "50 Hz"}, {QStringLiteral("60HZ"), "60 Hz"}, {QStringLiteral("Other"), "Outdoors"}};
    if (path == u"eDoorbellLightState") {
        const QString s = v.toString();
        return s == u"KeepOff" ? tr("Always off") : s == u"KeepOn" ? tr("Always on") : s == u"On" ? tr("On at night") : s == u"Off" ? tr("Automatic") : s;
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
        if (const auto bits = e.toObject().value(QStringLiteral("chnBit")); bits.isUndefined() || (bits.toInteger() >> channel) & 1)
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
        choose({{0, "24 hours"}, {1, "12 hours"}});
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
    static const QHash<QString, const char *> names{{QStringLiteral("TIMING"), "all the time"}, {QStringLiteral("MD"), "for any movement"}, {QStringLiteral("AI_PEOPLE"), "for people"},
        {QStringLiteral("AI_VEHICLE"), "for vehicles"}, {QStringLiteral("AI_DOG_CAT"), "for animals"}, {QStringLiteral("VISITOR"), "for the doorbell button"}, {QStringLiteral("AI_FACE"), "for faces"},
        {QStringLiteral("AI_PACKAGE"), "for parcels"}};
    const char *n = names.value(k);
    return n ? tr(n) : QString();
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
                t.value = hoursOf(tables.value(key).toString());
                g.fields << t;
            }
            continue;
        }
        f.value = at(body, f.path);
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
        if (g.command == u"MdAlarm")
            part[QStringLiteral("useNewSens")] = 1;
        if (!g.aiType.isEmpty())
            part[QStringLiteral("ai_type")] = g.aiType;
        body = part;
    }
    // Some answers name camera 0 whichever was asked about, so the camera is always put in anew.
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

Page load(NvrHttp &http, int camera, int any)
{
    Page page;
    const QJsonObject abilities = camera < 0 ? QJsonObject() : http.abilities(camera);
    QHash<QString, NvrHttp::Setting> seen; // two groups can come from one answer
    for (Group g : camera < 0 ? recorderGroups() : cameraGroups()) {
        g.channel = camera < 0 ? any : camera;
        if (g.channel < 0 && needsCamera(g))
            continue;
        if (!g.wide && std::none_of(g.fields.begin(), g.fields.end(), [&](const Field &f) {
                return f.choices.isEmpty() || hasAbility(abilities, f.choices[0].first.toString());
            }))
            continue;
        const QString id = g.command + g.aiType;
        if (!seen.contains(id)) {
            try {
                seen[id] = http.read(QStringLiteral("Get") + g.command, question(g));
            } catch (const NvrHttp::Refused &) { // this device doesn't have it
                seen[id] = {};
                if (!page.missing.contains(g.title))
                    page.missing << g.title;
            }
            pause(60); // it is a small computer with recording to do
        }
        const auto &s = seen[id];
        g = describe(g, s.value, s.range, abilities);
        if (!g.fields.isEmpty())
            page.groups << g;
    }
    return page;
}

QStringList save(NvrHttp &http, const Group &g, const Changes &changes)
{
    const auto now = http.read(QStringLiteral("Get") + g.command, question(g));
    http.write(QStringLiteral("Set") + g.command, request(g, now.value, changes, now.range));
    QStringList lost;
    for (int tries = 0; tries < 4; ++tries) { // some changes take a moment to show
        pause(tries ? 1000 : 300);
        const auto after = http.read(QStringLiteral("Get") + g.command, question(g));
        const QJsonObject body = g.key.isEmpty() ? after.value : after.value.value(g.key).toObject();
        lost.clear();
        for (const Field &f : g.fields)
            if (changes.contains(f.path) && f.kind != Field::Secret && at(body, f.path) != raw(g, f.path, changes.value(f.path)))
                lost << f.label;
        if (lost.isEmpty())
            break;
    }
    return lost;
}

} // namespace device
