// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The list of programs that Windows starts when this person signs in.
#include "Autostart.h"

#include <QCoreApplication>
#include <QDir>
#include <QSettings>
#include <QStandardPaths>

namespace autostart {

static const QString kName = QStringLiteral("ReoStation");

QString path()
{
    // Tests have a list of their own.
    return QStandardPaths::isTestModeEnabled() ? QStringLiteral("HKEY_CURRENT_USER\\Software\\ReoStation\\Test")
                                               : QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run");
}

bool on() { return QSettings(path(), QSettings::NativeFormat).contains(kName); }

bool set(bool on)
{
    QSettings run(path(), QSettings::NativeFormat);
    if (on)
        run.setValue(kName, QStringLiteral("\"%1\" --hidden").arg(QDir::toNativeSeparators(QCoreApplication::applicationFilePath())));
    else
        run.remove(kName);
    run.sync();
    return run.status() == QSettings::NoError;
}

bool sandboxed() { return false; }

}

AutostartRequest::AutostartRequest(bool on, QObject *parent, std::function<void(bool)> done) : QObject(parent), m_on(on), m_done(std::move(done))
{
    finish(true);
}

void AutostartRequest::answered(uint, const QVariantMap &) {}

void AutostartRequest::finish(bool ok)
{
    m_done(ok && autostart::set(m_on));
    deleteLater();
}
