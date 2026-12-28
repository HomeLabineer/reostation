// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Detections and recorded video, over the native protocol. Blocking; use a worker thread.
#pragma once
#include "BcSession.h"
#include "NvrHttp.h"
#include "StreamClock.h"

struct Detection {
    enum Kind { Motion = 1, Person = 2, Vehicle = 4, Animal = 8, Visitor = 16, Other = 32,
        Package = 64, Zone = 128, // a line crossed, a zone entered, something left or taken there
        Special = Package | Zone };
    QDateTime start, end;
    int kinds = 0;
};

namespace recordings {

int kindsFromText(const QByteArray &alarmType);
QList<Detection> parseDetections(const QByteArray &xml, bool *finished);
QList<Detection> detections(bc::Session &s, const Camera &cam, const QDateTime &start, const QDateTime &end);

// Delivers the raw media of a time range; sink returns false to stop.
void fetch(bc::Session &s, const Camera &cam, const QDateTime &start, const QDateTime &end, bool mainStream,
           const std::function<bool(const QByteArray &)> &sink);

// The same for what the camera sees now, in full quality; runs until sink returns false.
void live(bc::Session &s, const Camera &cam, const std::function<bool(const QByteArray &)> &sink);
// Asks for live video, and names it when it is to stop. Fluent streams of several cameras go side by side on one
// connection, but only with a handle each: a new one with the same handle takes the place of the old one.
QByteArray preview(const Camera &cam, bool mainStream);

struct Clip {
    QString path;
    double seconds = 0;
    bool audio = false;
    StreamClock clock; // when each part of it was recorded
};
// Saves a time range as an MP4 without re-encoding. The file appears only once complete.
Clip save(const bc::Endpoint &ep, const Camera &cam, const QDateTime &start, const QDateTime &end, bool mainStream,
          const QString &path, const std::function<bool(double)> &progress);

} // namespace recordings
