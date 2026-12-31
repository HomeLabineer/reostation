// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "RecordingFeed.h"
#include "LongJob.h"
#include "Remuxer.h"
#include "Report.h"
#include "StreamClock.h"

#include <QCoreApplication>
#include <QMutex>
#include <QPointer>
#include <atomic>
#include <QTimeZone>
#include <QThread>
#include <QThreadPool>

struct RecordingFeed::Job {
    explicit Job(qsizetype most) : queue(std::make_shared<ByteQueue>(most)) {}
    std::shared_ptr<ByteQueue> queue;
    QDateTime from;
    QString place;
    std::atomic<bool> stopped{false};
    QSemaphore closed; // released once the recorder is done with it
    QMutex mutex;
    bc::Session *session = nullptr;
    StreamClock clock;
    QList<std::pair<qint64, QList<Box>>> boxes;
};

std::shared_ptr<ByteQueue> RecordingFeed::start(const bc::Endpoint &ep, const Camera &cam, const QDateTime &from,
                                                const QDateTime &to, bool mainStream)
{
    // Several players may show recordings of one camera, so only this one's own earlier ones count.
    return run(QStringLiteral("recording %1").arg(quintptr(this)), ep, from, to, 8 << 20 /* the player keeps more */, [=](bc::Session &s, const auto &sink) { recordings::fetch(s, cam, from, to, mainStream, sink); });
}

std::shared_ptr<ByteQueue> RecordingFeed::startLive(const bc::Endpoint &ep, const Camera &cam)
{
    const QDateTime now = QDateTime::currentDateTime();
    return run(QStringLiteral("live %1:%2 %3").arg(ep.host).arg(ep.port).arg(cam.channel), ep, now, now.addYears(1), 24 << 20, [=](bc::Session &s, const auto &sink) { recordings::live(s, cam, sink); });
}

std::shared_ptr<ByteQueue> RecordingFeed::run(const QString &place, const bc::Endpoint &ep, const QDateTime &from, const QDateTime &to, qsizetype most, const Source &source)
{
    stop();
    auto job = std::make_shared<Job>(most);
    job->from = from;
    job->place = place;
    m_job = job;
    QPointer<RecordingFeed> self(this);
    QObject *app = QCoreApplication::instance();
    QThreadPool::globalInstance()->start([=, before = closing::at(place)] {
        struct Closed {
            Job *job;
            ~Closed() { job->closed.release(); }
        } closed{job.get()};
        // One at a time for each camera. Of many quick jumps, those in between never reach the recorder.
        closing::wait(before, 6000);
        QString error;
        bool begun = false;
        const auto play = [&] {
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
            qint64 firstUs = 0;
            MediaParser parser([&](MediaFrame &&f) {
                if (f.kind == MediaFrame::Video && f.key) {
                    if (!begun)
                        firstUs = f.us;
                    begun = true;
                    if (const QDateTime t = readClock(f.wallClock, expected); t.isValid() && t >= from.addSecs(-60) && t <= to.addSecs(60)) {
                        expected = t;
                        QMutexLocker lock(&job->mutex);
                        job->clock.add(f.us - firstUs, t.toMSecsSinceEpoch());
                    }
                }
                if (f.kind == MediaFrame::Video && begun) {
                    if (const FrameBoxes b = boxes::parse(f.extra, f.key); b.known) {
                        QMutexLocker lock(&job->mutex);
                        auto &all = job->boxes;
                        const qint64 us = qMax(f.us - firstUs - b.lagUs, all.isEmpty() ? 0 : all.last().first);
                        if (all.isEmpty() || !all.last().second.isEmpty() || !b.boxes.isEmpty())
                            all.append({us, b.boxes});
                        if (all.size() > 40000) // hours of watching
                            all.remove(0, 10000);
                    }
                }
                out.add(std::move(f));
            });
            source(s, [&](const QByteArray &d) {
                parser.feed(d);
                return !job->stopped.load();
            });
            if (!job->stopped)
                out.finish();
        };
        // Right after other recordings were closed the recorder may still be busy with them, and
        // refuses or hangs up. A refusal also means there is no footage, so ask only a few times.
        for (int attempt = 1; !job->stopped; ++attempt) {
            try {
                play();
                break;
            } catch (const bc::Busy &e) {
                error = QString::fromUtf8(e.what());
                if (begun || attempt == 3)
                    break;
                for (int i = 0; i < 7 * attempt && !job->stopped; ++i)
                    QThread::msleep(100);
                error.clear();
            } catch (const std::exception &e) {
                error = QString::fromUtf8(e.what());
                break;
            }
        }
        job->queue->finish();
        if (!error.isEmpty() && !job->stopped)
            logbook::add(QStringLiteral("video"), error);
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
    closing::add(m_job->place, closing::Over(m_job, &m_job->closed));
    m_job.reset();
}

QDateTime RecordingFeed::timeAt(double seconds) const
{
    if (!m_job)
        return {};
    const qint64 us = qint64(seconds * 1e6);
    QMutexLocker lock(&m_job->mutex);
    const auto ms = m_job->clock.at(us);
    return ms ? QDateTime::fromMSecsSinceEpoch(*ms) : m_job->from.addMSecs(us / 1000);
}

QList<Box> RecordingFeed::boxesAt(double seconds) const
{
    if (!m_job)
        return {};
    const qint64 us = qint64(seconds * 1e6);
    QMutexLocker lock(&m_job->mutex);
    const auto &b = m_job->boxes;
    auto it = std::upper_bound(b.begin(), b.end(), us, [](qint64 v, const auto &e) { return v < e.first; });
    if (it == b.begin())
        return {};
    --it;
    return us - it->first < 1'500'000 ? it->second : QList<Box>(); // no news for that long means it's gone
}
