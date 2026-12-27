// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The cameras in the side bar. While looking at recordings or events each one also has a button
// that adds it to those on screen or takes it out again.
#pragma once
#include "NvrHttp.h"
#include <QWidget>

class QPushButton;
class QToolButton;
class QVBoxLayout;

class CameraList : public QWidget
{
    Q_OBJECT
public:
    explicit CameraList(QWidget *parent = nullptr);
    void setCameras(const QList<Camera> &cams); // with the recorders' names between them, if there are several
    enum class Pick { None, Split, Events }; // what a camera's button adds it to
    void setPicking(Pick what);
    void setSelected(const QList<int> &channels);
    void toggle(int channel) { emit toggled(channel); }

signals:
    void clicked(int channel);
    void toggled(int channel);

private:
    struct Row {
        int channel;
        QPushButton *name;
        QToolButton *add;
        QString text;
        bool online;
    };
    void update(const Row &r);
    QVBoxLayout *m_box;
    QList<Row> m_rows;
    QList<QWidget *> m_heads;
    QList<int> m_selected;
    Pick m_picking = Pick::None;
};
