// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "DoorWatch.h"
#include "Devices.h"
#include "Report.h"
#include "Talk.h"

#include <QCoreApplication>
#include <QMutex>
#include <QPointer>
#include <QWaitCondition>
#include <thread>

struct DoorWatch::Job {
    QMutex mutex;
    QWaitCondition wake;
    bool stopped = false;
    bc::Session *session = nullptr;
    std::thread thread;
};

DoorWatch::~DoorWatch() { stop(); }

void DoorWatch::stop()
{
    if (const auto job = std::exchange(m_job, nullptr)) {
        {
            QMutexLocker lock(&job->mutex);
            job->stopped = true;
            if (job->session)
                job->session->cancel();
            job->wake.wakeAll();
        }
        job->thread.join();
    }
    m_ringing.clear();
}

void DoorWatch::start(const bc::Endpoint &ep)
{
    stop();
    m_job = std::make_shared<Job>();
    QPointer<DoorWatch> self(this);
    m_job->thread = std::thread([job = m_job, ep, self] {
        for (int wait = 5000;; wait = qMin(wait * 2, 120000)) {
            try {
                bc::Session s(ep);
                {
                    QMutexLocker lock(&job->mutex);
                    if (job->stopped)
                        return;
                    job->session = &s;
                }
                struct Gone {
                    Job *job;
                    ~Gone()
                    {
                        QMutexLocker lock(&job->mutex);
                        job->session = nullptr;
                    }
                } gone{job.get()};
                s.login();
                s.listen([&](const QByteArray &xml) {
                    wait = 5000;
                    if (xml.contains("<AlarmEvent"))
                        QMetaObject::invokeMethod(QCoreApplication::instance(), [self, job, xml] {
                            if (self && self->m_job == job)
                                self->take(xml);
                        }, Qt::QueuedConnection);
                });
            } catch (const bc::Rejected &) { // until someone types another password
                return;
            } catch (const bc::Cancelled &) {
            } catch (const std::exception &e) { // nothing to tell: live video says so when the recorder is gone
                logbook::add(QStringLiteral("events"), QString::fromUtf8(e.what()));
            }
            QMutexLocker lock(&job->mutex);
            if (!job->stopped)
                job->wake.wait(&job->mutex, wait);
            if (job->stopped)
                return;
        }
    });
}

void DoorWatch::take(const QByteArray &events)
{
    const int base = devices::base(m_number);
    for (const alerts::Seen &s : alerts::parse(events))
        emit seen({s.channel + base, s.kinds});
    const QList<int> now = talk::ringing(events);
    for (int ch : now)
        if (!m_ringing.contains(ch))
            emit rang(ch + base);
    // A message need not mention every camera; only those it does mention are known to be quiet again.
    for (int ch : QList<int>(m_ringing))
        if (!now.contains(ch) && events.contains("<channelId>" + QByteArray::number(ch) + "</channelId>"))
            m_ringing.removeAll(ch);
    for (int ch : now)
        if (!m_ringing.contains(ch))
            m_ringing << ch;
}
