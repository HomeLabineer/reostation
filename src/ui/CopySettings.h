// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Copies settings of one camera to others: which ones on the left, to which cameras on the right.
// Only what is ticked is asked for, and a camera that can't take a setting says so.
#pragma once
#include "DeviceSettings.h"
#include "Devices.h"
#include <QDialog>

class QCheckBox;
class QLabel;
class QPushButton;

class CopySettings : public QDialog
{
    Q_OBJECT
public:
    // `page` is the first camera's, as it is on the device.
    CopySettings(const Camera &from, const device::Page &page, const QList<Camera> &others, QWidget *parent);
    void giveUp(); // nobody is here any more: finishes the camera it is on, and closes
    bool busy() const { return m_copying; }

signals:
    void copied(bool labels, bool pictures); // what the cameras write into their pictures, or the stream, is different now
    void message(const QString &text);

protected:
    void reject() override;

private:
    struct Setting {
        device::Group group;
        device::Field field;
        QCheckBox *box;
    };
    struct Target {
        Camera cam;
        QCheckBox *box;
        QLabel *note;
        QHash<QString, device::Page> read; // by the answer they came from
        QSet<QString> asked; // on their way
        QString error;
        QString result;
    };
    QList<const Setting *> chosen() const;
    device::Place place(const Target &t, const Setting &s) const; // there, if it can take the value
    void look(); // asks for what is still missing
    void refresh();
    void start();
    void next();
    void finish();

    Camera m_from;
    QList<Setting> m_settings;
    QList<Target> m_targets;
    QList<int> m_queue; // targets still to do
    int m_done = 0, m_trouble = 0;
    bool m_looking = false, m_copying = false, m_stop = false, m_gone = false, m_over = false;
    bool m_labels = false, m_pictures = false;
    QWidget *m_left, *m_right;
    QLabel *m_status;
    QPushButton *m_go, *m_close;
};
