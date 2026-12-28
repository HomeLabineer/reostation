// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// A bounded pipe between the thread that downloads and the one that plays.
#pragma once
#include <QByteArray>
#include <QMutex>
#include <QWaitCondition>

class ByteQueue
{
public:
    explicit ByteQueue(qsizetype limit = 24 * 1024 * 1024) : m_limit(limit) {}
    bool push(const QByteArray &data); // waits while full; false once aborted
    bool offer(const QByteArray &data); // never waits; false if it is full, or aborted
    qint64 read(char *out, qint64 max); // waits while empty; 0 at the end, -1 once aborted
    void finish();
    void abort();

private:
    bool add(const QByteArray &data);
    QMutex m_mutex;
    QWaitCondition m_changed;
    QByteArray m_data;
    qsizetype m_at = 0;
    qsizetype m_limit;
    bool m_finished = false, m_aborted = false;
};
