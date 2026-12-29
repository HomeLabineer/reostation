// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The microphone on Windows: the plain old way, which also changes the sample rate for us.
#include "Talker.h"
#include "BcSession.h"

#include <array>
#include <cstring>
#include <memory>
#include <qt_windows.h>
#include <mmsystem.h>

namespace {
struct Recording {
    static constexpr int kPieces = 4;
    HWAVEIN device = nullptr;
    HANDLE ready = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    std::array<WAVEHDR, kPieces> heads{};
    std::array<QByteArray, kPieces> pieces;
    int next = 0, used = 0; // the piece being read, and how much of it

    ~Recording()
    {
        if (device) {
            waveInReset(device);
            for (WAVEHDR &h : heads)
                waveInUnprepareHeader(device, &h, sizeof h);
            waveInClose(device);
        }
        CloseHandle(ready);
    }
};

QString why(MMRESULT r)
{
    wchar_t t[MAXERRORLENGTH] = {};
    waveInGetErrorTextW(r, t, MAXERRORLENGTH);
    return QString::fromWCharArray(t);
}
}

// Windows only offers real inputs unless someone has turned on "Stereo Mix" themselves.
bool Talker::isMicrophone(const QByteArray &source) { return !source.endsWith(".monitor"); }

std::function<Talker::Read(int, int)> Talker::microphone = [](int rate, int bytes) -> Read {
    if (waveInGetNumDevs() == 0)
        throw bc::Error(Talker::tr("Connect a microphone to talk through the camera."));
    auto in = std::make_shared<Recording>();
    WAVEFORMATEX f = {};
    f.wFormatTag = WAVE_FORMAT_PCM;
    f.nChannels = 1;
    f.nSamplesPerSec = DWORD(rate);
    f.wBitsPerSample = 16;
    f.nBlockAlign = 2;
    f.nAvgBytesPerSec = DWORD(rate) * 2;
    MMRESULT r = waveInOpen(&in->device, WAVE_MAPPER, &f, reinterpret_cast<DWORD_PTR>(in->ready), 0, CALLBACK_EVENT);
    if (r != MMSYSERR_NOERROR)
        in->device = nullptr;
    for (int i = 0; i < Recording::kPieces && r == MMSYSERR_NOERROR; ++i) {
        in->pieces[size_t(i)].resize(bytes);
        WAVEHDR &h = in->heads[size_t(i)];
        h.lpData = in->pieces[size_t(i)].data();
        h.dwBufferLength = DWORD(bytes);
        r = waveInPrepareHeader(in->device, &h, sizeof h);
        if (r == MMSYSERR_NOERROR)
            r = waveInAddBuffer(in->device, &h, sizeof h);
    }
    if (r == MMSYSERR_NOERROR)
        r = waveInStart(in->device);
    if (r != MMSYSERR_NOERROR)
        throw bc::Error(Talker::tr("Couldn't use the microphone. Check your sound settings. %1").arg(why(r)));
    return [in](QByteArray &to) {
        for (int filled = 0; filled < to.size();) {
            WAVEHDR &h = in->heads[size_t(in->next)];
            while (!(h.dwFlags & WHDR_DONE))
                if (WaitForSingleObject(in->ready, 3000) == WAIT_TIMEOUT && !(h.dwFlags & WHDR_DONE))
                    throw bc::Error(Talker::tr("The microphone stopped working. %1").arg(QString()).trimmed());
            const int n = int(qMin<qsizetype>(to.size() - filled, int(h.dwBytesRecorded) - in->used));
            std::memcpy(to.data() + filled, h.lpData + in->used, size_t(n));
            filled += n;
            in->used += n;
            if (in->used < int(h.dwBytesRecorded))
                continue;
            in->used = 0;
            h.dwFlags &= ~DWORD(WHDR_DONE);
            const MMRESULT e = waveInAddBuffer(in->device, &h, sizeof h);
            if (e != MMSYSERR_NOERROR)
                throw bc::Error(Talker::tr("The microphone stopped working. %1").arg(why(e)));
            in->next = (in->next + 1) % Recording::kPieces;
        }
    };
};
