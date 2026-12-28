// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Light, siren, two-way audio and recorded messages of a camera, at once and by hand. Goes through NvrHttp and blocks.
#pragma once
#include "NvrHttp.h"
#include <optional>

namespace deter {

struct Able {
    bool light = false, lit = false, siren = false;
    bool speaks = false; // a doorbell that can play a message on demand
    QList<std::pair<int, QString>> messages; // recorded in the Reolink app
    std::optional<bool> talks; // two-way audio, if it's clear
};
// all: what every camera of a device says it can do. Empty if this one's list leaves it open.
std::optional<bool> talks(const QJsonArray &all, int channel);
Able read(NvrHttp &http, int channel);
QHash<int, Able> readAll(NvrHttp &http, const QList<int> &channels); // one that doesn't answer is left out
void setLight(NvrHttp &http, int channel, bool on);
void say(NvrHttp &http, int channel, int message);
void sound(NvrHttp &http, int channel); // a few times, then it stops by itself, even if we are gone
void hush(NvrHttp &http, int channel);

}
