// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Follow.h"
#include <iterator>

static constexpr int kOrder[] = {Detection::Motion, Detection::Animal, Detection::Vehicle, Detection::Package, Detection::Zone, Detection::Person, Detection::Visitor};
static constexpr int kTop = int(std::size(kOrder)); // whoever rings
static constexpr qint64 kStale = 180000; // the end of it must have been missed

void Follow::see(const alerts::Seen &s, qint64 now)
{
    Camera &c = m_cameras[s.channel];
    if (!kinds(s.channel, now) && s.kinds)
        c.since = now;
    for (int k : kOrder) // what ends now was there until now
        if ((c.kinds | s.kinds) & k)
            c.seen[k] = now;
    c.kinds = s.kinds;
    c.told = now;
}

int Follow::kinds(int channel, qint64 now) const
{
    const auto c = m_cameras.constFind(channel);
    if (c == m_cameras.constEnd())
        return 0;
    int all = now - c->told < kStale ? c->kinds : 0;
    for (auto i = c->seen.begin(); i != c->seen.end(); ++i)
        if (now - i.value() < Settle)
            all |= i.key();
    return m_motion ? all : all & ~int(Detection::Motion);
}

int Follow::rank(int channel, qint64 now) const
{
    const int k = kinds(channel, now);
    int r = 0;
    for (int i = 0; i < kTop; ++i)
        if (k & kOrder[i])
            r = i + 1;
    return r;
}

void Follow::pin(int channel, qint64 now)
{
    m_now = channel;
    m_from = m_busy = now;
    m_pinnedTo = now + Pinned;
}

void Follow::reset()
{
    m_cameras.clear();
    m_now = -1;
    m_pinnedTo = 0;
}

int Follow::at(qint64 now)
{
    int best = -1, most = 0;
    for (auto c = m_cameras.constBegin(); c != m_cameras.constEnd(); ++c) {
        const int r = rank(c.key(), now);
        // Between equals, the one where it began last; the number decides a tie.
        if (r > most || (r && r == most && (c->since > m_cameras[best].since || (c->since == m_cameras[best].since && c.key() < best)))) {
            most = r;
            best = c.key();
        }
    }
    const int here = m_now >= 0 ? rank(m_now, now) : 0;
    if (here)
        m_busy = now;
    if (now < m_pinnedTo && most < kTop) // only the doorbell is more important than someone's own choice
        return m_now;
    if (best >= 0 && best != m_now && most > here && (m_now < 0 || most == kTop || now - m_from >= Least)) {
        m_now = best;
        m_from = m_busy = now;
        m_pinnedTo = 0;
    } else if (m_now >= 0 && !here && now - m_busy >= Home) {
        m_now = -1;
    }
    return m_now;
}
