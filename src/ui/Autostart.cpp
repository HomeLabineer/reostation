// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Autostart.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusObjectPath>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QRandomGenerator>
#include <QStandardPaths>

namespace autostart {

QString path()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/autostart/io.github.homelabineer.ReoStation.desktop");
}

bool on() { return QFile::exists(path()); }

// systemd makes a service out of each entry and lets one add to it. It has always read that by the next sign-in.
QString restartPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/systemd/user/app-io.github.homelabineer.ReoStation@autostart.service.d/restart.conf");
}

void update()
{
    static const QByteArray wanted = "# Written by ReoStation, and removed when it no longer starts at sign-in.\n"
                                     "[Unit]\nStartLimitIntervalSec=1h\nStartLimitBurst=5\n\n[Service]\nRestart=on-failure\nRestartSec=10\n";
    if (!on() || sandboxed() || !QFile::exists(QStringLiteral("/run/systemd/system")) || QFile::exists(restartPath())) // someone may have changed it
        return;
    QDir().mkpath(QFileInfo(restartPath()).path());
    QSaveFile f(restartPath());
    if (f.open(QIODevice::WriteOnly) && f.write(wanted) == wanted.size())
        f.commit();
}

bool set(bool on)
{
    if (!on) {
        if (QFile::remove(restartPath()))
            QDir().rmdir(QFileInfo(restartPath()).path());
        return !QFile::exists(path()) || QFile::remove(path());
    }
    QDir().mkpath(QFileInfo(path()).path());
    QSaveFile f(path());
    // Quoted as the desktop entry specification wants it; a % would start a placeholder.
    QString program = QCoreApplication::applicationFilePath();
    for (const char *c : {"\\", "\"", "`", "$"})
        program.replace(QLatin1StringView(c), QStringLiteral("\\\\") + QLatin1StringView(c));
    program.replace(u'%', QStringLiteral("%%"));
    const bool ok = f.open(QIODevice::WriteOnly)
        && f.write(QStringLiteral("[Desktop Entry]\nType=Application\nName=ReoStation\nIcon=io.github.homelabineer.ReoStation\nExec=\"%1\" --hidden\nTerminal=false\nX-GNOME-Autostart-enabled=true\n").arg(program).toUtf8()) > 0
        && f.commit();
    update();
    return ok;
}

bool sandboxed() { return QFile::exists(QStringLiteral("/.flatpak-info")); }

}

AutostartRequest::AutostartRequest(bool on, QObject *parent, std::function<void(bool)> done) : QObject(parent), m_on(on), m_done(std::move(done))
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    const QString token = QStringLiteral("reostation%1").arg(QRandomGenerator::global()->generate());
    const QString sender = bus.baseService().mid(1).replace(u'.', u'_');
    const QString service = QStringLiteral("org.freedesktop.portal.Desktop");
    // Listening first, or a quick answer would be missed.
    bus.connect(service, QStringLiteral("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, token), QStringLiteral("org.freedesktop.portal.Request"),
                QStringLiteral("Response"), this, SLOT(answered(uint, QVariantMap)));
    QDBusMessage m = QDBusMessage::createMethodCall(service, QStringLiteral("/org/freedesktop/portal/desktop"),
                                                    QStringLiteral("org.freedesktop.portal.Background"), QStringLiteral("RequestBackground"));
    m << QString() << QVariantMap{{QStringLiteral("handle_token"), token},
                                  {QStringLiteral("reason"), tr("Start ReoStation when you sign in")},
                                  {QStringLiteral("autostart"), on},
                                  {QStringLiteral("commandline"), QStringList{QStringLiteral("reostation"), QStringLiteral("--hidden")}}};
    auto *w = new QDBusPendingCallWatcher(bus.asyncCall(m), this);
    connect(w, &QDBusPendingCallWatcher::finished, this, [this, w] {
        if (QDBusPendingReply<QDBusObjectPath>(*w).isError())
            finish(false);
    });
}

void AutostartRequest::answered(uint response, const QVariantMap &results)
{
    finish(response == 0 && results.value(QStringLiteral("autostart")).toBool() == m_on);
}

void AutostartRequest::finish(bool ok)
{
    if (m_finished)
        return;
    m_finished = true;
    // The desktop can't be asked later, so our own copy of the entry says how it stands.
    m_done(ok && autostart::set(m_on));
    deleteLater();
}
