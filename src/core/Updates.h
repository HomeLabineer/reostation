// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Whether there is a newer ReoViewer. The only thing in here that asks the internet, and only when the user
// presses the button or has turned the daily check on. It never downloads or installs anything.
#pragma once
#include "BcSession.h"
#include <QUrl>

namespace updates {

struct Release {
    QString version; // empty: none published yet
    QUrl page;
};
// Blocking; use a worker thread. Throws bc::Error with something to show.
Release latest();
Release read(const QByteArray &answer); // of GitHub, about its latest release
bool newer(const QString &version, const QString &than);

// How this ReoViewer was installed, which says how to update it.
enum class Channel { Source, Flatpak, File, Dnf, Apt, Package };
Channel channel();
Channel channelOf(const QString &built, bool flatpak);
QString command(Channel c); // to update it; empty if there is no single one

inline const QString home = QStringLiteral("https://github.com/HomeLabineer/reoviewer/releases");
inline QUrl address{QStringLiteral("https://api.github.com/repos/HomeLabineer/reoviewer/releases/latest")}; // tests use one of their own

}
