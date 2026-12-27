// Light and siren of a camera, at once and by hand. Goes through NvrHttp and blocks.
#pragma once
#include "NvrHttp.h"

namespace deter {

struct Able {
    bool light = false, lit = false, siren = false;
};
Able read(NvrHttp &http, int channel);
void setLight(NvrHttp &http, int channel, bool on);
void sound(NvrHttp &http, int channel); // a few times, then it stops by itself, even if we are gone
void hush(NvrHttp &http, int channel);

}
