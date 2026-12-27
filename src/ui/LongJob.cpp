// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "LongJob.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QHash>
#include <QThreadPool>

namespace closing {

static QHash<QString, QList<std::weak_ptr<QSemaphore>>> places;

static bool gone(const std::weak_ptr<QSemaphore> &w)
{
    const auto over = w.lock();
    return !over || over->available();
}

void add(const QString &place, const Over &over)
{
    places.removeIf([](auto i) { return i->removeIf(gone), i->isEmpty(); });
    if (!over->available())
        places[place] << over;
}

QList<Over> at(const QString &place)
{
    QList<Over> out;
    for (const auto &w : places.value(place))
        if (const auto over = w.lock())
            out << over;
    return out;
}

bool wait(const QList<Over> &before, int ms)
{
    const QDeadlineTimer deadline(ms);
    for (const Over &o : before) {
        if (!o->tryAcquire(1, deadline))
            return false;
        o->release();
    }
    return true;
}

} // namespace closing

bool LongJob::Run::rest(int ms)
{
    QMutexLocker lock(&m_mutex);
    for (const QDeadlineTimer deadline(ms); !m_stopped && !deadline.hasExpired();)
        m_wake.wait(&m_mutex, deadline);
    return !m_stopped;
}

void LongJob::Run::with(const bc::Endpoint &ep, const std::function<void(bc::Session &)> &work)
{
    bc::Session s(ep);
    struct Register {
        Run *run;
        Register(Run *r, bc::Session *s) : run(r)
        {
            QMutexLocker lock(&r->m_mutex);
            if (r->m_stopped)
                throw bc::Cancelled();
            r->m_session = s;
        }
        ~Register() { QMutexLocker lock(&run->m_mutex); run->m_session = nullptr; }
    } reg(this, &s);
    s.login();
    work(s);
}

void LongJob::Run::tell(const std::function<void()> &what)
{
    QMetaObject::invokeMethod(QCoreApplication::instance(), [run = shared_from_this(), what] {
        if (run->rest(0)) // stop() is called on this thread, too, so it can't come in between
            what();
    }, Qt::QueuedConnection);
}

void LongJob::start(const QString &place, const std::function<void(Run &)> &work)
{
    stop();
    m_place = place;
    m_run = std::make_shared<Run>();
    // In the pool, which the program waits for before it ends.
    QThreadPool::globalInstance()->start([run = m_run, work, before = closing::at(place)] {
        // They have been told to stop, and nothing in a session waits for long.
        closing::wait(before, 30000);
        if (run->rest(0))
            work(*run);
        run->m_over.release();
    });
}

void LongJob::stop()
{
    const auto run = std::exchange(m_run, nullptr);
    if (!run)
        return;
    {
        QMutexLocker lock(&run->m_mutex);
        run->m_stopped = true;
        if (run->m_session)
            run->m_session->cancel();
        run->m_wake.wakeAll();
    }
    closing::add(m_place, closing::Over(run, &run->m_over));
}
