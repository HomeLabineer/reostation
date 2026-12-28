// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Which of the things the cameras see are worth telling someone about.
#pragma once
#include "Recordings.h"
#include <QHash>
#include <QTime>

namespace alerts {

struct Seen {
    int channel = 0;
    int kinds = 0; // of Detection, right now; 0 when all is quiet
};
QList<Seen> parse(const QByteArray &events); // a message from the recorder

struct Rules {
    bool on = false;
    QHash<int, int> kinds; // by camera; those not in here use Usual
    static constexpr int Usual = Detection::Person;
    bool special = true; // packages, and lines and zones that someone drew on purpose
    int gap = 60; // seconds before the same camera may tell about the same kind again
    bool quiet = false; // no alerts between these two times
    QTime from{22, 0}, to{7, 0};

    int wanted(int channel) const { return kinds.value(channel, Usual); }
    int all(int channel) const { return wanted(channel) | (special ? int(Detection::Special) : 0); }
    bool isQuiet(const QTime &t) const;
    QString kindsText() const; // for the settings file
    static QHash<int, int> readKinds(const QString &text);
};

// Which sightings share a row in the lists of alerts and events.
struct Grouping {
    static constexpr int All = Detection::Person | Detection::Vehicle | Detection::Animal | Detection::Motion;
    bool on = true;
    int kinds = All;
    int pause = 5; // minutes without anything of a kind, before the next time is a row of its own
    QHash<int, int> cameras = {}; // the kinds of those that have their own choices
    int of(int channel) const { return cameras.value(channel, kinds); }
    bool wants(int channel, int kind) const { return on && (of(channel) & kind); }
    bool operator==(const Grouping &) const = default;
};

class Judge
{
public:
    // What to tell about now, or 0. Only news counts, not that something is still there.
    int due(const Seen &s, const Rules &r, const QDateTime &now);
    void reset() { m_cameras.clear(); }

private:
    struct Camera {
        int kinds = 0;
        QHash<int, QDateTime> told; // by kind
    };
    QHash<int, Camera> m_cameras;
};

} // namespace alerts
