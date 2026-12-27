// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Work that keeps a connection to a device open until it is stopped. Stopping returns at once, also while the
// device doesn't answer: the connection ends by itself, and whoever comes next at the device waits for that.
#pragma once
#include "BcSession.h"
#include <QMutex>
#include <QSemaphore>
#include <QWaitCondition>
#include <functional>
#include <memory>

// Those told to stop that may still be saying goodbye to their device. For the window's thread.
namespace closing {
using Over = std::shared_ptr<QSemaphore>; // gets its one token when the connection is gone
void add(const QString &place, const Over &over);
QList<Over> at(const QString &place);
// In the thread of the one that comes next: false if they aren't gone in time.
bool wait(const QList<Over> &before, int ms);
} // namespace closing

class LongJob
{
public:
    // What the work gets to see, in its own thread.
    class Run : public std::enable_shared_from_this<Run>
    {
    public:
        bool rest(int ms); // false once stopped
        void with(const bc::Endpoint &ep, const std::function<void(bc::Session &)> &work); // signed in; throws Cancelled once stopped
        void tell(const std::function<void()> &what); // on the window's thread, and only if it isn't stopped by then

    private:
        friend class LongJob;
        QMutex m_mutex;
        QWaitCondition m_wake;
        bool m_stopped = false;
        bc::Session *m_session = nullptr;
        QSemaphore m_over;
    };

    LongJob() = default;
    ~LongJob() { stop(); }
    LongJob(const LongJob &) = delete;
    LongJob &operator=(const LongJob &) = delete;
    // The work must not touch its owner, except inside tell(). At one place the next starts when the last has gone.
    void start(const QString &place, const std::function<void(Run &)> &work);
    void stop();
    bool running() const { return m_run != nullptr; } // started and not stopped

private:
    QString m_place;
    std::shared_ptr<Run> m_run;
};
