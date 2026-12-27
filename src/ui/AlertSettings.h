// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The part of the settings about alerts: on or off, for which cameras and what, and when not.
#pragma once
#include "Alerts.h"
#include <QWidget>

class QCheckBox;
class QComboBox;
class QGridLayout;
class QTimeEdit;

class AlertSettings : public QWidget
{
    Q_OBJECT
public:
    explicit AlertSettings(const alerts::Rules &rules, QWidget *parent = nullptr);
    void setRules(const alerts::Rules &rules);
    const alerts::Rules &rules() const { return m_rules; }
    // able: what each camera can recognise, as far as that is known.
    void setCameras(const QList<Camera> &cams, const QHash<int, int> &able);
    QCheckBox *box(int channel, int kind) const { return m_boxes.value({channel, kind}); }

signals:
    void changed(const alerts::Rules &rules);
    void tryRequested();

protected:
    bool eventFilter(QObject *, QEvent *) override;

private:
    void fill();
    void enable();
    alerts::Rules m_rules;
    QList<Camera> m_cams;
    QHash<int, int> m_able;
    QHash<std::pair<int, int>, QCheckBox *> m_boxes;
    QCheckBox *m_on, *m_special, *m_quiet;
    QWidget *m_details, *m_table = nullptr;
    QComboBox *m_gap;
    QTimeEdit *m_from, *m_to;
};
