// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Splits a device's media stream into video and audio frames.
#pragma once
#include <QByteArray>
#include <functional>

struct MediaFrame {
    enum Kind { Video, Audio } kind = Video;
    enum Codec { H264, H265, Aac, Adpcm } codec = H264;
    bool key = false;
    qint64 us = 0;          // video only: time since the first frame, never wraps
    quint32 wallClock = 0;  // video keyframes: the device's clock, seconds, 0 if absent
    QByteArray data;
    QByteArray extra;       // video only: the rest of the frame's header, see Boxes.h
};

class MediaParser
{
public:
    using Sink = std::function<void(MediaFrame &&)>;
    explicit MediaParser(Sink sink) : m_sink(std::move(sink)) {}
    void feed(const QByteArray &data);
    qint64 skippedBytes() const { return m_skipped; }

private:
    bool parseOne(qsizetype &at);
    Sink m_sink;
    QByteArray m_buffer;
    qint64 m_us = 0;
    quint32 m_lastRaw = 0;
    bool m_haveTime = false;
    qint64 m_skipped = 0;
};
