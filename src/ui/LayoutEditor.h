// Sits over the live page while a layout is being changed: drag cameras to move them,
// drag their edges to resize. They snap to each other; hold Alt to place freely.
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
    int selected() const { return m_tiles.isEmpty() || !m_hasSelection ? -1 : m_tiles.last().channel; }
    QRectF selectedRect() const { return selected() < 0 ? QRectF() : m_tiles.last().rect; }
    void setSelectedRect(const QRectF &r);
    void add(int channel);
    void removeSelected();

signals:
    void changed();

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
    QRectF shaped(QRectF r, int edges) const;

    QList<Placement> m_tiles;
    QHash<int, QString> m_names;
    QHash<int, double> m_shapes;
    bool m_keepShape = true, m_hasSelection = false, m_down = false;
    int m_edges = 0;
    QPointF m_press;
    QRectF m_start;
};
