// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The boxes a camera draws around what it recognised. Each full-quality video frame carries
// them in its header, as nested tag/length/value records with an LZ4 frame inside.
#pragma once
#include "Recordings.h"
#include <QRectF>

struct Box {
    int kind = 0; // one of Detection::Person, Vehicle, Animal
    QRectF rect;  // fractions of the picture, 0..1
    int confidence = 0; // percent
};

struct FrameBoxes {
    bool known = false; // false: this frame says nothing, the previous boxes still hold
    qint64 lagUs = 0;   // the boxes belong to a frame this much earlier
    QList<Box> boxes;
};

namespace boxes {
QByteArray unpackLz4(QByteArrayView frame); // empty if damaged
FrameBoxes parse(QByteArrayView extra, bool keyFrame);
}
