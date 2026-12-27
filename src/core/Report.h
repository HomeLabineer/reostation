// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// For bug reports: a short memory of what went wrong, and taking out of a text what is nobody's business.
#pragma once
#include <QList>
#include <QString>
#include <QStringList>

namespace logbook {
// Any thread. The same thing over and over is counted, not repeated.
void add(const QString &area, const QString &text);
QStringList last(int lines);
void clear();
} // namespace logbook

class Scrubber
{
public:
    // Something known, such as a name or an address. Whole words only, unless it is a secret.
    void hide(const QString &what, const QString &instead);
    void secret(const QString &what);
    void place(const QString &host, const QString &instead); // an address; hidden with or without names
    // names: also what hide() was told. Without, only secrets and whatever looks like an address,
    // a serial number or an account.
    QString clean(QString text, bool names = true) const;

private:
    struct Known {
        QString what, instead;
    };
    QList<Known> m_known; // the longest first
    QStringList m_secrets;
    QList<Known> m_places;
};
