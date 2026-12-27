// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "DoorWatch.h"
#include "Devices.h"
#include "Report.h"
#include "Talk.h"

void DoorWatch::stop()
{
    m_job.stop();
    m_ringing.clear();
}

void DoorWatch::start(const bc::Endpoint &ep)
{
    stop();
    m_job.start(QStringLiteral("events %1:%2").arg(ep.host).arg(ep.port), [this, ep](LongJob::Run &run) {
        for (int wait = 5000;; wait = qMin(wait * 2, 120000)) {
            try {
                run.with(ep, [&](bc::Session &s) {
                    s.listen([&](const QByteArray &xml) {
                        wait = 5000;
                        if (xml.contains("<AlarmEvent"))
                            run.tell([this, xml] { take(xml); });
                    });
                });
            } catch (const bc::Rejected &) { // until someone types another password
                return;
            } catch (const bc::Cancelled &) {
            } catch (const std::exception &e) { // nothing to tell: live video says so when the recorder is gone
                logbook::add(QStringLiteral("events"), QString::fromUtf8(e.what()));
            }
            if (!run.rest(wait))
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
