// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The cut on a time axis: a lane with a filmstrip for each camera. What was removed is folded away.
#pragma once
#include "Edit.h"
#include <QImage>
#include <QWidget>

class CutLanes : public QWidget
{
    Q_OBJECT
public:
    struct Lane {
        int channel = 0;
        QString name, note; // the note replaces the filmstrip
        double progress = -1; // of the download; -1 when done
        bool sound = false, usable = false;
        QList<std::pair<qint64, QImage>> strip; // by time
    };
    explicit CutLanes(QWidget *parent = nullptr);
    void setEdit(const Edit *e); // stays the caller's; call again after every change
    void setLanes(const QList<Lane> &l);
    void setPlayhead(qint64 t);
    void setSelected(int piece) { m_selected = piece; update(); }
    void zoom(double factor, double x);
    double xOf(qint64 t) const;
    qint64 timeAt(double x) const;
    int rowOf(int channel) const;
    QRectF laneRect(int row) const; // row -1 is "side by side", if there are several cameras
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return {420, sizeHint().height()}; }

signals:
    void scrubbed(qint64 t);
    void clicked(int piece, int channel, qint64 t); // Edit::All in the side-by-side lane
    void unfold(int piece);
    void edgeMoved(int edge, qint64 t, bool last);
    void soundToggled(int channel);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void resizeEvent(QResizeEvent *) override { layOut(); }

private:
    struct Part {
        qint64 from, to;
        double x, width;
        int piece; // -1 for footage outside the cut
        bool folded;
    };
    void layOut();
    int edgeAt(const QPointF &p) const;
    int rowAt(double y) const;
    const Edit *m_edit = nullptr;
    QList<Lane> m_lanes;
    QList<Part> m_parts;
    double m_msPerPx = 0, m_zoom = 1, m_scroll = 0, m_total = 0;
    qint64 m_playhead = 0;
    int m_selected = -1;
    enum { Nothing, Scrub, Click, Edge } m_action = Nothing;
    int m_edge = -1;
    qint64 m_edgeFrom = 0;
    QPointF m_pressed;
};
