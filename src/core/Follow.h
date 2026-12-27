// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Which camera is worth looking at right now: whoever rings, then people, vehicles, animals, plain motion.
// Slow to change its mind, so the picture doesn't jump about.
#pragma once
#include "Alerts.h"

class Follow
{
public:
    static constexpr qint64 Least = 4000;   // ms a camera stays, even if something better turns up
    static constexpr qint64 Settle = 6000;  // what a camera saw counts this much longer: recognition comes and goes
    static constexpr qint64 Home = 20000;   // with nothing more to see, this long until nobody is followed
    static constexpr qint64 Pinned = 30000; // chosen by hand

    void setMotion(bool on) { m_motion = on; } // follow plain motion, too
    void see(const alerts::Seen &s, qint64 now); // now: ms, from any clock that only goes forward
    void pin(int channel, qint64 now);
    void forget(int channel) { m_cameras.remove(channel); }
    void reset();
    int at(qint64 now); // the camera to show, or -1
    int kinds(int channel, qint64 now) const; // what it saw lately

private:
    struct Camera {
        int kinds = 0;
        QHash<int, qint64> seen; // by kind: when last
        qint64 since = 0, told = 0; // began to see something; last heard of
    };
    int rank(int channel, qint64 now) const; // 0: nothing
    QHash<int, Camera> m_cameras;
    int m_now = -1;
    qint64 m_from = 0, m_busy = 0, m_pinnedTo = 0;
    bool m_motion = true;
};
