// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// What the events page and the alerts beside live video ask a recorder for.
#pragma once
#include "EventStore.h"
#include "NvrHttp.h"
#include <QMutex>
#include <atomic>
#include <functional>
#include <memory>

// One thing a recorder is asked for. It runs in a worker thread and can be called off from any other.
class EventJob
{
public:
    // Signs in and does the work. A recorder that is busy is asked again, `attempts` times in all.
    void run(const bc::Endpoint &ep, const std::function<void(bc::Session &)> &work, int attempts = 3);
    void cancel();
    bool cancelled() const { return m_cancelled; }
    bool signedIn() const { return m_in; } // so a failure is about what was asked, not about the recorder
    // Makes the pictures of an event, the three of a row or one for every second, and puts them on disk.
    // `got` is told about each on the main thread, unless the job was called off by then.
    static void pictures(const std::shared_ptr<EventJob> &job, const Camera &cam, const Detection &what, bool seconds, const QString &folder, int attempts,
                         const std::function<void(EventStore::Role role, int offset, const QImage &image)> &got);

private:
    QMutex m_mutex;
    bc::Session *m_session = nullptr;
    std::atomic<bool> m_cancelled{false}, m_in{false};
};
