// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Devices.h"
#include "Report.h"

#include <QMap>
#include <QMutex>
#include <QTimeZone>

namespace devices {

static QMutex mutex;
static QMap<int, Device> known;
static QMap<int, qint64> off;

void set(const Device &d)
{
    logbook::secret(d.ep.password);
    QMutexLocker lock(&mutex);
    known[d.number] = d;
}

void remove(int number)
{
    QMutexLocker lock(&mutex);
    known.remove(number);
    off.remove(number);
}

QList<Device> all()
{
    QMutexLocker lock(&mutex);
    return known.values();
}

Device get(int number)
{
    QMutexLocker lock(&mutex);
    return known.value(number);
}

void setAhead(int number, qint64 seconds)
{
    QMutexLocker lock(&mutex);
    off[number] = seconds;
}

qint64 ahead(int channel)
{
    QMutexLocker lock(&mutex);
    return off.value(numberOf(channel));
}

QDateTime moved(const QDateTime &t, qint64 seconds)
{
    if (!seconds)
        return t;
    const QDateTime dial = QDateTime(t.date(), t.time(), QTimeZone::UTC).addSecs(seconds);
    return QDateTime(dial.date(), dial.time());
}

} // namespace devices
