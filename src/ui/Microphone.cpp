// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Talker.h"
#include "BcSession.h"

#include <QDeadlineTimer>
#include <memory>
#include <pulse/error.h>
#include <pulse/pulseaudio.h>
#include <pulse/simple.h>

// The name of what would be recorded; empty if the sound service doesn't say in time.
static QByteArray defaultSource()
{
    QByteArray name;
    pa_mainloop *loop = pa_mainloop_new();
    pa_context *c = pa_context_new(pa_mainloop_get_api(loop), "ReoStation");
    bool done = false;
    struct Answer {
        QByteArray *name;
        bool *done;
    } answer{&name, &done};
    if (pa_context_connect(c, nullptr, PA_CONTEXT_NOAUTOSPAWN, nullptr) >= 0) {
        bool asked = false;
        for (QDeadlineTimer deadline(2000); !done && !deadline.hasExpired();) {
            pa_mainloop_prepare(loop, 100000);
            pa_mainloop_poll(loop);
            pa_mainloop_dispatch(loop);
            const auto state = pa_context_get_state(c);
            if (!PA_CONTEXT_IS_GOOD(state))
                break;
            if (state == PA_CONTEXT_READY && !asked) {
                asked = true;
                pa_operation_unref(pa_context_get_server_info(c, [](pa_context *, const pa_server_info *i, void *to) {
                    auto *a = static_cast<Answer *>(to);
                    *a->name = i ? i->default_source_name : nullptr;
                    *a->done = true;
                }, &answer));
            }
        }
        pa_context_disconnect(c);
    }
    pa_context_unref(c);
    pa_mainloop_free(loop);
    return name;
}

bool Talker::isMicrophone(const QByteArray &source) { return !source.endsWith(".monitor"); }

// PulseAudio's own interface, which PipeWire answers too, so it works on nearly every desktop.
std::function<Talker::Read(int, int)> Talker::microphone = [](int rate, int bytes) -> Read {
    if (!isMicrophone(defaultSource())) // what the computer plays would go out through the camera
        throw bc::Error(Talker::tr("Connect a microphone to talk through the camera."));
    const pa_sample_spec spec{PA_SAMPLE_S16LE, uint32_t(rate), 1};
    pa_buffer_attr buffer{uint32_t(-1), uint32_t(-1), uint32_t(-1), uint32_t(-1), uint32_t(bytes)};
    int error = 0;
    std::shared_ptr<pa_simple> in(pa_simple_new(nullptr, "ReoStation", PA_STREAM_RECORD, nullptr, "Talking through a camera", &spec, nullptr, &buffer, &error),
                                  [](pa_simple *p) { if (p) pa_simple_free(p); });
    if (!in)
        throw bc::Error(Talker::tr("Couldn't use the microphone. Check your sound settings. %1").arg(QString::fromUtf8(pa_strerror(error))));
    return [in](QByteArray &to) {
        int e = 0;
        if (pa_simple_read(in.get(), to.data(), size_t(to.size()), &e) < 0)
            throw bc::Error(Talker::tr("The microphone stopped working. %1").arg(QString::fromUtf8(pa_strerror(e))));
    };
};
