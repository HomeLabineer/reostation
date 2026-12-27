// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Devices.h"
#include "Report.h"

#include <QMap>
#include <QMutex>

namespace devices {

static QMutex mutex;
static QMap<int, Device> known;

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

} // namespace devices
