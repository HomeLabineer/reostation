// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Passwords live in the desktop's keyring and nowhere else.
#pragma once
#include <QMap>
#include <QString>

namespace secrets {
using Attributes = QMap<QString, QString>;
Attributes forDevice(const QString &host, const QString &user);
QString lookup(const Attributes &a, QString *error = nullptr);
bool store(const Attributes &a, const QString &label, const QString &password, QString *error = nullptr);
} // namespace secrets
