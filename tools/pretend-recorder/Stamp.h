// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Writes name, date and time into live video the way a camera does. Live footage is a few seconds that
// go round and round, so its pictures are opened and packed again, one group at a time.
#pragma once
#include "Footage.h"
#include <QRectF>
#include <future>

struct Labels {
    bool name = true, time = true;
    QString nameAt = QStringLiteral("Upper Left"), timeAt = QStringLiteral("Lower Left");
    QString text;
    QList<QRectF> masks = {}; // black boxes, in fractions of the picture
    bool operator==(const Labels &) const = default;
};

class Stamp
{
public:
    struct Group {
        const Track *track = nullptr;
        int first = 0; // where the pictures are in the track
        QDateTime start;
        Labels labels;
        bool operator==(const Group &) const = default;
    };
    explicit Stamp(int fps) : m_fps(fps) {}
    // The pictures of a group. `next` is made in the background, for when it is asked for.
    QList<QByteArray> get(int cam, int stream, qint64 number, const Group &now, const Group &next);

private:
    struct Made {
        qint64 number;
        Group what;
        std::shared_future<QList<QByteArray>> pictures;
    };
    std::shared_future<QList<QByteArray>> make(const Group &g) const;
    int m_fps;
    QHash<int, QList<Made>> m_made; // by camera and stream
};
