#include "RecordingFeed.h"
#include "Remuxer.h"

#include <QCoreApplication>
#include <QMutex>
#include <QPointer>
#include <atomic>
#include <QTimeZone>
#include <QThreadPool>

struct RecordingFeed::Job {
    std::shared_ptr<ByteQueue> queue = std::make_shared<ByteQueue>();
    QDateTime from;
    std::atomic<bool> stopped{false};
    QMutex mutex;
    bc::Session *session = nullptr;
    QList<std::pair<qint64, QDateTime>> keys;
};

// The stream carries the device's clock, as real seconds or as local time counted like UTC.
static QDateTime readClock(quint32 clock, const QDateTime &expected)
{
    if (!clock)
        return {};
    const QDateTime real = QDateTime::fromSecsSinceEpoch(clock);
    const QDateTime utc = QDateTime::fromSecsSinceEpoch(clock, QTimeZone::utc());
    const QDateTime naive(utc.date(), utc.time());
    const QDateTime best = qAbs(real.secsTo(expected)) <= qAbs(naive.secsTo(expected)) ? real : naive;
    return best;
}

std::shared_ptr<ByteQueue> RecordingFeed::start(const bc::Endpoint &ep, const Camera &cam, const QDateTime &from,
                                                const QDateTime &to, bool mainStream)
{
    stop();
    auto job = std::make_shared<Job>();
    job->from = from;
    m_job = job;
    QPointer<RecordingFeed> self(this);
    QObject *app = QCoreApplication::instance();
    QThreadPool::globalInstance()->start([=] {
        QString error;
        try {
            bc::Session s(ep);
            {
                QMutexLocker lock(&job->mutex);
                job->session = &s;
            }
            // Clears the pointer before the session goes away, however this block ends.
            struct Release {
                Job *job;
                ~Release() { QMutexLocker lock(&job->mutex); job->session = nullptr; }
            } release{job.get()};
            if (job->stopped)
                return;
            s.login();
            Remuxer out = Remuxer::toStream([&](const QByteArray &d) { return job->queue->push(d); });
            QDateTime expected = from;
            bool begun = false;
            qint64 firstUs = 0;
            MediaParser parser([&](MediaFrame &&f) {
                if (f.kind == MediaFrame::Video && f.key) {
                    if (!begun)
                        firstUs = f.us;
                    begun = true;
                    if (const QDateTime t = readClock(f.wallClock, expected); t.isValid() && t >= from.addSecs(-60) && t <= to.addSecs(60)) {
                        expected = t;
                        QMutexLocker lock(&job->mutex);
                        job->keys.append({f.us - firstUs, t});
                    }
                }
                out.add(std::move(f));
            });
            recordings::fetch(s, cam, from, to, mainStream, [&](const QByteArray &d) {
                parser.feed(d);
                return !job->stopped.load();
            });
            if (!job->stopped)
                out.finish();
        } catch (const std::exception &e) {
            error = QString::fromUtf8(e.what());
        }
        job->queue->finish();
        if (!error.isEmpty() && !job->stopped)
            QMetaObject::invokeMethod(app, [=] {
                if (self && self->m_job == job)
                    emit self->failed(error);
            }, Qt::QueuedConnection);
    });
    return job->queue;
}

void RecordingFeed::stop()
{
    if (!m_job)
        return;
    m_job->stopped = true;
    m_job->queue->abort();
    {
        QMutexLocker lock(&m_job->mutex);
        if (m_job->session)
            m_job->session->cancel();
    }
    m_job.reset();
}

QDateTime RecordingFeed::timeAt(double seconds) const
{
    if (!m_job)
        return {};
    const qint64 us = qint64(seconds * 1e6);
    QMutexLocker lock(&m_job->mutex);
    const auto &k = m_job->keys;
    auto it = std::upper_bound(k.begin(), k.end(), us, [](qint64 v, const auto &e) { return v < e.first; });
    if (it == k.begin())
        return m_job->from.addMSecs(us / 1000);
    --it;
    return it->second.addMSecs((us - it->first) / 1000);
}
