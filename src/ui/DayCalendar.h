// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// A calendar with a dot under every day that has recordings.
#pragma once
#include <QCalendarWidget>
#include <QSet>

// One day or several, as picked with Ctrl and Shift like files in a file manager.
struct DayChoice {
    static constexpr int Most = 14; // each is looked up camera by camera
    QList<QDate> days; // the newest first
    QDate from;        // where a range starts: the day clicked last without Shift

    DayChoice() = default;
    explicit DayChoice(const QList<QDate> &some); // in any order; the newest ones if there are too many
    // Ctrl adds or removes a day, Shift takes a range, both together add one. The last day stays.
    // False if that would be too many; then nothing changes.
    bool click(const QDate &day, Qt::KeyboardModifiers held);
    static QString name(const QDate &day, const QDate &today);
    QString name(const QDate &today) const; // short, for a button
    QString list() const; // every one of them
};

class DayCalendar : public QCalendarWidget
{
    Q_OBJECT
public:
    explicit DayCalendar(QWidget *parent = nullptr);
    // Of the month that is shown. While not every camera has answered (complete is off), no day is dimmed yet.
    void setRecorded(const QSet<int> &days, bool complete);
    QSet<int> recorded() const { return m_days; }
    bool complete() const { return m_complete; }
    void untilToday(); // the last day to pick; by itself it goes on after midnight
    // From the first call on, several days can be picked, and today has a ring around it.
    void setChosen(const QList<QDate> &days);
    const DayChoice &chosen() const { return m_choice; }

signals:
    void picked(const QList<QDate> &days, bool more); // more: with Ctrl or Shift, so another may follow
    void tooMany();

protected:
    void paintCell(QPainter *p, const QRect &r, QDate day) const override;
    void changeEvent(QEvent *e) override;
    void showEvent(QShowEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void format();
    void pick(const QDate &day, Qt::KeyboardModifiers held);
    void tell(); // what is picked, to the eye and to a screen reader
    void paintOwn(QPainter *p, const QRect &r, const QDate &day) const;

    QSet<int> m_days;
    bool m_complete = false;
    int m_year = 0, m_month = 0;
    DayChoice m_choice;
    QWidget *m_view; // where the days are
    bool m_keys = false; // the keyboard is being used, so show where it is
    Qt::KeyboardModifiers m_held; // during the click that is being handled
};
