// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Starting with the desktop: an entry in the folder every desktop looks through at login.
// A Flatpak can't write there and asks the desktop to do it.
#pragma once
#include <QObject>
#include <QString>
#include <QVariantMap>
#include <functional>

namespace autostart {
QString path();
bool on();
bool set(bool on); // false if it could not be written
bool sandboxed();
#ifndef Q_OS_WIN
QString restartPath(); // tells systemd, which starts these programs on most desktops, to start it again after a crash
void update(); // writes that if it isn't there yet
#endif
}

// Asks the desktop, once. Tells whether it was done, then deletes itself.
class AutostartRequest : public QObject
{
    Q_OBJECT
public:
    AutostartRequest(bool on, QObject *parent, std::function<void(bool)> done);

private slots:
    void answered(uint response, const QVariantMap &results);

private:
    void finish(bool ok);

    bool m_on;
    bool m_finished = false;
    std::function<void(bool)> m_done;
};
