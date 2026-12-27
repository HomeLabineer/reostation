// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The recorder's web API: cameras, which days have footage, and settings.
// Blocking; call from a worker thread. Only write() changes anything on the device.
#pragma once
#include <atomic>
#include <functional>
#include "BcSession.h"
#include <QDate>
#include <QDateTime>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QSize>

struct Camera {
    int channel = 0;
    QString name;
    QString uid;
    bool online = false;
    bool battery = false; // watching it all the time would empty it
};

// Without second lenses: those that have settings, events and a voice.
QList<Camera> firstLenses(const QList<Camera> &all);

struct Span {
    QDateTime start, end;
};

struct Disk {
    int number = 0;
    double totalGb = 0, freeGb = 0;
    bool ok = false; // formatted and in use
};

// By how many seconds the time a device shows is ahead of what this computer showed between asking and the answer.
// As someone reads them off: a device set to another time zone is off, too, since its times are shown as they come.
qint64 secondsAhead(const QDate &date, const QTime &time, const QDateTime &asked, const QDateTime &answered);

struct RecorderInfo {
    QString model, firmware, hardware;
    qint64 ahead = 0; // seconds its clock is ahead of this computer's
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

    struct About {
        QString model, name;
        bool single = false; // a camera, not a recorder
        int channels = 1;
    };
    About about();
    struct CertificateChanged : bc::Error {
        using bc::Error::Error;
    };
    QJsonArray allAbilities(); // by channel, in one question
    QHash<int, bool> online(); // by channel; empty for a camera on its own
    // Switches the web API on, over the native protocol. New cameras come with it off.
    static void openWeb(const bc::Endpoint &ep);
    RecorderInfo recorder();
    qint64 ahead(); // of its clock, see RecorderInfo
    CameraInfo camera(int channel);
    QList<Camera> cameras(); // a second lens comes right after its camera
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
    // What the cameras can recognise, as kinds of Detection; one that says nothing about it is missing.
    QHash<int, int> recognises();
    static inline bool readOnly = false; // for tests: write() refuses
    // For tests: answers instead of a device.
    static inline std::function<QJsonObject(const QString &command, const QJsonObject &param)> standIn;

    QByteArray certificate() const { return m_cert; }
    static inline std::atomic<bool> closing{false}; // the program is ending: give up at once

private:
    QJsonObject call(const QString &command, const QJsonObject &param, int action = 0);
    QList<Camera> bodies();
    QJsonObject answer(const QString &command, const QJsonObject &param, int action);
    QJsonObject ask(const QString &command, const QJsonObject &param, int action);
    QJsonObject post(const QString &command, const QJsonObject &param, int action, int timeoutMs = 20000);
    void login(const QString &expired = {});
    QString key() const;

    bc::Endpoint m_ep;
    QByteArray m_cert;
    QString m_token;
};
