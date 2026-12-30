// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// A day of footage and detections: click to go there, wheel to zoom, Shift+drag to pick a range.
#pragma once
#include "Recordings.h"
#include <QIcon>
#include <QWidget>

class Timeline : public QWidget
{
    Q_OBJECT
public:
    explicit Timeline(QWidget *parent = nullptr);
    void setDay(const QDate &day);
    void setFootage(const QList<Span> &s) { m_footage = s; update(); emit viewChanged(); }
    void setDetections(const QList<Detection> &d) { m_detections = d; update(); }
    void setKinds(int mask) { m_kinds = mask; update(); }
    void setPlayhead(const QDateTime &t);
    void setSelection(const QDateTime &a, const QDateTime &b);
    void clearSelection();
    void setNow(const QDateTime &t) { m_playhead = t; update(); } // the same without moving the view along
    bool touched() const { return m_touched; } // someone zoomed or moved it since the day was set
    void showAround(const QDateTime &t, int seconds);
    bool hasSelection() const { return m_selStart.isValid() && m_selEnd.isValid() && m_selStart < m_selEnd; }
    QDateTime selectionStart() const { return m_selStart; }
    QDateTime selectionEnd() const { return m_selEnd; }
    QSize sizeHint() const override { return {800, 113}; }
    QSize minimumSizeHint() const override { return {300, 104}; }
    static QColor colour(int kind);
    static int mainKind(int kinds); // the one that gives a detection its colour
    static QString names(int kinds);
    static QIcon dot(const QColor &c);
    static QIcon toggleDot(const QColor &c); // for a button: an empty ring while it is off, so it isn't only another colour

    double secondsPerPixel() const { return m_length / qMax(1, width()); }
    double firstSecond() const { return m_from; } // of the day, at the left edge
    QDateTime timeOf(double second) const { return m_day.startOfDay().addMSecs(qint64(second * 1000)); }

signals:
    void timePicked(const QDateTime &t);
    void viewChanged(); // another part of the day, or other footage
    void hovered(const QDateTime &t, double x); // invalid once the pointer is gone or does something else
    void selectionChanged();

protected:
    void paintEvent(QPaintEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void leaveEvent(QEvent *) override;
    void resizeEvent(QResizeEvent *) override { emit viewChanged(); }

private:
    double x(const QDateTime &t) const;
    double secondAt(double px) const;
    QDateTime timeAt(double px) const;
    void clampView();
    void tellHover();

    QDate m_day;
    QList<Span> m_footage;
    QList<Detection> m_detections;
    int m_kinds = ~0;
    QDateTime m_playhead, m_selStart, m_selEnd;
    double dayLength() const; // seconds; an hour more or less when the clocks change
    double m_from = 0, m_length = 86400; // seconds of the day in view
    double m_hover = -1, m_pressX = 0, m_pressFrom = 0;
    bool m_pressed = false, m_panning = false, m_selecting = false, m_touched = false;
};
