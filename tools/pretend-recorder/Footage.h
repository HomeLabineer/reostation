// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// What the pretend recorder plays: footage.json and the streams tools/demo-set/make.py made.
#pragma once
#include <QDateTime>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QSize>
#include <memory>

// One stream as bare H.264, cut into pictures.
struct Track {
    struct Picture {
        qsizetype at, size;
        bool key;
    };
    std::unique_ptr<QFile> file;
    QByteArrayView data;
    QList<Picture> pictures;
};

struct Seen {
    int kind; // 1 person, 2 vehicle, 3 animal, as in the camera's own records
    double x0, y0, x1, y1;
    int confidence;
};

struct Take {
    std::shared_ptr<Track> track[2]; // Clear, Fluent
    int frames = 0;
    QHash<int, QList<Seen>> seen;
};

struct Recorded {
    QDateTime start;
    QString time;
    Take take;
};

struct Found {
    QDateTime start, end;
    QString types;
};

struct Cam {
    QString name, model;
    int like = 0; // whose settings it answers with
    QSize size[2];
    QHash<QString, Take> live, scenes; // by time of day, and by scene
    QHash<QString, QList<QByteArray>> sound; // by time of day, as AAC frames of 1024 samples at 16 kHz
    QList<Recorded> recordings;
    QList<Found> found;
};

struct Scene {
    QString time;
    int frames = 0;
    double ring = -1; // seconds until someone presses the bell
};

struct Footage {
    int fps = 15;
    QList<Cam> cams;
    QHash<QString, Scene> scenes;
    static constexpr int kGroup = 30; // pictures from one key frame to the next
    static Footage load(const QString &folder); // throws std::runtime_error
};

QByteArray packSound(const QByteArray &frame);
// A video frame as a camera packs it, with the boxes in its header.
QByteArray packFrame(QByteArrayView picture, bool key, quint32 us, quint32 clock, const QList<Seen> *seen);
