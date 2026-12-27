// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// How loud each camera is here, if the user wants that apart from the system's volume.
#pragma once
#include <QHash>
#include <QObject>

class QSlider;
class QWidget;

class Volumes : public QObject
{
    Q_OBJECT
public:
    static Volumes &all();
    bool on() const { return m_on; }
    void setOn(bool on);
    int of(int channel) const { return m_on ? m_by.value(channel, 100) : 100; } // percent
    void set(int channel, int percent);
    const QHash<int, int> &saved() const { return m_by; }
    void restore(bool on, const QHash<int, int> &by);
    static QSlider *slider(int channel, QWidget *parent = nullptr); // for a bar on the picture

signals:
    void changed();

private:
    bool m_on = false;
    QHash<int, int> m_by;
};
