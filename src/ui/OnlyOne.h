// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// One ReoStation for each person and set of settings: starting it again shows the window that is there.
#pragma once
#include <QLocalServer>
#include <functional>

class OnlyOne : public QLocalServer
{
public:
    static QString name();
    // True if another one is running, which has been told to show itself.
    // how: a token that lets the window come to the front on Wayland, or nothing; with a + before it for full
    // screen. Just a - if it was the desktop, which leaves the window alone.
    static bool wake(const QString &name, const QByteArray &how);
    bool claim(const QString &name, const std::function<void(const QByteArray &how)> &woken);
    // Before the window goes: saying goodbye to the recorder takes seconds, and whoever starts ReoStation
    // meanwhile must get a new one instead of waking this.
    void release();
};
