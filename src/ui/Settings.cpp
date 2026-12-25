#include "Settings.h"

#include <QSettings>
#include <QStandardPaths>

static QSettings file()
{
    return QSettings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("reoviewer"), QStringLiteral("reoviewer"));
}

Settings Settings::load()
{
    const QSettings f = file();
    Settings s;
    s.host = f.value(QStringLiteral("device/host")).toString();
    s.user = f.value(QStringLiteral("device/user"), s.user).toString();
    s.certificate = f.value(QStringLiteral("device/certificate")).toByteArray();
    // Commas make QSettings read a list; put it back together.
    s.keyring = f.value(QStringLiteral("device/keyring")).toStringList().join(u',');
    s.clipFolder = f.value(QStringLiteral("clips/folder"),
                           QStandardPaths::writableLocation(QStandardPaths::MoviesLocation) + QStringLiteral("/ReoViewer")).toString();
    s.theme = f.value(QStringLiteral("view/theme"), s.theme).toString();
    s.boxes = f.value(QStringLiteral("view/boxes"), s.boxes).toBool();
    s.doorbell = f.value(QStringLiteral("view/doorbell"), s.doorbell).toBool();
    s.pin = f.value(QStringLiteral("view/pin")).toString();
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
    f.setValue(QStringLiteral("view/doorbell"), doorbell);
    pin.isEmpty() ? f.remove(QStringLiteral("view/pin")) : f.setValue(QStringLiteral("view/pin"), pin);
    f.setValue(QStringLiteral("device/host"), host);
    f.setValue(QStringLiteral("device/user"), user);
    f.setValue(QStringLiteral("device/certificate"), certificate);
    f.setValue(QStringLiteral("device/keyring"), keyring);
    f.setValue(QStringLiteral("clips/folder"), clipFolder);
}

secrets::Attributes Settings::keyringEntry() const
{
    if (keyring.isEmpty())
        return secrets::forDevice(host, user);
    secrets::Attributes a;
    for (const QString &p : keyring.split(u',', Qt::SkipEmptyParts))
        a[p.section(u'=', 0, 0).trimmed()] = p.section(u'=', 1).trimmed();
    return a;
}
