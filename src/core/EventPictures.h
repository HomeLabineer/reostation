// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Pictures of a detection, taken from its recording: where it begins, when the camera saw best
// what it recognised, where it ends, and one for every second. Blocking; use a worker thread.
#pragma once
#include "Boxes.h"
#include "Movie.h"

namespace eventpictures {

// Longer detections are cut off here: it is what one look at them has to load.
constexpr int kLongest = 180;

struct Shot {
    enum Role { Begin, Best, End, Second } role = Second;
    int offset = 0; // tenths of a second from the start of the detection; can be a little negative
    movie::Picture picture;
};
using Sink = std::function<bool(Shot &&)>; // return false to stop

// The box a picture should be about, out of those the camera drew; null if none fits `kinds`.
const Box *subject(const QList<Box> &all, int kinds);
// The part of a picture to show around it, 16 to 9 wherever the picture is big enough. `size` in pixels.
QRectF around(const QRectF &box, const QSize &size);

// Begin, Best and End, in that order.
void summary(bc::Session &s, const Camera &cam, const Detection &d, int width, const Sink &sink);
// One picture for each second.
void seconds(bc::Session &s, const Camera &cam, const Detection &d, int width, const Sink &sink);

// What the camera sees now, in Clear. With kinds, the part of it around such a thing if the camera points one out.
movie::Picture glance(bc::Session &s, const Camera &cam, int width, int kinds = 0);

// What a camera recorded at a moment, from Fluent and whole. Reads the little it asks for to the end, because a device
// hangs up on whoever stops early; so one session does for many.
movie::Picture past(bc::Session &s, const Camera &cam, const QDateTime &at, int width);

} // namespace eventpictures
