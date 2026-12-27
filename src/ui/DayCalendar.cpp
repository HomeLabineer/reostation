// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "DayCalendar.h"
#include "Theme.h"

#include <QEvent>
#include <QPainter>
#include <QTextCharFormat>
#include <QTimer>
#include <QToolButton>

DayCalendar::DayCalendar(QWidget *parent) : QCalendarWidget(parent)
{
    setVerticalHeaderFormat(NoVerticalHeader);
    setHorizontalHeaderFormat(SingleLetterDayNames);
    // The desktop's own arrows may be dark on dark.
    for (const auto &[button, icon] : {std::pair("qt_calendar_prevmonth", "left"), std::pair("qt_calendar_nextmonth", "right")})
        if (auto *b = findChild<QToolButton *>(QString::fromLatin1(button)))
            b->setIcon(theme::icon(QString::fromLatin1(icon)));
    format();
    untilToday();
    auto *clock = new QTimer(this);
    connect(clock, &QTimer::timeout, this, &DayCalendar::untilToday);
    clock->start(60000);
}

void DayCalendar::untilToday()
{
    const QDate today = QDate::currentDate();
    if (maximumDate() == today)
        return;
    setMaximumDate(today);
    emit currentPageChanged(yearShown(), monthShown()); // whether the new day has recordings isn't known yet
}

void DayCalendar::showEvent(QShowEvent *e)
{
    untilToday();
    QCalendarWidget::showEvent(e);
}

void DayCalendar::setRecorded(const QSet<int> &days, bool complete)
{
    m_days = days;
    m_complete = complete;
    m_year = yearShown();
    m_month = monthShown();
    format();
}

void DayCalendar::format()
{
    QTextCharFormat plain, none; // weekends would be red
    plain.setForeground(theme::now().text);
    QColor faint = theme::now().muted;
    faint.setAlphaF(0.55f);
    none.setForeground(faint);
    for (auto d : {Qt::Saturday, Qt::Sunday})
        setWeekdayTextFormat(d, plain);
    setDateTextFormat({}, {}); // forgets the month before
    if (m_complete)
        for (QDate d(m_year, m_month, 1); d.isValid() && d.month() == m_month; d = d.addDays(1))
            if (!m_days.contains(d.day()))
                setDateTextFormat(d, none);
    updateCells();
}

void DayCalendar::paintCell(QPainter *p, const QRect &r, QDate day) const
{
    QCalendarWidget::paintCell(p, r, day);
    if (day.year() != m_year || day.month() != m_month || !m_days.contains(day.day()))
        return;
    const auto &c = theme::now();
    p->save();
    p->setRenderHint(QPainter::Antialiasing);
    p->setPen(Qt::NoPen);
    p->setBrush(day == selectedDate() ? c.onAccent : c.accent);
    p->drawEllipse(QPointF(r.center().x() + 0.5, r.bottom() - 2.5), 2, 2);
    p->restore();
}

void DayCalendar::changeEvent(QEvent *e)
{
    QCalendarWidget::changeEvent(e);
    if (e->type() == QEvent::PaletteChange)
        format();
}
