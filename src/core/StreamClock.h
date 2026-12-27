// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Works out when a picture was taken. Key frames carry the time cut to whole seconds, while their
// positions are exact: together they pin the time down closer with every key frame. A recording is
// made of files, and between two of them time can jump, by hours or by just a second.
#pragma once
#include <QDateTime>
#include <QList>
#include <QTimeZone>
#include <algorithm>
#include <optional>

class StreamClock
{
public:
    // us: position in the stream. ms: the time it carries, since the epoch, in whole seconds.
    void add(qint64 us, qint64 ms)
    {
        // Position 0 of this stretch was at this moment, or up to a second later.
        const qint64 low = ms - us / 1000, high = low + 1000;
        constexpr qint64 slack = 100; // the two clocks may drift a little
        if (m_all.isEmpty() || low > m_all.last().high + slack || high < m_all.last().low - slack) {
            m_all.append({us, low, high});
            return;
        }
        Stretch &s = m_all.last();
        s.low = std::max(s.low, low);
        s.high = std::max(s.low, std::min(s.high, high));
    }
    std::optional<qint64> at(qint64 us) const
    {
        if (m_all.isEmpty())
            return {};
        auto it = std::upper_bound(m_all.begin(), m_all.end(), us, [](qint64 v, const Stretch &s) { return v < s.from; });
        if (it != m_all.begin())
            --it;
        return (it->low + it->high) / 2 + us / 1000;
    }

    // The other way round: where in the stream a moment is; nothing if it wasn't recorded.
    // `length` is how long the stream is.
    std::optional<qint64> find(qint64 ms, qint64 length) const
    {
        for (qsizetype i = 0; i < m_all.size(); ++i) {
            const Stretch &s = m_all[i];
            const qint64 us = (ms - (s.low + s.high) / 2) * 1000;
            const qint64 begin = i ? s.from : 0, end = i + 1 < m_all.size() ? m_all[i + 1].from : length;
            if (us >= begin && us < end)
                return us;
        }
        return {};
    }
    // When the recordings meet with a second too many or too few, both sides count as the same.
    std::optional<qint64> findNear(qint64 ms, qint64 length) const
    {
        for (qint64 off : {0, 500, -500, 1000, -1000, 2000, -2000})
            if (const auto us = find(ms + off, length))
                return us;
        return {};
    }

    struct Stretch {
        qint64 from, low, high;
    };
    const QList<Stretch> &stretches() const { return m_all; }
    void setStretches(const QList<Stretch> &s) { m_all = s; }

private:
    QList<Stretch> m_all;
};

// The stream carries the device's clock, as real seconds or as local time counted like UTC.
inline QDateTime readClock(quint32 clock, const QDateTime &expected)
{
    if (!clock)
        return {};
    const QDateTime real = QDateTime::fromSecsSinceEpoch(clock);
    const QDateTime utc = QDateTime::fromSecsSinceEpoch(clock, QTimeZone::utc());
    const QDateTime naive(utc.date(), utc.time());
    return qAbs(real.secsTo(expected)) <= qAbs(naive.secsTo(expected)) ? real : naive;
}
