// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The recorders in use, and cameras without one, which count as a recorder with a single camera. A camera's number says which one it is on: those of recorder 0 count from 0,
// those of recorder 1 from 1000 and so on. Only what goes to a device uses its own numbers, see wire().
#pragma once
#include "BcSession.h"
#include <QList>

struct Device {
    int number = -1;
    bc::Endpoint ep;
    QByteArray cert;
    QString name;
    bool single = false; // a camera on its own, not a recorder
    bool valid() const { return number >= 0; }
};

namespace devices {

constexpr int Span = 1000;
// Some cameras have a second lens that zooms or follows. It has pictures of its own and nothing else, so
// it counts as a camera whose number is higher by this.
constexpr int Lens = 500;
constexpr int wire(int channel) { return channel < 0 ? channel : channel % Lens; }
constexpr bool secondLens(int channel) { return channel >= 0 && channel % Span >= Lens; }
constexpr int firstLens(int channel) { return secondLens(channel) ? channel - Lens : channel; }
constexpr int numberOf(int channel) { return channel < 0 ? -1 : channel / Span; }
constexpr int base(int number) { return number * Span; }

// Any thread may ask; the main thread says what there is.
void set(const Device &d);
void remove(int number);
QList<Device> all(); // by number
Device get(int number); // not valid() if there is no such recorder
inline Device of(int channel) { return get(numberOf(channel)); }

} // namespace devices
