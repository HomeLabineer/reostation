// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Repackages frames without re-encoding: MPEG-TS for playback, MP4 for saved clips.
#pragma once
#include "MediaParser.h"
#include <QString>
#include <functional>
#include <vector>

struct AVFormatContext;
struct AVStream;

class Remuxer
{
public:
    using Writer = std::function<bool(const QByteArray &)>;
    static Remuxer toFile(const QString &path) { return Remuxer(path, {}); }
    static Remuxer toStream(Writer w) { return Remuxer({}, std::move(w)); }
    ~Remuxer();
    Remuxer(const Remuxer &) = delete;
    Remuxer &operator=(const Remuxer &) = delete;

    void add(MediaFrame &&f); // throws std::runtime_error
    void noSound(); // don't wait for any before the first picture goes out
    void finish();
    qint64 durationUs() const { return m_lastUs; }
    bool hasAudio() const { return m_audio != nullptr; }
    quint32 firstWallClock() const { return m_wallClock; }

private:
    Remuxer(QString path, Writer w);
    void begin();
    void write(const MediaFrame &f);
    static int writePacket(void *self, const uint8_t *data, int size);

    QString m_path;
    Writer m_writer;
    AVFormatContext *m_ctx = nullptr;
    AVStream *m_video = nullptr, *m_audio = nullptr;
    std::vector<MediaFrame> m_waiting;
    bool m_started = false, m_finished = false, m_failed = false;
    int m_sampleRate = 0;
    qint64 m_audioUs = -1;
    qint64 m_lastUs = 0;
    quint32 m_wallClock = 0;
};
