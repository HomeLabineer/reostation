// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// A small picture above a timeline, of what was recorded where the pointer is.
#pragma once
#include "PastPictures.h"
#include <QLabel>
#include <functional>

class QTimer;
class Timeline;

class TimelinePreview : public QLabel
{
    Q_OBJECT
public:
    struct Source {
        Camera cam;
        QList<Span> footage;
    };
    TimelinePreview(Timeline *line, QWidget *page); // it lies on `page`
    std::function<std::optional<Source>()> source; // whose pictures these are now
    std::function<bool()> ready; // what plays comes first: some recorders only have so many recordings to give at once
    void setOn(bool on);
    void setAbove(QWidget *w) { m_above = w; } // which lies on top of the timeline
    PastPictures *pictures() const { return m_past; }
    void drop(); // the camera or the day is another one
    void leave(); // and hang up

private:
    void hover(const QDateTime &t, double x);
    void ask();
    void place();
    void put(const QImage &image);
    Timeline *m_line;
    QWidget *m_above = nullptr;
    PastPictures *m_past;
    QTimer *m_later;
    QDateTime m_at; // the moment wanted; invalid if none is
    Camera m_cam;
    double m_x = 0;
    bool m_on = true;
};
