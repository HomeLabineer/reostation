#include "Settings.h"

#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <algorithm>

static QSettings file()
{
    return QSettings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("reoviewer"), QStringLiteral("reoviewer"));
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
                           QStandardPaths::writableLocation(QStandardPaths::MoviesLocation) + QStringLiteral("/ReoViewer")).toString();
    s.theme = f.value(QStringLiteral("view/theme"), s.theme).toString();
    s.boxes = f.value(QStringLiteral("view/boxes"), s.boxes).toBool();
    s.sidebar = f.value(QStringLiteral("view/sidebar"), s.sidebar).toBool();
    s.sidebarFull = f.value(QStringLiteral("view/sidebarFull"), s.sidebarFull).toBool();
    s.doorbell = f.value(QStringLiteral("view/doorbell"), s.doorbell).toBool();
    s.alerts.on = f.value(QStringLiteral("alerts/on"), s.alerts.on).toBool();
    s.alerts.kinds = alerts::Rules::readKinds(f.value(QStringLiteral("alerts/cameras")).toString());
    s.alerts.gap = qBound(5, f.value(QStringLiteral("alerts/gap"), s.alerts.gap).toInt(), 86400);
    s.alerts.special = f.value(QStringLiteral("alerts/special"), s.alerts.special).toBool();
    s.offline = f.value(QStringLiteral("alerts/offline"), s.offline).toBool();
    s.alerts.quiet = f.value(QStringLiteral("alerts/quiet"), s.alerts.quiet).toBool();
    for (const auto &[key, time] : {std::pair(QStringLiteral("alerts/from"), &s.alerts.from), std::pair(QStringLiteral("alerts/to"), &s.alerts.to)})
        if (const QTime t = QTime::fromString(f.value(key).toString(), QStringLiteral("HH:mm")); t.isValid())
            *time = t;
    s.tray = f.value(QStringLiteral("view/tray"), s.tray).toBool();
    s.trayTold = f.value(QStringLiteral("view/trayTold"), s.trayTold).toBool();
    s.light = f.value(QStringLiteral("buttons/light"), s.light).toBool();
    s.siren = f.value(QStringLiteral("buttons/siren"), s.siren).toBool();
    s.lightPin = f.value(QStringLiteral("buttons/lightPin"), s.lightPin).toBool();
    s.sirenPin = f.value(QStringLiteral("buttons/sirenPin"), s.sirenPin).toBool();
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
    f.setValue(QStringLiteral("view/names"), names);
    f.setValue(QStringLiteral("view/clock"), clock);
    f.setValue(QStringLiteral("view/sidebar"), sidebar);
    f.setValue(QStringLiteral("view/sidebarFull"), sidebarFull);
    f.setValue(QStringLiteral("view/doorbell"), doorbell);
    f.setValue(QStringLiteral("alerts/on"), alerts.on);
    f.setValue(QStringLiteral("alerts/cameras"), alerts.kindsText());
    f.setValue(QStringLiteral("alerts/gap"), alerts.gap);
    f.setValue(QStringLiteral("alerts/special"), alerts.special);
    f.setValue(QStringLiteral("alerts/offline"), offline);
    f.setValue(QStringLiteral("alerts/quiet"), alerts.quiet);
    f.setValue(QStringLiteral("alerts/from"), alerts.from.toString(QStringLiteral("HH:mm")));
    f.setValue(QStringLiteral("alerts/to"), alerts.to.toString(QStringLiteral("HH:mm")));
    f.setValue(QStringLiteral("view/tray"), tray);
    f.setValue(QStringLiteral("view/trayTold"), trayTold);
    f.setValue(QStringLiteral("buttons/light"), light);
    f.setValue(QStringLiteral("buttons/siren"), siren);
    f.setValue(QStringLiteral("buttons/lightPin"), lightPin);
    f.setValue(QStringLiteral("buttons/sirenPin"), sirenPin);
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
    f.setValue(QStringLiteral("devices/next"), next);
    f.setValue(QStringLiteral("clips/folder"), clipFolder);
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
