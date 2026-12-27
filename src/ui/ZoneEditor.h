// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Draws on a camera's picture where it should look out for something, or what it must never show.
#pragma once
#include "DeviceSettings.h"
#include <QDialog>
#include <QImage>

class QCheckBox;
class QLabel;
class QToolButton;

// A picture with a grid of cells that are watched or not, or with a few black boxes.
class ZoneCanvas : public QWidget
{
    Q_OBJECT
public:
    explicit ZoneCanvas(QWidget *parent = nullptr);
    void setPicture(const QImage &i);
    void setNote(const QString &t); // while there is no picture

    void setGrid(int columns, int rows, const QString &cells); // "1" is watched; empty watches everything
    QString cells() const { return m_cells; }
    void setMost(int boxes) { m_most = boxes; }
    void setBoxes(const QList<QRectF> &boxes); // fractions of the picture; switches to drawing boxes
    QList<QRectF> boxes() const { return m_boxes; }

    void setWatching(bool on) { m_on = on; } // what drawing does: watch or ignore
    void setBrush(bool on) { m_brush = on; } // freehand, instead of a box
    void fill(bool watched);
    void removeBox(); // the selected one
    int selected() const { return m_selected; }
    void undo();
    bool canUndo() const { return !m_before.isEmpty(); }
    QRectF area() const; // where the picture is, in the widget
    QSize sizeHint() const override { return {960, 540}; }

signals:
    void changed();
    void refused(); // there are as many boxes as the camera takes

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void keyPressEvent(QKeyEvent *) override;

private:
    struct State {
        QString cells;
        QList<QRectF> boxes;
        bool operator==(const State &) const = default;
    };
    QPointF spot(const QPointF &widget) const; // in fractions, inside the picture
    void paintCells(const QRectF &part);
    int cornerAt(const QPointF &p, int *box) const; // 0 to 3, or -1
    void remember();
    bool m_grid = true, m_on = false, m_brush = false, m_down = false;
    int m_columns = 1, m_rows = 1, m_most = 4, m_selected = -1, m_corner = -1;
    QString m_cells, m_note;
    QList<QRectF> m_boxes;
    QList<State> m_before;
    State m_start;
    QPointF m_from, m_last;
    QRectF m_drawn, m_grabbed;
    QImage m_picture;
};

class ZoneEditor : public QDialog
{
    Q_OBJECT
public:
    // For a field of kind Zone or Masks. several: there are more zones it could be used for.
    ZoneEditor(const bc::Endpoint &ep, const Camera &cam, const device::Field &f, const QJsonValue &now, bool several, QWidget *parent);
    QJsonValue value() const;
    bool forAll() const;
    ZoneCanvas *canvas() const { return m_canvas; }
    bool hasPicture() const { return m_seen; }
    static QString summary(const device::Field &f, const QJsonValue &now); // for the settings page

private:
    void tell();
    device::Field m_field;
    ZoneCanvas *m_canvas;
    QLabel *m_text;
    QCheckBox *m_all = nullptr;
    QToolButton *m_undo, *m_remove = nullptr;
    bool m_seen = false;
};
