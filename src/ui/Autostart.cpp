#include "Autostart.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>

namespace autostart {

QString path()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/autostart/io.github.homelabineer.ReoViewer.desktop");
}

bool on() { return QFile::exists(path()); }

bool set(bool on)
{
    if (!on)
        return !QFile::exists(path()) || QFile::remove(path());
    QDir().mkpath(QFileInfo(path()).path());
    QSaveFile f(path());
    // Quoted as the desktop entry specification wants it; a % would start a placeholder.
    QString program = QCoreApplication::applicationFilePath();
    for (const char *c : {"\\", "\"", "`", "$"})
        program.replace(QLatin1StringView(c), QStringLiteral("\\\\") + QLatin1StringView(c));
    program.replace(u'%', QStringLiteral("%%"));
    return f.open(QIODevice::WriteOnly)
        && f.write(QStringLiteral("[Desktop Entry]\nType=Application\nName=ReoViewer\nIcon=io.github.homelabineer.ReoViewer\nExec=\"%1\" --hidden\nTerminal=false\nX-GNOME-Autostart-enabled=true\n").arg(program).toUtf8()) > 0
        && f.commit();
}

}
