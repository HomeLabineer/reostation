// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// A calendar with a dot under every day that has recordings.
#pragma once
#include <QCalendarWidget>
#include <QSet>

class DayCalendar : public QCalendarWidget
{
    Q_OBJECT
public:
    explicit DayCalendar(QWidget *parent = nullptr);
    // Of the month that is shown. While not every camera has answered (complete is off), no day is dimmed yet.
    void setRecorded(const QSet<int> &days, bool complete);
    QSet<int> recorded() const { return m_days; }
    bool complete() const { return m_complete; }

protected:
    void paintCell(QPainter *p, const QRect &r, QDate day) const override;
    void changeEvent(QEvent *e) override;

private:
    void format();

    QSet<int> m_days;
    bool m_complete = false;
    int m_year = 0, m_month = 0;
};
