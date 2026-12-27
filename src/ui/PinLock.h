// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// An optional PIN in front of the settings. It keeps people at this computer from changing things by
// accident or on a whim; whoever can read the user's files or knows the recorder's password gets past it.
#pragma once
#include <QString>
#include <QWidget>

class QLabel;
class QLineEdit;
class QPushButton;

namespace pin {
constexpr int Shortest = 4, Longest = 12;
bool valid(const QString &pin); // digits only
QString seal(const QString &pin); // what is stored: salt and a slow hash, never the PIN
bool fits(const QString &pin, const QString &sealed);
}

class PinLock : public QWidget
{
    Q_OBJECT
public:
    explicit PinLock(QWidget *parent = nullptr);
    void setTitle(const QString &t);
    void setSealed(const QString &s) { m_sealed = s; }
    void setPassword(const QString &p) { m_password = p; } // the recorder's opens it as well, for a forgotten PIN
    void reset();

signals:
    void opened();

private:
    void check();
    QString m_sealed, m_password;
    QLineEdit *m_entry;
    QLabel *m_title, *m_note;
    QPushButton *m_go;
    int m_wrong = 0;
};
