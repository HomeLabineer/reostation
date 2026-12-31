// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Downloads a stretch of recording, or live video, in the background and hands it to the player.
#pragma once
#include "Boxes.h"
#include "ByteQueue.h"
#include "Recordings.h"
#include <QObject>
#include <functional>
#include <memory>

class RecordingFeed : public QObject
{
    Q_OBJECT
public:
    explicit RecordingFeed(QObject *parent = nullptr) : QObject(parent) {}
    ~RecordingFeed() override { stop(); }
    std::shared_ptr<ByteQueue> start(const bc::Endpoint &ep, const Camera &cam, const QDateTime &from,
                                     const QDateTime &to, bool mainStream);
    std::shared_ptr<ByteQueue> startLive(const bc::Endpoint &ep, const Camera &cam); // in Clear; see LiveLine.h for Fluent
    void stop();
    // The time of day shown at a player position, following gaps in the footage.
    QDateTime timeAt(double seconds) const;
    // What the camera recognised in the picture at that position. Only full-quality video says.
    QList<Box> boxesAt(double seconds) const;

signals:
    void failed(const QString &message);

private:
    struct Job;
    using Source = std::function<void(bc::Session &, const std::function<bool(const QByteArray &)> &)>;
    std::shared_ptr<ByteQueue> run(const QString &place, const bc::Endpoint &ep, const QDateTime &from, const QDateTime &to, qsizetype most, const Source &source);
    std::shared_ptr<Job> m_job;
};
