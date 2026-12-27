// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Light, siren and recorded messages of a camera, at once and by hand. Goes through NvrHttp and blocks.
#pragma once
#include "NvrHttp.h"

namespace deter {

struct Able {
    bool light = false, lit = false, siren = false;
    bool speaks = false; // a doorbell that can play a message on demand
    QList<std::pair<int, QString>> messages; // recorded in the Reolink app
};
Able read(NvrHttp &http, int channel);
QHash<int, Able> readAll(NvrHttp &http, const QList<int> &channels); // one that doesn't answer is left out
void setLight(NvrHttp &http, int channel, bool on);
void say(NvrHttp &http, int channel, int message);
void sound(NvrHttp &http, int channel); // a few times, then it stops by itself, even if we are gone
void hush(NvrHttp &http, int channel);

}
