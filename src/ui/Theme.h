// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Colours, the application-wide style sheet and line icons, in a light and a dark version.
#pragma once
#include <QColor>
#include <QIcon>
#include <QString>

namespace theme {

enum class Mode { System, Light, Dark };

struct Colours {
    QColor window, surface, raised, hover, border, text, muted, accent, onAccent, accentText, stage, good, bad;
    bool dark = false;
};

const Colours &now();
Mode mode();
void setMode(Mode m); // applies it to the whole application
QString name(Mode m);
Mode fromName(const QString &s);

// Follows the theme, and turns to the accent colour when its button is checked; `fixed` overrides both.
QIcon icon(const QString &name, const QColor &fixed = {});

// For tooltips with names or messages from devices: shown as they are, never read as HTML.
QString tip(const QString &text);

} // namespace theme
