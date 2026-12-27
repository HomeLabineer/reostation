// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Cameras that turn and zoom. Everything here goes through NvrHttp and blocks.
#pragma once
#include "NvrHttp.h"
#include <optional>

namespace ptz {

struct Place {
    int id = 0;
    QString name;
};
struct Able {
    bool pan = false, tilt = false, zoom = false, speed = false, places = false;
    QList<Place> saved, patrols;
    int freeId = -1; // for the next saved place
    int freePatrol = -1;

    bool focus = false; // can be set by hand
    int focusMin = 0, focusMax = 0, focusAt = 0;
    std::optional<bool> autoFocus, tracks; // on or off; empty: it can't
    struct Guard { // where it goes back to by itself
        bool set = false, on = false;
        int seconds = 60;
    };
    std::optional<Guard> guard;
    bool any() const { return pan || tilt || zoom; }
    bool extras() const { return focus || autoFocus || tracks || guard; }
};

Able read(NvrHttp &http, int channel);
// x: -1 left, 1 right; y: -1 down, 1 up. The camera keeps going until it is told to stop.
QString direction(int x, int y);
void move(NvrHttp &http, int channel, const QString &op, int speed); // speed 0: leave it to the camera
void stop(NvrHttp &http, int channel);
void go(NvrHttp &http, int channel, int place);
void savePlace(NvrHttp &http, int channel, const Place &p); // where it looks now
void removePlace(NvrHttp &http, int channel, const Place &p);
void patrol(NvrHttp &http, int channel, int id, bool on);
void savePatrol(NvrHttp &http, int channel, int id, const QString &name, const QList<Place> &places, int seconds); // at each
void removePatrol(NvrHttp &http, int channel, const Place &p);

void focusAt(NvrHttp &http, int channel, int position);
void setAutoFocus(NvrHttp &http, int channel, bool on);
void setGuardHere(NvrHttp &http, int channel); // and has it go back there
void setGuard(NvrHttp &http, int channel, bool on);
void goToGuard(NvrHttp &http, int channel);
void setTracking(NvrHttp &http, int channel, bool on); // after people and the like

}
