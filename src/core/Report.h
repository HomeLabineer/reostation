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
void addNew(const QString &area, const QString &text); // unless its text was just added, from whatever area
void secret(const QString &what); // never to be written, such as a password
void names(const QString &folder); // what is in it has names people thought of, so those aren't written
QStringList last(int lines);
void clear();

// Also keeps it in a file, each line at once, so a crash can't take it along. When the file gets too big it
// becomes "<path>.1", and the one before that goes. False if it can't be written.
constexpr qint64 kMost = 1'000'000;
bool open(const QString &path, const QString &greeting, qint64 most = kMost);
void close(const QString &goodbye);
QString path(); // empty if there is no file
QStringList before(); // how the time before this one ended, from the file
QString place(); // where the desktop wants such files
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
