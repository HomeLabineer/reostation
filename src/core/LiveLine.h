// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Live video in Fluent over Reolink's own protocol: one signed-in connection for each device, however many of its
// cameras are watched, and one stream for each camera, however many watch it. All of this may be called from any thread.
#pragma once
#include "BcSession.h"
#include "ByteQueue.h"
#include "MediaParser.h"
#include "NvrHttp.h"
#include <memory>

namespace liveline {

// Whoever wants a camera's pictures. Called in the connection's thread, where nobody may hold up the others.
class Viewer
{
public:
    virtual ~Viewer() = default;
    // Starts with a full picture at 0. False if it can't take any more; then it hears nothing further.
    virtual bool frame(const MediaFrame &f) = 0;
    // It has everything there was, and this camera sends sound or doesn't.
    virtual void caughtUp(bool sound) { Q_UNUSED(sound) }
    // Nothing more will come. The reason is in the log.
    virtual void over() = 0;
};

using Seat = std::shared_ptr<void>; // whoever lets go of it watches no longer
Seat watch(const bc::Endpoint &ep, const Camera &cam, const std::shared_ptr<Viewer> &viewer);

// The same, repackaged for the player. When this goes, so does the queue.
struct Playing {
    std::shared_ptr<ByteQueue> queue;
    Seat seat;
    ~Playing();
};
std::unique_ptr<Playing> play(const bc::Endpoint &ep, const Camera &cam);

// Whether to try this way first. Not after it failed: a camera is left alone for some minutes, a device that only shows
// one camera at a time for as long as the program runs, and one that can't be reached for some seconds, more each time.
bool ready(const bc::Endpoint &ep, const Camera &cam);

// Connections nobody uses any more close at once, not after a few seconds: this device's, or all of them and for good.
void hurry(const bc::Endpoint &ep);
void hurry();

// For tests.
struct Times {
    int linger = 5000;   // without a viewer
    int silence = 5000;  // of one camera
    int patience = 15000; // until a battery camera is awake, and until a silent connection counts as lost
    int alone = 600'000; // so long a camera that didn't work is left alone
    qsizetype most = 4 * 1024 * 1024; // kept for a player that lags, and of the pictures since the last full one
};
extern Times times; // change it before the first connection
void forget(); // what went wrong before

} // namespace liveline
