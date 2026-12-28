// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Live video in Fluent over Reolink's own protocol: one signed-in connection for each device, however many of its
// cameras are watched, and one stream for each camera, however many watch it. A stream that stops or a connection that
// breaks is replaced by itself, and whoever watches only sees a pause. All of this may be called from any thread.
#pragma once
#include "BcSession.h"
#include "ByteQueue.h"
#include "MediaParser.h"
#include "NvrHttp.h"
#include <functional>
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
    // Nothing comes because the device can't be reached; it goes on by itself once it is back, or over() follows.
    virtual void waiting(bool on) { Q_UNUSED(on) }
    // Nothing more will come. The reason is in the log.
    virtual void over() = 0;
};

using Seat = std::shared_ptr<void>; // whoever lets go of it watches no longer
Seat watch(const bc::Endpoint &ep, const Camera &cam, const std::shared_ptr<Viewer> &viewer);

// The same, repackaged for the player. When this goes, so does the queue.
struct Playing {
    enum class State { Starting, Playing, Waiting, Over }; // Waiting: for the device to be back, see Viewer
    std::function<State()> state;
    std::shared_ptr<ByteQueue> queue;
    Seat seat;
    ~Playing();
};
std::unique_ptr<Playing> play(const bc::Endpoint &ep, const Camera &cam);

// Whether to try this way first. Not for a camera that didn't work, for some minutes and longer each time; not for any
// while RTSP has stepped in for the whole device; and never again for a device that only shows one camera at a time.
// anyway: even if RTSP has stepped in for the whole device. For whoever has just lost that, too.
bool ready(const bc::Endpoint &ep, const Camera &cam, bool anyway = false);
// For those that watch over RTSP meanwhile: whether to try to come back now, without anyone noticing. While nothing
// plays this way, it says yes to one of them at a time and then not for a while, longer each time.
bool invites(const bc::Endpoint &ep, const Camera &cam);

// Connections nobody uses any more close at once, not after a few seconds: this device's, or all of them and for good.
void hurry(const bc::Endpoint &ep);
void hurry();

// For tests.
struct Times {
    int linger = 5000;    // without a viewer
    int again = 3000;     // silence of a camera that has played, until it is asked for again
    int silence = 5000;   // until one that shows nothing at all is given up
    int patience = 15000; // the same for a battery camera, which has to wake up
    int lost = 10000;     // silence of all of them, until the connection counts as lost
    int retry = 2000;     // between tries while nothing at the device answers
    int step = 10000;     // until the first try to come back from RTSP; later ones take up to 60 times as long
    int alone = 60000;    // the same for a single camera; up to 30 times as long
    int settled = 600'000; // what works for so long has nothing held against it any more
    qsizetype most = 4 * 1024 * 1024; // kept for a player that lags, and of the pictures since the last full one
};
extern Times times; // change it before the first connection
void forget(); // what went wrong before

} // namespace liveline
