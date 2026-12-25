// Downloads a stretch of recording in the background and hands it to the player.
#pragma once
#include "ByteQueue.h"
#include "Recordings.h"
#include <QObject>
#include <memory>

class RecordingFeed : public QObject
{
    Q_OBJECT
public:
    explicit RecordingFeed(QObject *parent = nullptr) : QObject(parent) {}
    ~RecordingFeed() override { stop(); }
    std::shared_ptr<ByteQueue> start(const bc::Endpoint &ep, const Camera &cam, const QDateTime &from,
                                     const QDateTime &to, bool mainStream);
    void stop();
    // The time of day shown at a player position, following gaps in the footage.
    QDateTime timeAt(double seconds) const;

signals:
    void failed(const QString &message);

private:
    struct Job;
    std::shared_ptr<Job> m_job;
};
