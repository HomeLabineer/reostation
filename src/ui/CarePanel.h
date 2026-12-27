// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The recorder's users, disks, firmware and restart, under its settings. These act at once, after asking.
#pragma once
#include "Care.h"
#include "Devices.h"
#include <QWidget>
#include <functional>

class QLabel;
class QPushButton;
class QTimer;
class QVBoxLayout;

class CarePanel : public QWidget
{
    Q_OBJECT
public:
    explicit CarePanel(const Device &d, QWidget *parent = nullptr);
    bool ready() const { return m_ready; }
    const QList<care::User> &users() const { return m_users; }
    void addUser();
    static bool confirms(const QString &typed); // the word that erasing a disk asks for

signals:
    void message(const QString &text);

private:
    void load();
    void fill();
    // Does something that changes the recorder, says so, and looks again.
    void act(const QString &done, const std::function<void(NvrHttp &)> &what);
    void removeUser(const care::User &u);
    void eraseDisk(const Disk &d);
    void look(); // for new firmware
    void install();
    void follow(); // an update that is going on
    void restart();
    QString say(const QString &t) const; // "the recorder", or "the camera" if it is one on its own
    bc::Endpoint m_ep;
    QByteArray m_cert;
    bool m_single;
    QList<care::User> m_users;
    RecorderInfo m_info;
    care::Update m_update;
    bool m_ready = false, m_looked = false;
    QVBoxLayout *m_userRows, *m_diskRows;
    QLabel *m_firmware, *m_firmwareNote;
    QPushButton *m_add, *m_look, *m_install, *m_restart;
    QTimer *m_progress;
};
