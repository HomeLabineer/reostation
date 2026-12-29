// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// A row of pictures above a timeline, as many as fit, each above the time it is from. An arrow opens and closes it.
// Filling it keeps the recorder busy for a while, so it is closed whenever the program starts.
#pragma once
#include "TimelinePreview.h"
#include <QHash>
#include <QWidget>

class QTimer;
class QToolButton;
class Timeline;

class Filmstrip : public QWidget
{
    Q_OBJECT
public:
    static constexpr int High = 90; // of a picture
    // Both must be equally wide and lie at the same place across. Pictures come from whoever `preview` is about.
    Filmstrip(Timeline *line, TimelinePreview *preview, QWidget *parent = nullptr);
    void setOpen(bool on);
    bool isOpen() const { return m_open; }
    bool busy() const { return m_busy; } // pictures of what is in view are on their way
    struct Tile {
        QDateTime at; // invalid: nothing was recorded there
        double x = 0, width = 0;
        QImage image;
    };
    const QList<Tile> &tiles() const { return m_tiles; }

signals:
    void picked(const QDateTime &t);

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void showEvent(QShowEvent *) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;

private:
    void refresh(); // which pictures belong here now
    void ask();     // for those that aren't there yet
    const Tile *under(double x) const;
    Timeline *m_line;
    TimelinePreview *m_preview;
    QToolButton *m_arrow;
    QTimer *m_later;
    QList<Tile> m_tiles;
    QHash<int, double> m_shape; // width to height, by camera
    Camera m_cam;
    bool m_open = false, m_busy = false;
};
