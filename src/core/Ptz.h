// Cameras that turn and zoom. Everything here goes through NvrHttp and blocks.
#pragma once
#include "NvrHttp.h"

namespace ptz {

struct Place {
    int id = 0;
    QString name;
};
struct Able {
    bool pan = false, tilt = false, zoom = false, speed = false, places = false;
    QList<Place> saved, patrols;
    int freeId = -1; // for the next saved place
    bool any() const { return pan || tilt || zoom; }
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

}
