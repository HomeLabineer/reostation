// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// How the recorder is doing: a small card for the side bar and a full page.
#pragma once
#include "Devices.h"
#include "NvrHttp.h"
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QWidget>
#include <memory>

class QGridLayout;
class QVBoxLayout;

struct RecorderLoad {
    int cpu = -1;            // percent
    double networkMb = -1;   // megabytes a second
};

// Asks the recorder how busy it is every few seconds, on a thread of its own.
class RecorderMonitor : public QObject
{
    Q_OBJECT
public:
    explicit RecorderMonitor(QObject *parent = nullptr) : QObject(parent) {}
    ~RecorderMonitor() override { stop(); }
    void start(const bc::Endpoint &ep);
    void stop();

signals:
    void updated(const RecorderLoad &load);

private:
    struct Job;
    std::shared_ptr<Job> m_job;
};

// A recorder in the side bar: how busy it is, always in view; a click opens the details.
class RecorderCard : public QPushButton
{
    Q_OBJECT
public:
    RecorderCard(int number, bool small, QWidget *parent = nullptr);
    int number() const { return m_number; }
    void setName(const QString &name, bool single = false);
    QString loadText() const { return m_text->text(); }
    const RecorderLoad &load() const { return m_load; } // the last one
    void run(bool on); // asks the recorder only while someone can see it

signals:
    void loaded(const RecorderLoad &load);

private:
    int m_number;
    RecorderLoad m_load;
    QLabel *m_title, *m_text;
    QProgressBar *m_bar;
    RecorderMonitor *m_monitor;
};

class RecorderPage : public QWidget
{
    Q_OBJECT
public:
    explicit RecorderPage(QWidget *parent = nullptr);
    void setDevice(const Device &d, const QList<Camera> &cams);
    int number() const { return m_number; } // of the recorder
    void setLoad(const RecorderLoad &load);
    void refresh(bool all = true); // all: also how far back footage goes, which is slow // disks, clock and cameras; they change slowly
    bool loaded() const { return m_loaded; }
    const RecorderInfo &info() const { return m_info; }

signals:
    void infoChanged();
    void message(const QString &text);

private:
    void fill();
    int m_number = -1;
    QString m_name;
    bool m_single = false;
    bc::Endpoint m_ep;
    QByteArray m_cert;
    QList<Camera> m_cams;
    RecorderInfo m_info;
    QList<CameraInfo> m_cameraInfo;
    QDate m_oldest;
    int m_device = 0; // counts connections, so late answers about another recorder are dropped
    bool m_walking = false;
    qint64 m_clockOff = 0; // seconds the recorder is ahead of this computer
    bool m_loaded = false;
    int m_request = 0;
    QLabel *m_model, *m_cpu, *m_network, *m_storage, *m_storageNote;
    QProgressBar *m_cpuBar;
    QVBoxLayout *m_disks;
    QGridLayout *m_about, *m_cameras;
};
