// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "WeekEditor.h"
#include "Theme.h"

#include <QDialogButtonBox>
#include <QLabel>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

WeekGrid::WeekGrid(int firstDay, QWidget *parent) : QWidget(parent), m_first(firstDay), m_table(168, u'0')
{
    setMinimumSize(560, 240);
    setCursor(Qt::PointingHandCursor);
}

void WeekGrid::setTable(const QString &t)
{
    m_table = t.size() == 168 ? t : QString(168, u'0');
    update();
}

void WeekGrid::fill(bool on)
{
    m_table.fill(on ? u'1' : u'0');
    update();
    emit changed();
}

int WeekGrid::dayOf(int row) const
{
    const int day = (int(QLocale().firstDayOfWeek()) - 1 + row) % 7 + 1;
    return (day - m_first + 7) % 7;
}

QRectF WeekGrid::cell(int row, int hour) const
{
    const double w = double(width() - kNames) / 24, h = double(height() - kHead) / 7;
    return {kNames + hour * w, kHead + row * h, w, h};
}

QPoint WeekGrid::at(const QPointF &p, bool clamp) const
{
    const QRectF one = cell(0, 0);
    int hour = int(std::floor((p.x() - kNames) / one.width())), row = int(std::floor((p.y() - kHead) / one.height()));
    if (clamp)
        return {qBound(0, hour, 23), qBound(0, row, 6)};
    if (hour < 0)
        hour = -1;
    if (row < 0)
        row = -1;
    return hour > 23 || row > 6 ? QPoint(-2, -2) : QPoint(hour, row);
}

void WeekGrid::apply(const QPoint &a, const QPoint &b)
{
    m_table = m_start;
    for (int row = qMin(a.y(), b.y()); row <= qMax(a.y(), b.y()); ++row)
        for (int h = qMin(a.x(), b.x()); h <= qMax(a.x(), b.x()); ++h)
            m_table[dayOf(row) * 24 + h] = m_on ? u'1' : u'0';
    update();
}

void WeekGrid::mousePressEvent(QMouseEvent *e)
{
    const QPoint p = at(e->position(), false);
    if (e->button() != Qt::LeftButton || p.x() < -1 || (p.x() < 0 && p.y() < 0))
        return;
    m_start = m_table;
    if (p.x() < 0 || p.y() < 0) { // a day's name or an hour stands for the whole row or column
        const QPoint a(qMax(0, p.x()), qMax(0, p.y())), b(p.x() < 0 ? 23 : p.x(), p.y() < 0 ? 6 : p.y());
        bool all = true;
        for (int row = a.y(); row <= b.y(); ++row)
            for (int h = a.x(); h <= b.x(); ++h)
                all &= m_table[dayOf(row) * 24 + h] == u'1';
        m_on = !all;
        apply(a, b);
        emit changed();
        return;
    }
    m_down = true;
    m_from = p;
    m_on = m_table[dayOf(p.y()) * 24 + p.x()] != u'1'; // turns over what it starts on
    apply(p, p);
}

void WeekGrid::mouseMoveEvent(QMouseEvent *e)
{
    if (m_down)
        apply(m_from, at(e->position(), true));
}

void WeekGrid::mouseReleaseEvent(QMouseEvent *)
{
    if (std::exchange(m_down, false))
        emit changed();
}

void WeekGrid::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const auto &c = theme::now();
    p.setPen(c.muted);
    for (int h = 0; h < 24; h += 3)
        p.drawText(QRectF(cell(0, h).x() + 2, 0, 60, kHead - 4), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("%1:00").arg(h, 2, 10, QLatin1Char('0')));
    for (int row = 0; row < 7; ++row) {
        const int day = (int(QLocale().firstDayOfWeek()) - 1 + row) % 7 + 1;
        p.setPen(c.text);
        p.drawText(dayName(row).adjusted(0, 0, -8, 0), Qt::AlignLeft | Qt::AlignVCenter, QLocale().standaloneDayName(day));
        for (int h = 0; h < 24; ++h) {
            const bool on = m_table[dayOf(row) * 24 + h] == u'1';
            p.setPen(Qt::NoPen);
            p.setBrush(on ? c.accent : c.raised);
            p.drawRoundedRect(cell(row, h).adjusted(1, 2, -1, -2), 3, 3);
        }
    }
}

WeekEditor::WeekEditor(const QString &title, const QString &table, int firstDay, QWidget *parent) : QDialog(parent)
{
    setWindowTitle(title);
    m_grid = new WeekGrid(firstDay);
    m_grid->setTable(table);
    auto *box = new QVBoxLayout(this);
    box->setContentsMargins(18, 16, 18, 16);
    box->setSpacing(12);
    auto *hint = new QLabel(tr("Click or drag to turn hours on or off. Click a day or an hour to change the whole row or column."));
    hint->setObjectName(QStringLiteral("muted"));
    hint->setWordWrap(true);
    box->addWidget(hint);
    box->addWidget(m_grid, 1);
    auto *foot = new QHBoxLayout;
    for (const bool on : {true, false}) {
        auto *b = new QToolButton;
        b->setText(on ? tr("Always") : tr("Never"));
        connect(b, &QToolButton::clicked, m_grid, [this, on] { m_grid->fill(on); });
        foot->addWidget(b);
    }
    foot->addStretch();
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("Apply"));
    buttons->button(QDialogButtonBox::Ok)->setProperty("primary", true);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    foot->addWidget(buttons);
    box->addLayout(foot);
    resize(860, 420);
}
