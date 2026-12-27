// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// "reostation --self-test DIR YYYY-MM-DDTHH:MM:SS" drives the real window against the
// configured recorder, leaves pictures of each step in DIR, and exits 0 only if all of it worked.
#pragma once
class MainWindow;
class QString;
void runSelfTest(MainWindow *w, const QString &dir, const QString &at, const QString &part);
