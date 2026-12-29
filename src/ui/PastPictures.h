// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Small pictures of a recording at any moment, for the timeline. Asks for one at a time, over a connection of its
// own that is closed again soon after, and keeps them on disk.
#pragma once
#include "Devices.h"
#include "NvrHttp.h"
#include <QCache>
#include <QDateTime>
#include <QImage>
#include <QObject>
#include <QPointer>
#include <QThread>
#include <memory>
#include <optional>

class PastPictures : public QObject
{
    Q_OBJECT
public:
    static constexpr int Width = 240;
    explicit PastPictures(QObject *parent = nullptr);
    ~PastPictures() override;
    // The moment to show for `t`: on a grid that follows the zoom, but always inside the same recording.
    // Nothing if there is none.
    static std::optional<QDateTime> moment(const QList<Span> &footage, const QDateTime &t, double secondsPerPixel);
    QImage known(const Camera &cam, const QDateTime &at); // null if it has to be asked for
    void want(const Camera &cam, const QDateTime &at); // instead of what was wanted before
    void fill(const Camera &cam, const QList<QDateTime> &all); // one after the other, whenever nothing else is wanted; replaces the last list
    void leave(); // forgets what is wanted and hangs up
    bool resting() const { return m_failures >= 3; } // it didn't work a few times, so it stays quiet until leave()
    void setFolder(const QString &folder) { m_folder = folder; }

signals:
    void filled(); // nothing of the last list is left, whether all of it came or not
    void got(int channel, const QDateTime &at, const QImage &image);

private:
    struct Line;
    QString name(const Camera &cam, const QDateTime &at) const;
    std::shared_ptr<Line> line(); // starts its thread
    void taken(int channel, const QString &name, const QDateTime &at, const QImage &image, bool rejected);
    std::shared_ptr<Line> m_line; // shared with its thread
    QPointer<QThread> m_thread;
    QCache<QString, QImage> m_near{400};
    QString m_folder;
    int m_failures = 0, m_saved = 0;
};
