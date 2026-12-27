// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Sits over the live page while a layout is being changed: drag cameras to move them,
// drag their edges to resize, drag a label to move it on its picture. All snap; hold Alt to place freely.
#pragma once
#include "Layouts.h"
#include <QWidget>

class LayoutEditor : public QWidget
{
    Q_OBJECT
public:
    explicit LayoutEditor(QWidget *parent = nullptr);
    void setTiles(const QList<Placement> &tiles);
    const QList<Placement> &tiles() const { return m_tiles; } // back to front
    void setNames(const QHash<int, QString> &n) { m_names = n; }
    void setShapes(const QHash<int, double> &s) { m_shapes = s; }
    void setKeepShape(bool on);
    void setLabels(const QHash<int, QPointF> &l);
    const QHash<int, QPointF> &labels() const { return m_labels; }
    QRectF labelRect(int channel) const; // in this widget
    int selected() const { return m_tiles.isEmpty() || !m_hasSelection ? -1 : m_tiles.last().channel; }
    QRectF selectedRect() const { return selected() < 0 ? QRectF() : m_tiles.last().rect; }
    void setSelectedRect(const QRectF &r);
    void add(int channel);
    void removeSelected();

signals:
    void changed();
    void labelsChanged();

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void keyPressEvent(QKeyEvent *) override;

private:
    QRectF pixels(const QRectF &r) const;
    int edgesAt(const QRectF &r, const QPointF &p) const;
    int tileAt(const QPointF &p) const;
    double snap(double v, bool horizontal, double tolerance) const;
    QRectF labelOf(const Placement &t) const;
    QRectF shaped(QRectF r, int edges) const;

    QList<Placement> m_tiles;
    QHash<int, QString> m_names;
    QHash<int, double> m_shapes;
    bool m_keepShape = true, m_hasSelection = false, m_down = false;
    int m_edges = 0;
    bool m_onLabel = false;
    QHash<int, QPointF> m_labels;
    QPointF m_labelStart;
    QPointF m_press;
    QRectF m_start;
};
