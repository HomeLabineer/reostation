// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Timeline.h"

#include <QMouseEvent>
#include <QPainter>
#include <cmath>

static constexpr int kBarTop = 26, kBarHeight = 30, kRowTop = 62, kRowHeight = 7;
static constexpr int kRows[] = {Detection::Person, Detection::Vehicle, Detection::Animal, Detection::Special, Detection::Motion};

QColor Timeline::colour(int kind)
{
    switch (kind) {
    case Detection::Person: return QColor(0xe0, 0x5a, 0x33);
    case Detection::Vehicle: return QColor(0x2f, 0x7f, 0xd1);
    case Detection::Animal: return QColor(0x3f, 0x9a, 0x5b);
    case Detection::Package:
    case Detection::Zone:
    case Detection::Special: return QColor(0xd0, 0x9a, 0x1c);
    case Detection::Visitor: return QColor(0x9a, 0x5b, 0xc4);
    default: return QColor(0x8c, 0x93, 0x9c);
    }
}

int Timeline::mainKind(int kinds)
{
    for (int k : {Detection::Visitor, Detection::Person, Detection::Vehicle, Detection::Animal, Detection::Package, Detection::Zone})
        if (kinds & k)
            return k;
    return Detection::Motion;
}

QString Timeline::names(int k)
{
    QStringList out;
    if (k & Detection::Visitor) out << tr("Doorbell");
    if (k & Detection::Person) out << tr("Person");
    if (k & Detection::Vehicle) out << tr("Vehicle");
    if (k & Detection::Animal) out << tr("Animal");
    if (k & Detection::Package) out << tr("Package");
    if (k & Detection::Zone) out << tr("Line or zone");
    if (out.isEmpty()) out << (k & Detection::Motion ? tr("Motion") : tr("Other"));
    return out.join(QStringLiteral(", "));
}

QIcon Timeline::dot(const QColor &c)
{
    QPixmap p(24, 24);
    p.fill(Qt::transparent);
    QPainter g(&p);
    g.setRenderHint(QPainter::Antialiasing);
    g.setBrush(c);
    g.setPen(Qt::NoPen);
    g.drawEllipse(6, 6, 12, 12);
    return p;
}

QIcon Timeline::toggleDot(const QColor &c)
{
    QIcon out;
    for (const bool on : {true, false}) {
        QPixmap p(48, 48);
        p.fill(Qt::transparent);
        QPainter g(&p);
        g.setRenderHint(QPainter::Antialiasing);
        g.setPen(on ? QPen(Qt::NoPen) : QPen(QColor(0x858c99), 4)); // to be seen in light and dark
        g.setBrush(on ? QBrush(c) : QBrush(Qt::NoBrush));
        const double r = on ? 12 : 10;
        g.drawEllipse(QPointF(24, 24), r, r);
        g.end();
        out.addPixmap(p, QIcon::Normal, on ? QIcon::On : QIcon::Off);
    }
    return out;
}

Timeline::Timeline(QWidget *parent) : QWidget(parent)
{
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setAccessibleName(tr("Timeline"));
}

void Timeline::setDay(const QDate &day)
{
    m_day = day;
    m_footage.clear();
    m_detections.clear();
    m_playhead = m_selStart = m_selEnd = {};
    m_touched = false;
    m_from = 0;
    m_length = dayLength();
    update();
    emit viewChanged();
}

void Timeline::setPlayhead(const QDateTime &t)
{
    m_playhead = t;
    const double px = x(t);
    if (t.date() == m_day && !m_pressed && m_length < dayLength() && (px > width() - 20 || px < 0)) {
        m_from = m_day.startOfDay().secsTo(t) - m_length * 0.1;
        clampView();
    }
    update();
}

void Timeline::setSelection(const QDateTime &a, const QDateTime &b)
{
    m_selStart = qMin(a, b);
    m_selEnd = qMax(a, b);
    update();
    emit selectionChanged();
}

void Timeline::clearSelection()
{
    m_selStart = m_selEnd = {};
    update();
    emit selectionChanged();
}

void Timeline::showAround(const QDateTime &t, int seconds)
{
    m_length = seconds;
    m_from = m_day.startOfDay().secsTo(t) - seconds / 2.0;
    clampView();
    update();
}

double Timeline::dayLength() const { return m_day.isValid() ? double(m_day.startOfDay().secsTo(m_day.addDays(1).startOfDay())) : 86400.0; }

double Timeline::x(const QDateTime &t) const
{
    return (double(m_day.startOfDay().msecsTo(t)) / 1000 - m_from) / m_length * width();
}
double Timeline::secondAt(double px) const { return m_from + px / qMax(1, width()) * m_length; }
QDateTime Timeline::timeAt(double px) const
{
    return m_day.startOfDay().addSecs(qint64(qBound(0.0, secondAt(px), dayLength() - 1)));
}
void Timeline::clampView()
{
    m_length = qBound(60.0, m_length, dayLength());
    m_from = qBound(0.0, m_from, dayLength() - m_length);
    emit viewChanged();
}

void Timeline::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    const QPalette pal = palette();
    QFont small = font();
    small.setPointSizeF(qMax(7.5, small.pointSizeF() * 0.85));
    p.setFont(small);
    const QFontMetrics fm(small);
    QColor faint = pal.text().color();
    faint.setAlphaF(0.55f);

    // Hours, or finer once zoomed in: the smallest step whose labels don't touch.
    static constexpr int steps[] = {5, 10, 30, 60, 300, 600, 1800, 3600, 7200, 10800, 21600};
    const bool seconds = m_length < 900;
    const int need = fm.horizontalAdvance(seconds ? QStringLiteral("00:00:00") : QStringLiteral("00:00")) + 22;
    int step = 21600;
    for (int s : steps)
        if (s / m_length * width() >= need && (s >= 60 || seconds)) {
            step = s;
            break;
        }
    for (int s = int(std::ceil(m_from / step)) * step; s <= m_from + m_length && s < dayLength(); s += step) {
        const double px = (s - m_from) / m_length * width();
        p.setPen(faint);
        p.drawText(QPointF(px + 4, 16), m_day.startOfDay().addSecs(s).time().toString(s % 60 || seconds ? QStringLiteral("HH:mm:ss") : QStringLiteral("HH:mm")));
        QColor line = faint;
        line.setAlphaF(0.2f);
        p.setPen(line);
        p.drawLine(QPointF(px, 4), QPointF(px, height()));
    }

    p.setPen(Qt::NoPen);
    p.setRenderHint(QPainter::Antialiasing);
    p.setBrush(pal.alternateBase());
    p.drawRoundedRect(QRectF(0, kBarTop, width(), kBarHeight), 6, 6);
    QColor footage = pal.placeholderText().color();
    footage.setAlphaF(0.32f);
    for (const auto &s : m_footage) {
        const double a = qMax(0.0, x(s.start)), b = qMin(double(width()), x(s.end));
        if (b > a)
            p.fillRect(QRectF(a, kBarTop, b - a, kBarHeight), footage);
    }
    for (const auto &d : m_detections) {
        const double a = x(d.start), b = qMax(a + 2, x(d.end));
        if (b < 0 || a > width())
            continue;
        for (int i = 0; i < 4; ++i)
            if (d.kinds & kRows[i] & m_kinds)
                p.fillRect(QRectF(a, kRowTop + i * (kRowHeight + 2), b - a, kRowHeight), colour(kRows[i]));
        if (d.kinds & Detection::Visitor & m_kinds)
            p.fillRect(QRectF(a, kBarTop, qMax(3.0, b - a), kBarHeight), colour(Detection::Visitor));
    }

    const QColor amber(0xe0, 0x93, 0x1f);
    if (m_selStart.isValid()) {
        const double a = x(m_selStart), b = m_selEnd.isValid() ? x(m_selEnd) : a;
        QColor fill = amber;
        fill.setAlphaF(0.28f);
        p.fillRect(QRectF(a, kBarTop - 4, b - a, height() - kBarTop + 4), fill);
        p.setPen(QPen(amber, 2));
        p.drawLine(QPointF(a, kBarTop - 4), QPointF(a, height()));
        if (m_selEnd.isValid())
            p.drawLine(QPointF(b, kBarTop - 4), QPointF(b, height()));
    }
    if (m_playhead.isValid()) {
        const double px = x(m_playhead);
        p.setPen(QPen(pal.text().color(), 2));
        p.drawLine(QPointF(px, 0), QPointF(px, height()));
    }
    if (m_hover >= 0 && m_day.isValid()) {
        const QString t = timeAt(m_hover).toString(QStringLiteral("HH:mm:ss"));
        const int w = fm.horizontalAdvance(t) + 12;
        const QRectF r(qBound(0.0, m_hover - w / 2.0, double(width() - w)), 2, w, fm.height() + 4);
        p.setPen(Qt::NoPen);
        p.setBrush(pal.toolTipBase());
        p.drawRoundedRect(r, 3, 3);
        p.setPen(pal.toolTipText().color());
        p.drawText(r, Qt::AlignCenter, t);
    }
}

void Timeline::wheelEvent(QWheelEvent *e)
{
    m_touched = true;
    const double at = secondAt(e->position().x());
    if (e->angleDelta().x() && !e->angleDelta().y()) {
        m_from -= e->angleDelta().x() / 1200.0 * m_length;
    } else {
        const double f = std::pow(0.8, e->angleDelta().y() / 120.0);
        m_length = qBound(60.0, m_length * f, dayLength());
        m_from = at - e->position().x() / qMax(1, width()) * m_length;
    }
    clampView();
    update();
    tellHover();
    e->accept();
}

void Timeline::mousePressEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton)
        return;
    m_pressed = true;
    m_panning = false;
    m_selecting = e->modifiers() & Qt::ShiftModifier;
    m_pressX = e->position().x();
    m_pressFrom = m_from;
    tellHover();
}

void Timeline::mouseMoveEvent(QMouseEvent *e)
{
    m_hover = e->position().x();
    if (m_pressed && m_selecting) {
        m_selStart = qMin(timeAt(m_pressX), timeAt(m_hover));
        m_selEnd = qMax(timeAt(m_pressX), timeAt(m_hover));
    } else if (m_pressed && (m_panning || qAbs(m_hover - m_pressX) > 5)) {
        m_panning = m_touched = true;
        m_from = m_pressFrom - (m_hover - m_pressX) / qMax(1, width()) * m_length;
        clampView();
    }
    update();
    tellHover();
}

void Timeline::mouseReleaseEvent(QMouseEvent *e)
{
    if (!m_pressed)
        return;
    m_pressed = false;
    if (m_selecting)
        emit selectionChanged();
    else if (!m_panning && m_day.isValid())
        emit timePicked(timeAt(e->position().x()));
}

void Timeline::leaveEvent(QEvent *)
{
    m_hover = -1;
    update();
    tellHover();
}

void Timeline::tellHover()
{
    const bool there = m_hover >= 0 && m_hover < width() && !m_pressed && m_day.isValid();
    emit hovered(there ? timeAt(m_hover) : QDateTime(), m_hover);
}
