// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// What both sidebars have in common: a panel as high as the window at its left or right edge, a button at the top that
// puts it away, and the handle at that edge that brings it back.
#pragma once
#include <QObject>

class QHBoxLayout;
class QPushButton;
class QToolButton;
class QWidget;

class Sidebar : public QObject
{
    Q_OBJECT
public:
    static constexpr int Width = 256;
    static constexpr int Handle = 13, HandleFull = 20; // the margin around a page is free; in full screen it lies on the picture
    // The button joins `head`, the top row of the panel. The handle gets the name of the panel and "Handle".
    Sidebar(QWidget *panel, QHBoxLayout *head, const QString &show, const QString &hide, QWidget *page,
            bool edge = true); // edge: at the one of the window, not somewhere inside of the page
    void setEdge(Qt::Edge e);
    static void style(QWidget *w, const char *part, Qt::Edge e); // "side" for a panel, "handle" for a handle
    Qt::Edge edge() const { return m_edge; }
    bool show(bool panel, bool handle); // whether the panel came or went
    bool open() const;
    int width() const; // what it takes of the window
    int handleWidth() const; // the same for its handle
    void place(bool full); // after the page got another size
    bool underMouse() const;
    QWidget *panel() const { return m_panel; }
    QPushButton *handle() const { return m_handle; }
    QToolButton *hideButton() const { return m_hide; }

signals:
    void wanted(bool on); // by hand

private:
    QWidget *m_panel;
    QHBoxLayout *m_head;
    QToolButton *m_hide;
    QPushButton *m_handle;
    Qt::Edge m_edge = Qt::LeftEdge;
    bool m_atEdge;
};
