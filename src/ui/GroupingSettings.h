// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The part of the settings about sightings that share a row: which kinds, after what break, and for each camera if wanted.
#pragma once
#include "Alerts.h"
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;

class GroupingSettings : public QWidget
{
    Q_OBJECT
public:
    explicit GroupingSettings(const alerts::Grouping &how, QWidget *parent = nullptr);
    const alerts::Grouping &grouping() const { return m_how; }
    // able: what each camera can recognise, as far as that is known.
    void setCameras(const QList<Camera> &cams, const QHash<int, int> &able);
    void setOpen(bool on); // the table of all cameras
    QCheckBox *box(int kind) const { return m_all.value(kind); }
    QCheckBox *box(int channel, int kind) const { return m_boxes.value({channel, kind}); }
    QPushButton *reset(int channel) const { return m_resets.value(channel); }
    QString note() const; // how many cameras differ

signals:
    void changed(const alerts::Grouping &how);

protected:
    bool eventFilter(QObject *, QEvent *) override;

private:
    void fill();
    void showChoices();
    void change();
    void put(int channel, int kind, bool on);
    alerts::Grouping m_how;
    QList<Camera> m_cams;
    QHash<int, int> m_able;
    QHash<int, QCheckBox *> m_all;
    QHash<std::pair<int, int>, QCheckBox *> m_boxes;
    QHash<int, QPushButton *> m_resets;
    QHash<int, QLabel *> m_same;
    QCheckBox *m_on;
    QWidget *m_details, *m_more, *m_table = nullptr;
    QComboBox *m_pause;
    QPushButton *m_advanced, *m_resetAll;
    QLabel *m_note;
};
