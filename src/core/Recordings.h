// Detections and recorded video, over the native protocol. Blocking; use a worker thread.
#pragma once
#include "BcSession.h"
#include "NvrHttp.h"

struct Detection {
    enum Kind { Motion = 1, Person = 2, Vehicle = 4, Animal = 8, Visitor = 16, Other = 32 };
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

struct Clip {
    QString path;
    double seconds = 0;
    bool audio = false;
};
// Saves a time range as an MP4 without re-encoding. The file appears only once complete.
Clip save(const bc::Endpoint &ep, const Camera &cam, const QDateTime &start, const QDateTime &end, bool mainStream,
          const QString &path, const std::function<bool(double)> &progress);

} // namespace recordings
