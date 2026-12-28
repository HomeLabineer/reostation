// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ByteQueue.h"

#include <cstring>

bool ByteQueue::push(const QByteArray &data)
{
    QMutexLocker lock(&m_mutex);
    while (!m_aborted && m_data.size() - m_at > m_limit)
        m_changed.wait(&m_mutex);
    return add(data);
}

bool ByteQueue::offer(const QByteArray &data)
{
    QMutexLocker lock(&m_mutex);
    return m_data.size() - m_at <= m_limit && add(data);
}

bool ByteQueue::add(const QByteArray &data)
{
    if (m_aborted)
        return false;
    if (m_at > (1 << 20)) {
        m_data.remove(0, m_at);
        m_at = 0;
    }
    m_data += data;
    m_changed.wakeAll();
    return true;
}

qint64 ByteQueue::read(char *out, qint64 max)
{
    QMutexLocker lock(&m_mutex);
    while (!m_aborted && !m_finished && m_data.size() == m_at)
        m_changed.wait(&m_mutex);
    if (m_aborted)
        return -1;
    const qint64 n = qMin<qint64>(max, m_data.size() - m_at);
    std::memcpy(out, m_data.constData() + m_at, size_t(n));
    m_at += n;
    m_changed.wakeAll();
    return n;
}

void ByteQueue::finish()
{
    QMutexLocker lock(&m_mutex);
    m_finished = true;
    m_changed.wakeAll();
}

void ByteQueue::abort()
{
    QMutexLocker lock(&m_mutex);
    m_aborted = true;
    m_changed.wakeAll();
}
