// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Listens to the recorder for what its cameras notice right now, and for someone pressing a doorbell.
#pragma once
#include "Alerts.h"
#include "LongJob.h"
#include <QObject>

class DoorWatch : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
    void setNumber(int n) { m_number = n; } // of the recorder, see Devices
    int number() const { return m_number; }
    void start(const bc::Endpoint &ep);
    void stop();
    bool running() const { return m_job.running(); }
    void take(const QByteArray &events); // what the recorder sent

signals:
    void rang(int channel);
    void seen(const alerts::Seen &what); // whenever a camera is mentioned, also when it is quiet again

private:
    LongJob m_job;
    QList<int> m_ringing;
    int m_number = 0;
};
