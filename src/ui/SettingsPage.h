// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Settings of the program, the recorder and each camera. Nothing reaches a device before Save.
#pragma once
#include "DeviceSettings.h"
#include "Devices.h"
#include <QPointer>
#include <QWidget>

class QLabel;
class PinLock;
class CopySettings;
class QListWidget;
class QPushButton;
class QScrollArea;
class QTimer;
class QVBoxLayout;
class CarePanel;

class SettingsPage : public QWidget
{
    Q_OBJECT
public:
    explicit SettingsPage(QWidget *program, QWidget *parent = nullptr);
    void setCameras(const QList<Camera> &cams); // of all recorders, see Devices
    void setOnline(int channel, bool on);
    void open(int what); // a camera, or one of these
    int opened() const { return m_what; }
    enum { Program = -2, Recorder = -1 }; // for the first one
    static constexpr int recorder(int number) { return number ? -10 - number : int(Recorder); }
    bool ready() const { return !m_loading; }
    int changes() const;
    CarePanel *care() const; // while the recorder's page is open
    void setPin(const QString &sealed); // empty: no lock
    void lock();
    bool locked() const;
    bool leave(); // false: the user wants to stay with unsaved changes

signals:
    void message(const QString &text);
    void renamed(int channel, const QString &name);
    void labelsChanged(); // what the cameras write into their pictures
    void restartRequested(int channel); // of a camera on a recorder
    void picturesChanged(); // sizes or rates are different now
    void clockChanged(int number); // of the recorder, see Devices

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void load();
    void show(const device::Page &page);
    void save();
    void updateBar();
    void copy(); // to other cameras
    void say(const QString &text);
    void takeProgram(); // out of the scroll area, which deletes what it holds when it gets something else
    QWidget *editor(int group, const device::Field &f);
    void draw(int group, const device::Field &f); // on the camera's picture
    void change(int group, const device::Field &f, const QJsonValue &v);

    Device device() const; // the one that m_what is or is on
    static bool isRecorder(int what) { return what == Recorder || what <= -10; }
    QList<Camera> m_cams;
    device::Page m_page;
    QHash<int, device::Changes> m_changes; // by group
    int m_what = Program, m_request = 0;
    bool m_loading = false, m_saving = false, m_waiting = false;
    QString m_pin;
    PinLock *m_lock;
    QWidget *m_inside;
    QTimer *m_idle;
    QListWidget *m_list;
    QScrollArea *m_scroll;
    QWidget *m_program, *m_bar;
    QLabel *m_barText;
    QPushButton *m_save, *m_undo;
    QPointer<QPushButton> m_copy; // on a camera's page
    QPointer<CopySettings> m_copying;
};
