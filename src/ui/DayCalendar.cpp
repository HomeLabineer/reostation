// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "DayCalendar.h"
#include "Theme.h"

#include <QAbstractItemView>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QTextCharFormat>
#include <QTimer>
#include <QToolButton>
#include <algorithm>

DayChoice::DayChoice(const QList<QDate> &some) : days(some)
{
    days.removeIf([](const QDate &d) { return !d.isValid(); });
    std::sort(days.begin(), days.end(), std::greater<>());
    days.erase(std::unique(days.begin(), days.end()), days.end());
    days = days.first(qMin<qsizetype>(days.size(), Most));
    from = days.value(0);
}

bool DayChoice::click(const QDate &day, Qt::KeyboardModifiers held)
{
    const bool add = held & Qt::ControlModifier, range = held & Qt::ShiftModifier && from.isValid();
    QList<QDate> some = add ? days : QList<QDate>();
    if (range) {
        const QDate last = qMax(from, day);
        if (qAbs(from.daysTo(day)) >= Most)
            return false;
        for (QDate d = qMin(from, day); d <= last; d = d.addDays(1))
            some << d;
    } else if (!add || !some.removeOne(day)) {
        some << day;
    } else if (some.isEmpty()) {
        some << day; // one there has to be
    }
    if (QSet<QDate>(some.begin(), some.end()).size() > Most)
        return false;
    const QDate start = range ? from : day;
    *this = DayChoice(some);
    from = start;
    return true;
}

QString DayChoice::name(const QDate &day, const QDate &today)
{
    return day == today ? DayCalendar::tr("Today") : day == today.addDays(-1) ? DayCalendar::tr("Yesterday") : day.toString(QStringLiteral("ddd d MMM yyyy"));
}

QString DayChoice::name(const QDate &today) const
{
    if (days.isEmpty())
        return {};
    const QDate last = days.first(), first = days.last();
    if (days.size() == 1)
        return name(last, today);
    if (first.daysTo(last) != days.size() - 1)
        return DayCalendar::tr("%1 days").arg(days.size());
    const bool sameMonth = first.month() == last.month(); // of two weeks at most, so the year is the same
    return DayCalendar::tr("%1 – %2").arg(first.toString(sameMonth ? QStringLiteral("d") : QStringLiteral("d MMM")), last.toString(last.year() == today.year() ? QStringLiteral("d MMM") : QStringLiteral("d MMM yyyy")));
}

QString DayChoice::list() const
{
    QStringList all;
    for (const QDate &d : days)
        all << d.toString(QStringLiteral("ddd d MMM"));
    return all.join(QStringLiteral(", "));
}

DayCalendar::DayCalendar(QWidget *parent) : QCalendarWidget(parent)
{
    setVerticalHeaderFormat(NoVerticalHeader);
    setHorizontalHeaderFormat(SingleLetterDayNames);
    // The desktop's own arrows may be dark on dark.
    for (const auto &[button, icon] : {std::pair("qt_calendar_prevmonth", "left"), std::pair("qt_calendar_nextmonth", "right")})
        if (auto *b = findChild<QToolButton *>(QString::fromLatin1(button)))
            b->setIcon(theme::icon(QString::fromLatin1(icon)));
    auto *view = findChild<QAbstractItemView *>();
    m_view = view->viewport();
    for (QWidget *w : {static_cast<QWidget *>(view), m_view})
        w->installEventFilter(this);
    connect(this, &QCalendarWidget::clicked, this, [this](const QDate &d) { pick(d, m_held); });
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

void DayCalendar::setChosen(const QList<QDate> &days)
{
    if (DayChoice next(days); next.days != m_choice.days) { // or else they come from here, and the month stays
        m_choice = next;
        if (!next.days.isEmpty())
            setSelectedDate(next.from);
    }
    setDateEditEnabled(false); // typing a date only moved to it
    tell();
}

void DayCalendar::tell()
{
    m_view->parentWidget()->setAccessibleDescription(tr("Picked: %1").arg(m_choice.list()));
    updateCells();
}

void DayCalendar::pick(const QDate &day, Qt::KeyboardModifiers held)
{
    if (m_choice.days.isEmpty()) // only one at a time here
        return;
    held &= Qt::ControlModifier | Qt::ShiftModifier;
    if (m_choice.click(day, held))
        emit picked(m_choice.days, held);
    else
        emit tooMany();
    tell();
}

// The calendar doesn't tell which keys were held. They are taken from the event itself, since not every desktop
// says so at other times.
bool DayCalendar::eventFilter(QObject *o, QEvent *e)
{
    if (o == m_view && e->type() == QEvent::MouseButtonRelease) {
        m_held = static_cast<QMouseEvent *>(e)->modifiers();
        m_keys = false;
    } else if (o != m_view && e->type() == QEvent::KeyPress && !m_choice.days.isEmpty()) {
        const auto *k = static_cast<QKeyEvent *>(e);
        m_keys = true;
        updateCells();
        if (k->key() == Qt::Key_Space || k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter) {
            if (!k->isAutoRepeat())
                pick(selectedDate(), k->modifiers());
            return true;
        }
    }
    return QCalendarWidget::eventFilter(o, e);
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
    const bool several = !m_choice.days.isEmpty();
    if (several)
        paintOwn(p, r, day);
    else
        QCalendarWidget::paintCell(p, r, day);
    if (day.year() != m_year || day.month() != m_month || !m_days.contains(day.day()))
        return;
    const auto &c = theme::now();
    p->save();
    p->setRenderHint(QPainter::Antialiasing);
    p->setPen(Qt::NoPen);
    p->setBrush((several ? m_choice.days.contains(day) : day == selectedDate()) ? c.onAccent : c.accent);
    p->drawEllipse(QPointF(r.center().x() + 0.5, r.bottom() - 2.5), 2, 2);
    p->restore();
}

// The calendar itself can only show one day as chosen.
void DayCalendar::paintOwn(QPainter *p, const QRect &r, const QDate &day) const
{
    const auto &c = theme::now();
    const bool on = m_choice.days.contains(day), other = day.month() != monthShown();
    const QRectF cell = QRectF(r).adjusted(1.5, 1.5, -1.5, -1.5);
    p->save();
    p->fillRect(r, c.surface); // over the mark of the view below, which follows the keyboard
    p->setRenderHint(QPainter::Antialiasing);
    p->setPen(Qt::NoPen);
    if (on) {
        p->setBrush(c.accent);
        p->drawRoundedRect(cell, 4, 4);
    }
    p->setBrush(Qt::NoBrush);
    if (day == QDate::currentDate()) {
        p->setPen(QPen(on ? c.onAccent : c.muted, 1));
        p->drawRoundedRect(cell.adjusted(2, 2, -2, -2), 3, 3);
    }
    if (day == selectedDate() && m_keys) {
        p->setPen(QPen(on ? c.text : c.accent, 1.5));
        p->drawRoundedRect(cell, 4, 4);
    }
    QColor text = c.text;
    if (on)
        text = c.onAccent;
    else if (day > maximumDate() || other)
        text.setAlphaF(day > maximumDate() ? 0.3f : 0.6f);
    else if (const QBrush b = dateTextFormat(day).foreground(); b.style() != Qt::NoBrush)
        text = b.color();
    p->setPen(text);
    p->drawText(r, Qt::AlignCenter, QString::number(day.day()));
    p->restore();
}

void DayCalendar::changeEvent(QEvent *e)
{
    QCalendarWidget::changeEvent(e);
    if (e->type() == QEvent::PaletteChange)
        format();
}
