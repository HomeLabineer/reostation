// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "MediaParser.h"

#include <QtEndian>
#include <cstring>

static constexpr quint32 kMaxFrame = 16u * 1024 * 1024;

// GCC warns about an empty array here although the size is checked.
#pragma GCC diagnostic ignored "-Warray-bounds"
static quint32 u32(const QByteArray &d, qsizetype at) 
{
    quint32 v = 0;
    if (at + 4 <= d.size())
        memcpy(&v, d.constData() + at, 4);
    return qFromLittleEndian(v);
}

static qsizetype nextMagic(const QByteArray &d, qsizetype from)
{
    qsizetype best = -1;
    for (const char *m : {"1001", "1002", "00dc", "01dc", "05wb", "01wb"}) {
        const auto p = d.indexOf(m, from);
        if (p >= 0 && (best < 0 || p < best))
            best = p;
    }
    return best;
}

void MediaParser::feed(const QByteArray &data)
{
    m_buffer += data;
    qsizetype at = 0;
    while (m_buffer.size() - at >= 8 && parseOne(at)) { }
    m_buffer.remove(0, at);
}

// Returns false when more data is needed.
bool MediaParser::parseOne(qsizetype &at)
{
    const qsizetype left = m_buffer.size() - at;
    const QByteArrayView magic = QByteArrayView(m_buffer).sliced(at, 4);
    const auto resync = [&] {
        qsizetype next = nextMagic(m_buffer, at + 1);
        if (next < 0)
            next = m_buffer.size() - 3; // a marker may be split across two reads
        m_skipped += next - at;
        at = next;
        return true;
    };

    if (magic == "1001" || magic == "1002") {
        if (left < 32)
            return false;
        at += 32;
        return true;
    }
    if (magic == "00dc" || magic == "01dc") {
        if (left < 24)
            return false;
        const quint32 length = u32(m_buffer, at + 8), extra = u32(m_buffer, at + 12), raw = u32(m_buffer, at + 16);
        if (length > kMaxFrame || extra > 4096)
            return resync();
        const qsizetype start = at + 24 + extra, end = start + length, next = end + ((8 - length % 8) % 8);
        if (next > m_buffer.size())
            return false;
        MediaFrame f;
        f.kind = MediaFrame::Video;
        f.key = magic == "00dc";
        f.codec = QByteArrayView(m_buffer).sliced(at + 4, 4) == "H265" ? MediaFrame::H265 : MediaFrame::H264;
        if (f.key && extra >= 4)
            f.wallClock = u32(m_buffer, at + 24);
        // The device's clock is 32 bits of microseconds and wraps every 71 minutes.
        if (m_haveTime) {
            const qint32 step = qint32(raw - m_lastRaw);
            m_us += step > 0 && step < 60'000'000 ? step : 50'000;
        }
        m_haveTime = true;
        m_lastRaw = raw;
        f.us = m_us;
        f.data = m_buffer.mid(start, length);
        f.extra = m_buffer.mid(at + 24, extra);
        at = next;
        m_sink(std::move(f));
        return true;
    }
    if (magic == "05wb" || magic == "01wb") {
        const quint32 length = qFromLittleEndian<quint16>(m_buffer.constData() + at + 4);
        const qsizetype start = at + 8, end = start + length, next = end + ((8 - length % 8) % 8);
        if (next > m_buffer.size())
            return false;
        MediaFrame f;
        f.kind = MediaFrame::Audio;
        f.codec = magic == "05wb" ? MediaFrame::Aac : MediaFrame::Adpcm;
        f.us = m_us;
        f.data = m_buffer.mid(start, length);
        at = next;
        m_sink(std::move(f));
        return true;
    }
    return resync();
}
