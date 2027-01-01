// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// How much this program takes up, for the log: something that grows for days shows there afterwards.
#pragma once
#include <QString>

class QObject;

namespace health {
struct Now {
    qint64 memory = -1, swapped = -1; // bytes, of this program
    qint64 kernel = -1; // bytes the whole system's kernel keeps for all programs; graphics drivers can leak there
    int files = -1; // open ones, connections too
};
Now now(); // -1 is unknown
QString line();
void watch(QObject *parent); // writes it to the log once an hour, and at once when the window stood still for seconds
} // namespace health
