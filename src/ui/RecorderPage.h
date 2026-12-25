// How the recorder is doing: a small card for the side bar and a full page.
#pragma once
#include "NvrHttp.h"
#include <QWidget>
#include <memory>

class QGridLayout;
class QLabel;
class QProgressBar;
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

class RecorderPage : public QWidget
{
    Q_OBJECT
public:
    explicit RecorderPage(QWidget *parent = nullptr);
    void setDevice(const bc::Endpoint &ep, const QByteArray &cert, const QList<Camera> &cams);
    void setLoad(const RecorderLoad &load);
    void refresh(bool all = true); // all: also how far back footage goes, which is slow // disks, clock and cameras; they change slowly
    bool loaded() const { return m_loaded; }
    const RecorderInfo &info() const { return m_info; }

signals:
    void infoChanged();
    void message(const QString &text);

private:
    void fill();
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
