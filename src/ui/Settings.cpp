// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Settings.h"
#include "Report.h"

#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <algorithm>

static QSettings file()
{
    return QSettings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("reostation"), QStringLiteral("reostation"));
}

Settings Settings::load()
{
    const QSettings f = file();
    Settings s;
    // The first one's group is called "device", as when there could be only one; "device1" is the next.
    for (const QString &g : f.childGroups()) {
        static const QRegularExpression name(QStringLiteral("^device(\\d{0,3})$"));
        const auto m = name.match(g);
        if (!m.hasMatch())
            continue;
        const auto value = [&](const char *key, const QVariant &usual = {}) { return f.value(g + u'/' + QLatin1StringView(key), usual); };
        Recorder r;
        r.number = m.captured(1).toInt();
        r.name = value("name").toString();
        r.host = value("host").toString();
        r.user = value("user", r.user).toString();
        r.port = quint16(value("port", r.port).toUInt());
        r.webPort = quint16(value("webPort", r.webPort).toUInt());
        r.rtspPort = quint16(value("rtspPort", r.rtspPort).toUInt());
        r.certificate = value("certificate").toByteArray();
        // Commas make QSettings read a list; put it back together.
        r.keyring = value("keyring").toStringList().join(u',');
        if (!r.host.isEmpty())
            s.put(r);
    }
    s.next = qMax(s.next, f.value(QStringLiteral("devices/next")).toInt());
    s.clipFolder = f.value(QStringLiteral("clips/folder"),
                           QStandardPaths::writableLocation(QStandardPaths::MoviesLocation) + QStringLiteral("/ReoStation")).toString();
    s.theme = f.value(QStringLiteral("view/theme"), s.theme).toString();
    s.checkUpdates = f.value(QStringLiteral("updates/daily"), s.checkUpdates).toBool();
    s.checkedUpdates = QDateTime::fromString(f.value(QStringLiteral("updates/checked")).toString(), Qt::ISODate);
    s.toldUpdate = f.value(QStringLiteral("updates/told")).toString();
    s.boxes = f.value(QStringLiteral("view/boxes"), s.boxes).toBool();
    s.dayColumn = f.value(QStringLiteral("view/dayColumn"), s.dayColumn).toBool();
    s.previews = f.value(QStringLiteral("view/previews"), s.previews).toBool();
    s.sidebar = f.value(QStringLiteral("view/sidebar"), s.sidebar).toBool();
    s.sidebarFull = f.value(QStringLiteral("view/sidebarFull"), s.sidebarFull).toBool();
    s.swapped = f.value(QStringLiteral("view/swapped"), s.swapped).toBool();
    s.doorbell = f.value(QStringLiteral("view/doorbell"), s.doorbell).toBool();
    s.alerts.on = f.value(QStringLiteral("alerts/on"), s.alerts.on).toBool();
    s.alerts.kinds = alerts::Rules::readKinds(f.value(QStringLiteral("alerts/cameras")).toString());
    s.alerts.gap = qBound(5, f.value(QStringLiteral("alerts/gap"), s.alerts.gap).toInt(), 86400);
    s.alerts.special = f.value(QStringLiteral("alerts/special"), s.alerts.special).toBool();
    s.alertPictures = f.value(QStringLiteral("alerts/pictures"), s.alertPictures).toBool();
    s.returnAfter = qBound(0, f.value(QStringLiteral("view/returnAfter")).toInt(), 1440);
    s.ownVolume = f.value(QStringLiteral("sound/ownVolume"), s.ownVolume).toBool();
    s.volumes = alerts::Rules::readKinds(f.value(QStringLiteral("sound/volumes")).toString()); // the same "camera:number" form
    s.offline = f.value(QStringLiteral("alerts/offline"), s.offline).toBool();
    s.alerts.quiet = f.value(QStringLiteral("alerts/quiet"), s.alerts.quiet).toBool();
    for (const auto &[key, time] : {std::pair(QStringLiteral("alerts/from"), &s.alerts.from), std::pair(QStringLiteral("alerts/to"), &s.alerts.to)})
        if (const QTime t = QTime::fromString(f.value(key).toString(), QStringLiteral("HH:mm")); t.isValid())
            *time = t;
    s.grouping.on = f.value(QStringLiteral("visits/on"), s.grouping.on).toBool(); // "group" is what groups of cameras begin with
    s.grouping.kinds = f.value(QStringLiteral("visits/kinds"), s.grouping.kinds).toInt() & alerts::Grouping::All;
    s.grouping.cameras = alerts::Rules::readKinds(f.value(QStringLiteral("visits/cameras")).toString()); // the same "camera:kinds" form
    s.grouping.pause = qBound(1, f.value(QStringLiteral("visits/pause"), s.grouping.pause).toInt(), 24 * 60);
    s.tray = f.value(QStringLiteral("view/tray"), s.tray).toBool();
    s.startFull = f.value(QStringLiteral("view/startFull"), s.startFull).toBool();
    s.trayTold = f.value(QStringLiteral("view/trayTold"), s.trayTold).toBool();
    s.light = f.value(QStringLiteral("buttons/light"), s.light).toBool();
    s.siren = f.value(QStringLiteral("buttons/siren"), s.siren).toBool();
    s.lightPin = f.value(QStringLiteral("buttons/lightPin"), s.lightPin).toBool();
    s.sirenPin = f.value(QStringLiteral("buttons/sirenPin"), s.sirenPin).toBool();
    s.allLights = f.value(QStringLiteral("buttons/allLights"), s.allLights).toBool();
    s.allSirens = f.value(QStringLiteral("buttons/allSirens"), s.allSirens).toBool();
    s.allLightsPin = f.value(QStringLiteral("buttons/allLightsPin"), s.allLightsPin).toBool();
    s.allSirensPin = f.value(QStringLiteral("buttons/allSirensPin"), s.allSirensPin).toBool();
    const auto numbers = [&f](const QString &key) {
        QSet<int> out;
        for (const QString &n : f.value(key).toString().split(u' ', Qt::SkipEmptyParts))
            out << n.toInt();
        return out;
    };
    s.reportNames = f.value(QStringLiteral("report/names")).toStringList();
    s.noLight = numbers(QStringLiteral("buttons/noLight"));
    s.eventCameras = numbers(QStringLiteral("events/cameras"));
    s.eventsByCamera = f.value(QStringLiteral("events/byCamera"), s.eventsByCamera).toBool();
    s.eventsShape = qBound(0, f.value(QStringLiteral("events/shape")).toInt(), 2);
    for (const QString &n : f.value(QStringLiteral("events/order")).toString().split(u' ', Qt::SkipEmptyParts))
        s.eventsOrder << n.toInt();
    s.recentOnScreen = f.value(QStringLiteral("recent/onScreen"), s.recentOnScreen).toBool();
    s.recentCameras = numbers(QStringLiteral("recent/cameras"));
    s.noSiren = numbers(QStringLiteral("buttons/noSiren"));
    s.recent = f.value(QStringLiteral("recent/on"), s.recent).toBool();
    s.recentFull = f.value(QStringLiteral("recent/full"), s.recent).toBool(); // it was one setting once
    s.recentKinds = f.value(QStringLiteral("recent/kinds"), s.recentKinds).toInt() & (Detection::Person | Detection::Vehicle | Detection::Animal | Detection::Motion);
    for (const QString &k : f.childGroups())
        if (bool ok = false; k.startsWith(u"group")) {
            const CameraGroup g{k.mid(5).toInt(&ok), f.value(k + QStringLiteral("/name")).toString().simplified(), numbers(k + QStringLiteral("/cameras"))};
            if (ok && g.id > 0 && !g.name.isEmpty() && !g.cameras.isEmpty())
                s.groups << g;
        }
    std::sort(s.groups.begin(), s.groups.end(), [](const CameraGroup &a, const CameraGroup &b) { return a.id < b.id; });
    for (const QString &k : f.childGroups())
        if (bool ok = false; k.startsWith(u"camera"))
            if (const int ch = k.mid(6).toInt(&ok); ok && ch >= 0)
                s.direct[ch] = {f.value(k + QStringLiteral("/host")).toString(), f.value(k + QStringLiteral("/user")).toString()};
    s.pin = f.value(QStringLiteral("view/pin")).toString();
    s.clock = f.value(QStringLiteral("view/clock"), s.clock).toBool();
    s.names = f.value(QStringLiteral("view/names"), s.names).toBool();
    return s;
}

void Settings::save() const
{
    if (readOnly)
        return;
    QSettings f = file();
    f.setValue(QStringLiteral("view/theme"), theme);
    f.setValue(QStringLiteral("view/boxes"), boxes);
    f.setValue(QStringLiteral("view/dayColumn"), dayColumn);
    f.setValue(QStringLiteral("view/previews"), previews);
    f.remove(QStringLiteral("view/film"));
    f.remove(QStringLiteral("view/filmLive"));
    f.setValue(QStringLiteral("updates/daily"), checkUpdates);
    f.setValue(QStringLiteral("updates/checked"), checkedUpdates.toString(Qt::ISODate));
    f.setValue(QStringLiteral("updates/told"), toldUpdate);
    f.setValue(QStringLiteral("view/names"), names);
    f.setValue(QStringLiteral("view/clock"), clock);
    f.setValue(QStringLiteral("view/sidebar"), sidebar);
    f.setValue(QStringLiteral("view/sidebarFull"), sidebarFull);
    f.setValue(QStringLiteral("view/swapped"), swapped);
    f.setValue(QStringLiteral("view/doorbell"), doorbell);
    f.setValue(QStringLiteral("alerts/on"), alerts.on);
    f.setValue(QStringLiteral("alerts/cameras"), alerts.kindsText());
    f.setValue(QStringLiteral("alerts/gap"), alerts.gap);
    f.setValue(QStringLiteral("alerts/special"), alerts.special);
    f.setValue(QStringLiteral("alerts/offline"), offline);
    f.setValue(QStringLiteral("alerts/pictures"), alertPictures);
    f.setValue(QStringLiteral("view/returnAfter"), returnAfter);
    f.setValue(QStringLiteral("sound/ownVolume"), ownVolume);
    alerts::Rules form;
    form.kinds = volumes;
    f.setValue(QStringLiteral("sound/volumes"), form.kindsText());
    form.kinds = grouping.cameras;
    f.setValue(QStringLiteral("visits/cameras"), form.kindsText());
    f.setValue(QStringLiteral("alerts/quiet"), alerts.quiet);
    f.setValue(QStringLiteral("alerts/from"), alerts.from.toString(QStringLiteral("HH:mm")));
    f.setValue(QStringLiteral("alerts/to"), alerts.to.toString(QStringLiteral("HH:mm")));
    f.setValue(QStringLiteral("visits/on"), grouping.on);
    f.setValue(QStringLiteral("visits/kinds"), grouping.kinds);
    f.setValue(QStringLiteral("visits/pause"), grouping.pause);
    f.setValue(QStringLiteral("view/tray"), tray);
    f.setValue(QStringLiteral("view/trayTold"), trayTold);
    f.setValue(QStringLiteral("view/startFull"), startFull);
    f.setValue(QStringLiteral("buttons/light"), light);
    f.setValue(QStringLiteral("buttons/siren"), siren);
    f.setValue(QStringLiteral("buttons/lightPin"), lightPin);
    f.setValue(QStringLiteral("buttons/sirenPin"), sirenPin);
    f.setValue(QStringLiteral("buttons/allLights"), allLights);
    f.setValue(QStringLiteral("buttons/allSirens"), allSirens);
    f.setValue(QStringLiteral("buttons/allLightsPin"), allLightsPin);
    f.setValue(QStringLiteral("buttons/allSirensPin"), allSirensPin);
    const auto text = [](const QSet<int> &all) {
        QStringList out;
        for (int n : all)
            out << QString::number(n);
        out.sort();
        return out.join(u' ');
    };
    f.setValue(QStringLiteral("buttons/noLight"), text(noLight));
    f.setValue(QStringLiteral("events/cameras"), text(eventCameras));
    f.setValue(QStringLiteral("events/byCamera"), eventsByCamera);
    f.setValue(QStringLiteral("events/shape"), eventsShape);
    QStringList order; // unlike text(), as it is
    for (int n : eventsOrder)
        order << QString::number(n);
    f.setValue(QStringLiteral("events/order"), order.join(u' '));
    f.setValue(QStringLiteral("recent/on"), recent);
    f.setValue(QStringLiteral("recent/full"), recentFull);
    f.setValue(QStringLiteral("recent/kinds"), recentKinds);
    f.setValue(QStringLiteral("recent/onScreen"), recentOnScreen);
    f.setValue(QStringLiteral("recent/cameras"), text(recentCameras));
    f.setValue(QStringLiteral("buttons/noSiren"), text(noSiren));
    for (auto i = direct.cbegin(); i != direct.cend(); ++i) {
        f.setValue(QStringLiteral("camera%1/host").arg(i.key()), i->host);
        f.setValue(QStringLiteral("camera%1/user").arg(i.key()), i->user);
    }
    for (const QString &k : f.childGroups())
        if (k.startsWith(u"group") && !groups::find(groups, k.mid(5).toInt()))
            f.remove(k);
    for (const CameraGroup &g : groups) {
        f.setValue(QStringLiteral("group%1/name").arg(g.id), g.name);
        f.setValue(QStringLiteral("group%1/cameras").arg(g.id), text(g.cameras));
    }
    pin.isEmpty() ? f.remove(QStringLiteral("view/pin")) : f.setValue(QStringLiteral("view/pin"), pin);
    for (const QString &g : f.childGroups())
        if (g.startsWith(u"device") && g != u"devices" && !recorder(g.mid(6).toInt()))
            f.remove(g);
    for (const Recorder &r : recorders) {
        const QString g = r.number ? QStringLiteral("device%1/").arg(r.number) : QStringLiteral("device/");
        r.name.isEmpty() ? f.remove(g + QStringLiteral("name")) : f.setValue(g + QStringLiteral("name"), r.name);
        f.setValue(g + QStringLiteral("host"), r.host);
        f.setValue(g + QStringLiteral("user"), r.user);
        f.setValue(g + QStringLiteral("certificate"), r.certificate);
        f.setValue(g + QStringLiteral("keyring"), r.keyring);
    }
    reportNames.isEmpty() ? f.remove(QStringLiteral("report/names")) : f.setValue(QStringLiteral("report/names"), reportNames);
    f.setValue(QStringLiteral("devices/next"), next);
    f.setValue(QStringLiteral("clips/folder"), clipFolder);
    f.sync();
    static bool told = false;
    const bool failed = f.status() != QSettings::NoError;
    if (failed && !told) {
        logbook::add(QStringLiteral("settings"), QStringLiteral("couldn't be saved"));
        if (unsaved)
            unsaved(f.fileName());
    }
    told = failed;
}

secrets::Attributes Settings::Recorder::keyringEntry() const
{
    if (keyring.isEmpty())
        return secrets::forDevice(host, user);
    secrets::Attributes a;
    for (const QString &p : keyring.split(u',', Qt::SkipEmptyParts))
        a[p.section(u'=', 0, 0).trimmed()] = p.section(u'=', 1).trimmed();
    return a;
}

void Settings::remember(const QStringList &names)
{
    for (const QString &n : names) {
        reportNames.removeAll(n);
        if (!n.trimmed().isEmpty())
            reportNames << n;
    }
    reportNames = reportNames.last(qMin<qsizetype>(reportNames.size(), 300));
}

const Settings::Recorder *Settings::recorder(int number) const
{
    for (const Recorder &r : recorders)
        if (r.number == number)
            return &r;
    return nullptr;
}

void Settings::put(const Recorder &r)
{
    remove(r.number);
    recorders << r;
    std::sort(recorders.begin(), recorders.end(), [](const Recorder &a, const Recorder &b) { return a.number < b.number; });
    next = qMax(next, r.number + 1);
}

void Settings::remove(int number)
{
    recorders.removeIf([number](const Recorder &r) { return r.number == number; });
}
