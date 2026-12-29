// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "TimelinePreview.h"
#include "Timeline.h"

#include <QTimer>

TimelinePreview::TimelinePreview(Timeline *line, QWidget *page) : QLabel(page), m_line(line)
{
    setObjectName(QStringLiteral("preview"));
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setStyleSheet(QStringLiteral("#preview{background:#0b0c0f;border:2px solid #0b0c0f;border-radius:4px}"));
    hide();
    m_past = new PastPictures(this);
    m_later = new QTimer(this); // not for every place the pointer passes on its way
    m_later->setSingleShot(true);
    m_later->setInterval(120);
    connect(m_later, &QTimer::timeout, this, &TimelinePreview::ask);
    connect(line, &Timeline::hovered, this, &TimelinePreview::hover);
    connect(m_past, &PastPictures::got, this, [this](int channel, const QDateTime &at, const QImage &image) {
        if (m_at.isValid() && channel == m_cam.channel && at == m_at)
            put(image);
    });
}

void TimelinePreview::setOn(bool on)
{
    m_on = on;
    if (!on)
        drop();
}

void TimelinePreview::drop()
{
    m_later->stop();
    m_at = {};
    hide();
}

void TimelinePreview::leave()
{
    drop();
    m_past->leave();
}

void TimelinePreview::hover(const QDateTime &t, double x)
{
    const auto from = m_on && t.isValid() && source ? source() : std::nullopt;
    const auto at = from && !from->cam.battery ? PastPictures::moment(from->footage, t, m_line->secondsPerPixel()) : std::nullopt;
    if (!at) {
        drop();
        return;
    }
    m_x = x;
    if (*at == m_at && m_cam.channel == from->cam.channel) {
        if (!isHidden())
            place(); // along with the pointer
        return;
    }
    m_at = *at;
    m_cam = from->cam;
    if (const QImage now = m_past->known(m_cam, m_at); !now.isNull()) {
        m_later->stop();
        put(now);
    } else {
        hide(); // rather none than one of another time
        m_later->start();
    }
}

void TimelinePreview::ask()
{
    if (!m_at.isValid())
        return;
    if (ready && !ready())
        m_later->start();
    else
        m_past->want(m_cam, m_at);
}

void TimelinePreview::put(const QImage &image)
{
    setPixmap(QPixmap::fromImage(image));
    adjustSize();
    place();
    show();
    raise();
}

void TimelinePreview::place()
{
    const QPoint top = m_line->mapTo(parentWidget(), QPoint(0, 0));
    move(qBound(top.x(), top.x() + int(m_x) - width() / 2, qMax(top.x(), top.x() + m_line->width() - width())), (m_above && m_above->isVisible() ? m_above->mapTo(parentWidget(), QPoint(0, 0)).y() : top.y()) - height() - 6);
}
