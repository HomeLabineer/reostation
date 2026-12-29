// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The video editor while nothing is open in it: where to begin, and the unfinished cut from another day.
#pragma once
#include <QWidget>

class QFrame;
class QLabel;

class EditorStart : public QWidget
{
    Q_OBJECT
public:
    explicit EditorStart(QWidget *parent = nullptr);
    void refresh(); // looks what is there

signals:
    void recordingsWanted();
    void resumeWanted();
    void discarded();

private:
    QFrame *m_saved;
    QLabel *m_what;
};
