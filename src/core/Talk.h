// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Speaking through a camera: ability (command 10), start (201), sound (202), stop (11).
#pragma once
#include <QByteArray>
#include <QList>

namespace talk {

struct Ability {
    int rate = 16000;
    int samples = 1024; // in one block
    QByteArray duplex, mode, priority, precision, track;
    int blockSize() const { return samples / 2 + 4; }
};

// Throws bc::Error if the camera wants sound in a form this can't make.
Ability readAbility(const QByteArray &xml);
QByteArray startMessage(int channel, const Ability &a);
QByteArray packet(const QByteArray &block); // a block as the camera wants it wrapped

// 16-bit mono sound to 4-bit IMA ADPCM. Keeps its state from one block to the next, or every block would click.
class Encoder
{
public:
    explicit Encoder(int samplesPerBlock) : m_samples(samplesPerBlock) {}
    QList<QByteArray> feed(const QByteArray &pcm); // the blocks that are now full

private:
    int m_samples;
    int m_last = 0, m_step = 0;
    QByteArray m_waiting;
};

QList<int> ringing(const QByteArray &events); // cameras whose doorbell is being pressed

}
