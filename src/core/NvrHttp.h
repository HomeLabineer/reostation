// The recorder's web API: cameras, which days have footage, and settings.
// Blocking; call from a worker thread. Only write() changes anything on the device.
#pragma once
#include <atomic>
#include <functional>
#include "BcSession.h"
#include <QDate>
#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QSize>

struct Camera {
    int channel = 0;
    QString name;
    QString uid;
    bool online = false;
};

struct Span {
    QDateTime start, end;
};

struct Disk {
    int number = 0;
    double totalGb = 0, freeGb = 0;
    bool ok = false; // formatted and in use
};

struct RecorderInfo {
    QString model, firmware, hardware;
    QDateTime clock; // the recorder's own idea of the time
    QList<Disk> disks;
};

struct CameraInfo {
    int channel = 0;
    QString model, firmware, codec;
    QSize size; // of the Clear stream
    int fps = 0, kbps = 0;
};

class NvrHttp
{
public:
    // An empty pinnedCert trusts the certificate seen first; certificate() then returns it to remember.
    NvrHttp(const bc::Endpoint &ep, const QByteArray &pinnedCert);
    // Call before the program ends, once nothing else uses the web API.
    static void signOut();

    QString model();
    RecorderInfo recorder();
    CameraInfo camera(int channel);
    QList<Camera> cameras();
    QList<int> daysWithFootage(int channel, int year, int month);
    QList<Span> footage(int channel, const QDate &day);

    // The device answered, and said no.
    struct Refused : bc::Error { using bc::Error::Error; };
    struct Setting {
        QJsonObject value, range; // range: which values are allowed, in the same shape
    };
    Setting read(const QString &command, const QJsonObject &param);
    void write(const QString &command, const QJsonObject &param);
    QJsonObject abilities(int channel);
    static inline bool readOnly = false; // for tests: write() refuses
    // For tests: answers instead of a device.
    static inline std::function<QJsonObject(const QString &command, const QJsonObject &param)> standIn;

    QByteArray certificate() const { return m_cert; }
    static inline std::atomic<bool> closing{false}; // the program is ending: give up at once

private:
    QJsonObject call(const QString &command, const QJsonObject &param, int action = 0);
    QJsonObject ask(const QString &command, const QJsonObject &param, int action);
    QJsonObject post(const QString &command, const QJsonObject &param, int action, int timeoutMs = 20000);
    void login(const QString &expired = {});
    QString key() const;

    bc::Endpoint m_ep;
    QByteArray m_cert;
    QString m_token;
};
