// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "EventWork.h"
#include "Devices.h"

#include <QCoreApplication>
#include <QThread>

void EventJob::run(const bc::Endpoint &ep, const std::function<void(bc::Session &)> &work, int attempts)
{
    for (int attempt = 1;; ++attempt) {
        try {
            bc::Session s(ep);
            struct Register {
                EventJob *job;
                Register(EventJob *j, bc::Session *s) : job(j)
                {
                    QMutexLocker lock(&j->m_mutex);
                    if (j->m_cancelled)
                        throw bc::Cancelled();
                    j->m_session = s;
                }
                ~Register() { QMutexLocker lock(&job->m_mutex); job->m_session = nullptr; }
            } reg(this, &s);
            s.login();
            m_in = true;
            work(s);
            return;
        } catch (const bc::Busy &) {
            if (attempt >= attempts)
                throw;
        }
        for (int i = 0; i < 7 * attempt; ++i) {
            if (m_cancelled)
                throw bc::Cancelled();
            QThread::msleep(100);
        }
    }
}

void EventJob::cancel()
{
    QMutexLocker lock(&m_mutex);
    m_cancelled = true;
    if (m_session)
        m_session->cancel();
}

void EventJob::pictures(const std::shared_ptr<EventJob> &job, const Camera &cam, const Detection &what, bool seconds, const QString &folder, int attempts,
                        const std::function<void(EventStore::Role, int, const QImage &)> &got)
{
    const QString key = EventStore::key(cam.channel, what);
    job->run(devices::of(cam.channel).ep, [&](bc::Session &s) {
        const auto sink = [&](eventpictures::Shot &&shot) {
            const QImage image = EventStore::image(shot.picture);
            EventStore::save(folder, key, shot.role, shot.offset, image);
            QMetaObject::invokeMethod(QCoreApplication::instance(), [=, role = shot.role, offset = shot.offset] {
                if (!job->cancelled())
                    got(role, offset, image);
            }, Qt::QueuedConnection);
            return !job->cancelled();
        };
        seconds ? eventpictures::seconds(s, cam, what, EventStore::Width, sink) : eventpictures::summary(s, cam, what, EventStore::Width, sink);
    }, attempts);
    if (seconds && !job->cancelled())
        EventStore::saveFinished(folder, key);
}
