// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Hours that differ by day: a week as seven rows of 24 hours to paint on.
#pragma once
#include <QDialog>

class WeekGrid : public QWidget
{
    Q_OBJECT
public:
    explicit WeekGrid(int firstDay, QWidget *parent = nullptr); // the day the table begins with, 1 is Monday
    void setTable(const QString &t); // 168 of "0" and "1"
    QString table() const { return m_table; }
    void fill(bool on);
    QRectF cell(int row, int hour) const; // rows as shown, Monday or Sunday first as usual here
    QRectF dayName(int row) const { return {0, cell(row, 0).y(), kNames, cell(row, 0).height()}; }
    int dayOf(int row) const; // which day the table counts this row as, 0 to 6
    QSize sizeHint() const override { return {760, 300}; }

signals:
    void changed();

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;

private:
    static constexpr int kNames = 96, kHead = 26;
    QPoint at(const QPointF &p, bool clamp) const; // hour, row; -1 beside the hours, on the names or above
    void apply(const QPoint &a, const QPoint &b);
    int m_first;
    QString m_table, m_start;
    bool m_down = false, m_on = true;
    QPoint m_from;
};

class WeekEditor : public QDialog
{
    Q_OBJECT
public:
    WeekEditor(const QString &title, const QString &table, int firstDay, QWidget *parent);
    QString table() const { return m_grid->table(); }
    WeekGrid *grid() const { return m_grid; }

private:
    WeekGrid *m_grid;
};
