// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Reads saved footage picture by picture, and writes from it: parts of the originals untouched,
// or one finished movie. Blocking; use a worker thread. Errors are std::runtime_error.
#pragma once
#include "Edit.h"
#include "StreamClock.h"
#include <QByteArray>
#include <QRectF>
#include <QSize>
#include <QString>
#include <functional>
#include <memory>

struct AVFrame;

// Some very wide cameras (Duo 3) send their Clear video turned a quarter to the right, since it is too wide
// for the video format otherwise. Nothing in the video says so, but no camera is that tall by itself.
constexpr bool arrivesSideways(int width, int height) { return width > 0 && height > width * 2; }

// Turns such pictures upright, and hands on all others as they are.
class Upright
{
public:
    const AVFrame *of(const AVFrame *f); // valid until the next call, and as long as f
private:
    std::shared_ptr<AVFrame> m_turned;
};

// Footage of one camera in a local file.
struct Footage {
    int channel = 0;
    QString name, path;
    double seconds = 0;
    QSize size;
    double fps = 0;
    bool sound = false;
    StreamClock clock;
    std::optional<qint64> find(qint64 ms) const { return clock.findNear(ms, qint64(seconds * 1e6)); }
};

class VideoSource
{
public:
    explicit VideoSource(const QString &path, bool keysOnly = false);
    ~VideoSource();
    // The picture shown at that position, or null before the first. Valid until the next call.
    const AVFrame *at(qint64 us);
    QSize size() const;
    double fps() const;
    bool hasSound() const;

private:
    struct D;
    std::unique_ptr<D> d;
};

class AudioSource // 48 kHz stereo
{
public:
    explicit AudioSource(const QString &path);
    ~AudioSource();
    // Adds n sample pairs to out; silence where there is none.
    void mix(qint64 us, float *out, int n, float gain);

private:
    struct D;
    std::unique_ptr<D> d;
};

class MovieWriter
{
public:
    static constexpr int Rate = 48000;
    MovieWriter(const QString &path, QSize size, int fps, bool sound);
    ~MovieWriter();
    AVFrame *canvas();   // yuv420p, for the caller to fill
    void picture();      // writes the canvas
    void sound(const float *pairs, int n);
    void finish();

private:
    struct D;
    std::unique_ptr<D> d;
};

namespace movie {

using Progress = std::function<bool(double)>; // 0..1; return false to stop

struct Picture {
    int width = 0, height = 0;
    QByteArray rgb; // 3 bytes each, no padding
};
Picture thumbnail(VideoSource &v, qint64 us, int height);
// Part of a picture (a fraction of it, 0..1), at most `width` wide.
Picture scaled(const AVFrame *f, const QRectF &part, int width);

// Part of a file without re-encoding. It can only begin at a key frame, so up to a second or so
// earlier. Returns how many seconds were written.
double copyPart(const QString &from, const QString &to, qint64 fromUs, qint64 toUs, const Progress &progress);

struct Plan {
    QList<Footage> cameras;
    QList<QRectF> places; // of each camera in a side-by-side picture, as fractions
    Edit edit;
    QSize size;
    int fps = 0;
};
QSize pickSize(const QList<Footage> &cameras, const Edit &edit);
int pickFps(const QList<Footage> &cameras, const Edit &edit);
double render(const Plan &plan, const QString &path, const Progress &progress);

} // namespace movie
