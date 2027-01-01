// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "MpvWidget.h"
#include "Report.h"
#include "Layouts.h"
#include "Movie.h"
#include "Timeline.h"
#include "Volumes.h"

#include <QOpenGLFunctions>
#include <QApplication>
#include <QFontMetrics>
#include <QImage>
#include <QTransform>
#include <QOpenGLContext>
#include <QPainter>
#include <QPointer>
#include <mpv/client.h>
#include <mpv/render_gl.h>
#include <mpv/stream_cb.h>
#include <QMouseEvent>
#include <QNativeGestureEvent>
#include <QWheelEvent>
#include <QWindow>
#include <cmath>
#include <stdexcept>

// The camera name and any message, on a layer of their own above the video.
class Overlay : public QWidget
{
public:
    explicit Overlay(QWidget *parent) : QWidget(parent) { setAttribute(Qt::WA_TransparentForMouseEvents); }
    QString title, message, zoom;
    int channel = -1;
    QList<Box> boxes;
    bool covered = false;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        if (covered)
            p.fillRect(rect(), QColor(0x14, 0x16, 0x1b));
        const auto *video = static_cast<const MpvWidget *>(parentWidget());
        for (const Box &b : boxes) {
            const QRectF r(video->pictureToWidget(b.rect.topLeft()), video->pictureToWidget(b.rect.bottomRight()));
            const QColor c = Timeline::colour(b.kind);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(QColor(0, 0, 0, 110), 4));
            p.drawRoundedRect(r, 4, 4);
            p.setPen(QPen(c, 2));
            p.drawRoundedRect(r, 4, 4);
            const QString text = QStringLiteral("%1 %2%").arg(b.kind == Detection::Person ? MpvWidget::tr("Person") : b.kind == Detection::Vehicle ? MpvWidget::tr("Vehicle") : MpvWidget::tr("Animal")).arg(b.confidence);
            const QFontMetrics fm(p.font());
            const double h = fm.height() + 2;
            const QRectF tag(qBound(0.0, r.left() - 1, qMax(0.0, width() - fm.horizontalAdvance(text) - 12.0)), r.top() >= h ? r.top() - h : r.top(), fm.horizontalAdvance(text) + 12, h);
            p.setPen(Qt::NoPen);
            p.setBrush(c.darker(125));
            p.drawRoundedRect(tag, 4, 4);
            p.setPen(Qt::white);
            p.drawText(tag, Qt::AlignCenter, text);
        }
        const auto label = [&](const QString &text, bool centred) {
            const QFontMetrics fm(p.font());
            const QString t = fm.elidedText(text, Qt::ElideRight, width() - 32);
            const int w = fm.horizontalAdvance(t) + 16, h = fm.height() + 6;
            const QRect r = centred ? QRect((width() - w) / 2, (height() - h) / 2, w, h) : layouts::labelRect(size(), {w, h}, MpvWidget::titlePlaces.value(channel));
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0, 0, 0, 160));
            p.drawRoundedRect(r, 4, 4);
            p.setPen(Qt::white);
            p.drawText(r, Qt::AlignCenter, t);
        };
        if (const QString t = video->label(); !t.isEmpty())
            label(t, false);
        if (!message.isEmpty())
            label(message, true);
        if (!zoom.isEmpty()) {
            const QFontMetrics fm(p.font());
            const int w = fm.horizontalAdvance(zoom) + 16, h = fm.height() + 6;
            const QRect r(width() - w - 8, height() - h - 8, w, h);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0, 0, 0, 160));
            p.drawRoundedRect(r, 4, 4);
            p.setPen(Qt::white);
            p.drawText(r, Qt::AlignCenter, zoom);
        }
    }
};

// libmpv calls these from its own threads.
struct MpvCallbacks {
    // mpv may still call off a stream while, or just after, another of its threads closes it. So what it holds
    // stays until mpv itself is gone; only the video goes at once.
    struct Cookie {
        QMutex mutex;
        std::shared_ptr<ByteQueue> queue;
        std::shared_ptr<ByteQueue> now()
        {
            QMutexLocker lock(&mutex);
            return queue;
        }
    };
    static GLsync QOPENGLF_APIENTRY noFence(GLenum, GLbitfield) { return nullptr; }
    static void *glAddress(void *, const char *name) { return MpvWidget::glFunction(name); }
    static void *address(const char *name)
    {
        // mpv 0.40 and 0.41 make a fence for every picture drawn into someone else's window and never delete one:
        // gigabytes after a day or two of live video. Nothing here needs fences. Fixed in mpv 0.42.
        if (!qstrcmp(name, "glFenceSync"))
            return reinterpret_cast<void *>(&noFence);
        auto *c = QOpenGLContext::currentContext();
        return c ? reinterpret_cast<void *>(c->getProcAddress(name)) : nullptr;
    }
    static void redraw(void *w)
    {
        auto *self = static_cast<MpvWidget *>(w);
        QMetaObject::invokeMethod(self, [self] { self->nextPicture(); }, Qt::QueuedConnection);
    }
    static void wake(void *w)
    {
        auto *self = static_cast<MpvWidget *>(w);
        QMetaObject::invokeMethod(self, [self] { self->handleEvents(); }, Qt::QueuedConnection);
    }
    static int open(void *w, char *uri, mpv_stream_cb_info *info)
    {
        auto *self = static_cast<MpvWidget *>(w);
        QMutexLocker lock(&self->m_queueMutex);
        // An overtaken request must not take the video meant for the next: closing it would end that too.
        if (!self->m_queue || QByteArray(uri) != self->m_queueUrl)
            return MPV_ERROR_LOADING_FAILED;
        auto cookie = std::make_shared<Cookie>();
        cookie->queue = self->m_queue;
        self->m_opened.push_back(cookie);
        info->cookie = cookie.get();
        info->read_fn = [](void *c, char *buf, uint64_t n) -> int64_t {
            const auto q = static_cast<Cookie *>(c)->now();
            return q ? q->read(buf, qint64(qMin<uint64_t>(n, 1 << 20))) : -1;
        };
        info->close_fn = [](void *c) {
            auto *one = static_cast<Cookie *>(c);
            if (const auto q = one->now())
                q->abort();
            QMutexLocker lock(&one->mutex);
            one->queue.reset();
        };
        info->cancel_fn = [](void *c) {
            if (const auto q = static_cast<Cookie *>(c)->now())
                q->abort();
        };
        return 0;
    }
};

// Two fingers on a touchpad: a begin, relative steps and an end, on Wayland and X11 alike. They are taken as they
// reach a window. Qt would pass them on by their place on the screen, which Wayland doesn't tell: with several
// windows open, the wrong one could zoom. It also lets them through to a window behind a dialog.
class Pinches : public QObject
{
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject *o, QEvent *e) override
    {
        if (e->type() != QEvent::NativeGesture || !o->isWindowType())
            return false;
        const auto *g = static_cast<QNativeGestureEvent *>(e);
        if (g->gestureType() == Qt::BeginNativeGesture) { // whatever happens on the way, it stays with this picture
            m_zoomed = false;
            m_view = under(o, g->position());
            if (m_view)
                m_view->m_little = 1;
        } else if (g->gestureType() == Qt::ZoomNativeGesture && m_view && m_view->m_zoomable && m_view->m_picture) {
            const double before = m_view->m_zoom;
            m_view->zoomAt(m_view->mapFrom(m_view->window(), g->position()), qBound(0.5, 1 + g->value(), 2.0));
            if (m_view->m_zoom != before) {
                m_zoomed = true;
                emit m_view->zoomed(false);
            }
        } else if (g->gestureType() == Qt::EndNativeGesture) {
            if (std::exchange(m_zoomed, false) && m_view)
                emit m_view->zoomed(true);
            m_view = nullptr;
        }
        return false; // others may want to know that someone is there
    }

private:
    static MpvWidget *under(const QObject *window, const QPointF &at)
    {
        const QWidget *dialog = QApplication::activeModalWidget();
        if (QApplication::activePopupWidget())
            return nullptr;
        for (QWidget *top : QApplication::topLevelWidgets())
            if (top->windowHandle() == window && (!dialog || dialog == top))
                for (QWidget *w = top->childAt(at.toPoint()); w; w = w->parentWidget()) // buttons on the picture count as the picture
                    if (auto *v = qobject_cast<MpvWidget *>(w))
                        return v;
        return nullptr;
    }

    QPointer<MpvWidget> m_view;
    bool m_zoomed = false;
};

void *MpvWidget::glFunction(const char *name) { return MpvCallbacks::address(name); }

MpvWidget::MpvWidget(Mode mode, QWidget *parent) : QOpenGLWidget(parent)
{
    static QPointer<Pinches> pinches;
    if (!pinches) {
        pinches = new Pinches(qApp);
        qApp->installEventFilter(pinches);
    }
    setMinimumSize(160, 90);
    m_overlay = new Overlay(this);
    m_mpv = mpv_create();
    if (!m_mpv)
        throw std::runtime_error("Could not start the video player");
    const auto set = [this](const char *k, const char *v) { mpv_set_option_string(m_mpv, k, v); };
    set("config", "no");
    set("vo", "libmpv");
    // Copying modes on purpose: Intel's driver crashes if a video is closed while one of its own
    // frames is still being drawn. A copy costs little at camera frame rates.
#ifdef Q_OS_WIN
    set("hwdec", "d3d11va-copy,nvdec-copy,vulkan-copy");
#else
    set("hwdec", "vaapi-copy,nvdec-copy,vulkan-copy");
#endif
    set("terminal", "no");
    set("osc", "no");
    set("osd-level", "0");
    set("load-scripts", "no");
    set("clipboard-backends", ""); // a camera app has no business reading the clipboard
    set("ytdl", "no");
    set("audio-client-name", "ReoStation");
    if (silent)
        set("ao", "null");
    set("keep-open", "yes");
    set("rtsp-transport", "tcp");
    set("network-timeout", "10");
    m_live = mode == Mode::Live;
    m_mode = mode;
    if (mode == Mode::Live) {
        set("profile", "low-latency");
        set("aid", "no");
        set("keep-open-pause", "no"); // or a camera that comes back after a cut would show one picture and stand still
        set("cache", "no");
        set("demuxer-lavf-o-append", "fflags=nobuffer");
    } else if (mode == Mode::File) {
        set("pause", "yes");
        set("hr-seek", "yes");
        m_paused = true;
        m_zoomable = false;
    } else {
        set("cache", "yes");
        set("demuxer-max-bytes", "32MiB"); // half a minute in Clear; every camera on screen has its own
        set("demuxer-max-back-bytes", "0"); // going back asks the recorder again
        set("demuxer-lavf-format", "mpegts");
        // We made this stream ourselves, so there is little to find out about it.
        set("demuxer-lavf-analyzeduration", "0.5");
        set("demuxer-lavf-probesize", "2000000");
    }
    if (mpv_initialize(m_mpv) < 0) {
        mpv_destroy(m_mpv);
        throw std::runtime_error("Could not start the video player");
    }
    if (static bool told = false; !std::exchange(told, true)) { // which one it is depends on the system
        char *v = mpv_get_property_string(m_mpv, "mpv-version"), *f = mpv_get_property_string(m_mpv, "ffmpeg-version");
        logbook::add(QStringLiteral("player"), QStringLiteral("%1, FFmpeg %2").arg(QString::fromUtf8(v), QString::fromUtf8(f)));
        mpv_free(v);
        mpv_free(f);
    }
    mpv_stream_cb_add_ro(m_mpv, "reostation", this, &MpvCallbacks::open);
    mpv_request_log_messages(m_mpv, "error");
    mpv_observe_property(m_mpv, 0, "time-pos", MPV_FORMAT_DOUBLE);
    mpv_observe_property(m_mpv, 0, "eof-reached", MPV_FORMAT_FLAG);
    // Told, never asked for: an answer can take as long as the player waits for its next picture to be painted, and
    // that is done by whoever is asking. With several cameras the window stood still for seconds.
    mpv_observe_property(m_mpv, 0, "video-out-params", MPV_FORMAT_NODE);
    mpv_observe_property(m_mpv, 0, "track-list", MPV_FORMAT_NODE);
    mpv_set_wakeup_callback(m_mpv, &MpvCallbacks::wake, this);
    connect(&Volumes::all(), &Volumes::changed, this, &MpvWidget::applyVolume);
}

void MpvWidget::applyVolume()
{
    if (m_mode == Mode::File) // a cut sounds as it will be saved
        return;
    double v = Volumes::all().of(static_cast<Overlay *>(m_overlay)->channel);
    mpv_set_property_async(m_mpv, 0, "volume", MPV_FORMAT_DOUBLE, &v);
}

MpvWidget::~MpvWidget()
{
    mpv_set_wakeup_callback(m_mpv, nullptr, nullptr);
    {
        QMutexLocker lock(&m_queueMutex);
        if (m_queue)
            m_queue->abort();
    }
    makeCurrent();
    if (m_render) {
        mpv_render_context_set_update_callback(m_render, nullptr, nullptr);
        mpv_render_context_free(m_render);
    }
    doneCurrent();
    mpv_terminate_destroy(m_mpv);
}

void MpvWidget::setTitle(const QString &t, int channel)
{
    static_cast<Overlay *>(m_overlay)->channel = channel;
    static_cast<Overlay *>(m_overlay)->title = t;
    applyVolume();
    m_overlay->update();
}

void MpvWidget::setBoxes(const QList<Box> &b)
{
    auto &now = static_cast<Overlay *>(m_overlay)->boxes;
    if (b.isEmpty() && now.isEmpty())
        return;
    now = b;
    now.removeIf([](const Box &x) { return x.confidence < 40; }); // weaker guesses are mostly wrong
    m_overlay->update();
}

void MpvWidget::setTime(const QDateTime &t)
{
    const bool same = m_time.isValid() == t.isValid() && m_time.toSecsSinceEpoch() == t.toSecsSinceEpoch();
    m_time = t;
    if (clock && !same)
        m_overlay->update();
}

QString MpvWidget::labelText(const QString &name, const QDateTime &t, const QFontMetrics &fm, int width)
{
    if (!t.isValid())
        return name;
    const QString gap = name.isEmpty() ? QString() : QStringLiteral("   "), hour = t.toString(QStringLiteral("HH:mm:ss"));
    const QString all = name + gap + t.toString(QStringLiteral("ddd d MMM yyyy  ")) + hour;
    if (fm.horizontalAdvance(all) <= width)
        return all;
    const QString less = name + gap + hour;
    return name.isEmpty() || fm.horizontalAdvance(less) <= width ? less : fm.elidedText(name, Qt::ElideRight, qMax(0, width - fm.horizontalAdvance(gap + hour))) + gap + hour;
}

QString MpvWidget::label() const
{
    const auto *o = static_cast<const Overlay *>(m_overlay);
    // With a message there is no picture, or an old one: its time would mislead.
    return labelText(titleShown() ? o->title : QString(), clock && o->message.isEmpty() ? m_time : QDateTime(), o->fontMetrics(), o->width() - 32);
}

bool MpvWidget::titleShown() const
{
    const auto *o = static_cast<const Overlay *>(m_overlay);
    return !o->title.isEmpty() && (titles || !o->message.isEmpty());
}

QString MpvWidget::message() const { return static_cast<const Overlay *>(m_overlay)->message; }

void MpvWidget::setCovered(bool on)
{
    static_cast<Overlay *>(m_overlay)->covered = on;
    m_overlay->update();
}

int MpvWidget::boxCount() const { return int(static_cast<Overlay *>(m_overlay)->boxes.size()); }

void MpvWidget::setMessage(const QString &t)
{
    static_cast<Overlay *>(m_overlay)->message = t;
    m_overlay->update();
}

void MpvWidget::resizeEvent(QResizeEvent *e)
{
    QOpenGLWidget::resizeEvent(e);
    m_overlay->setGeometry(rect());
    applyZoom();
}

void MpvWidget::load(const QByteArray &url)
{
    m_wanted = -1;
    m_time = {};
    if (!m_render) { // the player would drop the picture for good and only play the sound
        m_early = url;
        return;
    }
    command({"loadfile", url, "replace"}, ++m_serial);
}

void MpvWidget::command(const QByteArrayList &args, quint64 id)
{
    QList<const char *> c;
    for (const auto &a : args)
        c << a.constData();
    c << nullptr;
    mpv_command_async(m_mpv, id, c.data());
}

void MpvWidget::playUrl(const QString &url)
{
    m_picture = false;
    load(url.toUtf8());
    update();
}

void MpvWidget::playQueue(std::shared_ptr<ByteQueue> queue)
{
    {
        QMutexLocker lock(&m_queueMutex);
        if (m_queue)
            m_queue->abort();
        m_queue = std::move(queue);
        m_queueUrl = "reostation://" + QByteArray::number(++m_queueCount);
    }
    m_position = 0;
    load(m_queueUrl);
}

void MpvWidget::stop()
{
    {
        QMutexLocker lock(&m_queueMutex);
        if (m_queue)
            m_queue->abort();
        m_queue.reset();
    }
    m_picture = false;
    m_time = {};
    m_early.clear();
    m_wanted = -1;
    ++m_serial;
    command({"stop"});
    update();
}

void MpvWidget::setPaused(bool on)
{
    m_paused = on;
    int v = on;
    mpv_set_property_async(m_mpv, 0, "pause", MPV_FORMAT_FLAG, &v);
}

void MpvWidget::seek(double seconds)
{
    m_seeking = true;
    command({"seek", QByteArray::number(seconds, 'f', 4), "absolute+exact"});
}

void MpvWidget::setSpeed(double s) { mpv_set_property_async(m_mpv, 0, "speed", MPV_FORMAT_DOUBLE, &s); }

void MpvWidget::setMuted(bool on)
{
    // Silence it rather than drop the sound track: a recording can't rewind to pick the track up again.
    int v = on;
    mpv_set_property_async(m_mpv, 0, "mute", MPV_FORMAT_FLAG, &v);
}

void MpvWidget::setAudioTrack(bool on)
{
    const char *v = on ? "auto" : "no";
    mpv_set_property_async(m_mpv, 0, "aid", MPV_FORMAT_STRING, &v);
}

QSizeF MpvWidget::shownSize() const
{
    const QSizeF v = m_videoSize.isEmpty() ? QSizeF(16, 9) : QSizeF(m_videoSize);
    return v.scaled(size(), Qt::KeepAspectRatio) * m_zoom;
}

QPointF MpvWidget::pictureToWidget(const QPointF &p) const
{
    const QSizeF s = shownSize();
    return QPointF(width() / 2.0 + m_pan.x() + (p.x() - 0.5) * s.width(), height() / 2.0 + m_pan.y() + (p.y() - 0.5) * s.height());
}

void MpvWidget::applyZoom()
{
    const QSizeF s = shownSize();
    if (s.isEmpty())
        return;
    // Never drag the picture further than its own edge.
    const double mx = qMax(0.0, (s.width() - width()) / 2), my = qMax(0.0, (s.height() - height()) / 2);
    m_pan = {qBound(-mx, m_pan.x(), mx), qBound(-my, m_pan.y(), my)};
    const std::array<double, 3> now{std::log2(m_zoom), m_pan.x() / s.width(), m_pan.y() / s.height()};
    static constexpr const char *names[] = {"video-zoom", "video-pan-x", "video-pan-y"};
    for (size_t i = 0; i < now.size(); ++i)
        if (double v = now[i]; v != m_told[i]) // each makes it paint again, also when nothing has changed
            mpv_set_property_async(m_mpv, 0, names[i], MPV_FORMAT_DOUBLE, &v);
    m_told = now;
    static_cast<Overlay *>(m_overlay)->zoom = m_zoom > 1 ? QStringLiteral("%1×").arg(m_zoom, 0, 'f', 1) : QString();
    m_overlay->update();
    if (!m_dragging)
        m_zoom > 1 ? setCursor(Qt::OpenHandCursor) : unsetCursor();
}

void MpvWidget::zoomAt(const QPointF &at, double factor)
{
    // Keep aiming at the same spot while the pointer rests, even if the first steps had to
    // hold the picture centred because it was still smaller than the window.
    if (m_zoom <= 1 || (at - m_aimAt).manhattanLength() > 3) {
        const QSizeF s = shownSize();
        m_aimAt = at;
        m_aim = {(at.x() - width() / 2.0 - m_pan.x()) / s.width(), (at.y() - height() / 2.0 - m_pan.y()) / s.height()};
    }
    // Steps too small to leave the full picture add up, or a slow touchpad would never get away from it.
    const bool full = m_zoom <= 1;
    const double wanted = qBound(1.0, m_zoom * (full ? m_little : 1) * factor, 16.0);
    m_zoom = wanted < 1.02 ? 1 : wanted;
    m_little = full && m_zoom <= 1 ? wanted : 1;
    const QPointF fromCentre = at - QPointF(width() / 2.0, height() / 2.0);
    const QSizeF s = shownSize();
    m_pan = fromCentre - QPointF(m_aim.x() * s.width(), m_aim.y() * s.height()); // what is under the pointer stays there
    applyZoom();
}

void MpvWidget::panBy(const QPointF &d)
{
    m_pan += d;
    m_aimAt = {-100, -100};
    applyZoom();
}

QRectF MpvWidget::visiblePart() const
{
    const QSizeF s = shownSize();
    if (m_zoom <= 1 || s.isEmpty())
        return {0, 0, 1, 1};
    const double w = 1 / m_zoom;
    return {qBound(0.0, 0.5 - (width() / 2.0 + m_pan.x()) / s.width(), 1 - w), qBound(0.0, 0.5 - (height() / 2.0 + m_pan.y()) / s.height(), 1 - w), w, w};
}

QRectF MpvWidget::partAround() const
{
    const QSizeF s = shownSize();
    if (m_zoom <= 1 || s.isEmpty())
        return {0, 0, 1, 1};
    const double w = 1 / m_zoom;
    return {qBound(0.0, 0.5 - m_pan.x() / s.width() - w / 2, 1 - w), qBound(0.0, 0.5 - m_pan.y() / s.height() - w / 2, 1 - w), w, w};
}

void MpvWidget::setVisiblePart(const QRectF &r)
{
    const double zoom = r.width() > 0 ? qBound(1.0, 1 / r.width(), 16.0) : 1;
    m_zoom = zoom;
    const QSizeF s = shownSize();
    m_pan = {(0.5 - r.center().x()) * s.width(), (0.5 - r.center().y()) * s.height()};
    m_aimAt = {-100, -100};
    applyZoom();
}

void MpvWidget::setZoomable(bool on)
{
    m_zoomable = on;
    if (!on && m_zoom > 1)
        resetZoom();
}

void MpvWidget::resetZoom()
{
    m_zoom = 1;
    m_pan = {};
    applyZoom();
}

void MpvWidget::wheelEvent(QWheelEvent *e)
{
    if (m_zoomable && m_picture && e->angleDelta().y()) {
        zoomAt(e->position(), std::pow(1.25, e->angleDelta().y() / 120.0));
        emit zoomed(false);
    }
    e->accept();
}

void MpvWidget::mousePressEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton)
        return;
    m_down = true;
    m_dragging = false;
    m_pressed = m_last = e->position();
}

void MpvWidget::mouseMoveEvent(QMouseEvent *e)
{
    if (!m_down || m_zoom <= 1)
        return;
    if (!m_dragging && (e->position() - m_pressed).manhattanLength() < 6)
        return;
    m_dragging = true;
    setCursor(Qt::ClosedHandCursor);
    panBy(e->position() - m_last);
    m_last = e->position();
    emit zoomed(false);
}

void MpvWidget::mouseReleaseEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton || !m_down)
        return;
    m_down = false;
    const bool click = !m_dragging && (e->position() - m_pressed).manhattanLength() < 6;
    const bool dragged = std::exchange(m_dragging, false);
    applyZoom();
    if (dragged)
        emit zoomed(true);
    if (click)
        emit clicked();
}

double MpvWidget::volume() const
{
    double v = -1;
    mpv_get_property(m_mpv, "volume", MPV_FORMAT_DOUBLE, &v);
    return v;
}

bool MpvWidget::audible() const
{
    int muted = 1;
    mpv_get_property(m_mpv, "mute", MPV_FORMAT_FLAG, &muted);
    char *track = mpv_get_property_string(m_mpv, "current-tracks/audio/id");
    double pts = -1; // only known while sound is really being played
    mpv_get_property(m_mpv, "audio-pts", MPV_FORMAT_DOUBLE, &pts);
    const bool ok = !muted && track && pts >= 0 && qAbs(pts - m_position) < 2;
    mpv_free(track);
    return ok;
}

bool MpvWidget::saveSnapshot(const QString &path)
{
    const QByteArray p = path.toUtf8();
    const char *args[] = {"screenshot-to-file", p.constData(), "video", nullptr};
    if (mpv_command(m_mpv, args) < 0)
        return false;
    if (!m_sideways)
        return true;
    // The player saves the picture as it came.
    const QImage as(path);
    return arrivesSideways(as.width(), as.height()) ? as.transformed(QTransform().rotate(270)).save(path, nullptr, 93) : !as.isNull();
}

QString MpvWidget::hwdec() const
{
    char *v = mpv_get_property_string(m_mpv, "hwdec-current");
    const QString out = QString::fromUtf8(v);
    mpv_free(v);
    return out;
}

// What is true for the player as a whole, whichever video it is about: the same value isn't told a second time.
bool MpvWidget::learn(const mpv_event_property *p)
{
    const auto *data = p->format == MPV_FORMAT_NODE ? static_cast<const mpv_node *>(p->data) : nullptr; // none without a video
    const auto field = [](const mpv_node &in, const char *name) -> const mpv_node * {
        for (int i = 0; in.format == MPV_FORMAT_NODE_MAP && i < in.u.list->num; ++i)
            if (!qstrcmp(in.u.list->keys[i], name))
                return &in.u.list->values[i];
        return nullptr;
    };
    if (!qstrcmp(p->name, "track-list")) {
        if (!data || data->format != MPV_FORMAT_NODE_ARRAY || !data->u.list->num) // between two videos
            return true;
        bool sound = false;
        for (int i = 0; i < data->u.list->num; ++i)
            if (const auto *type = field(data->u.list->values[i], "type"); type && type->format == MPV_FORMAT_STRING)
                sound |= !qstrcmp(type->u.string, "audio");
        if (sound != m_hasSound) {
            m_hasSound = sound;
            emit soundTrackChanged();
        }
        return true;
    }
    if (!qstrcmp(p->name, "video-out-params")) {
        const auto number = [&](const char *name) {
            const auto *n = data ? field(*data, name) : nullptr;
            return n && n->format == MPV_FORMAT_INT64 ? int(n->u.int64) : 0;
        };
        m_raw = {number("w"), number("h")};
        m_shown = {number("dw"), number("dh")};
        if (m_mode == Mode::File && number("rotate") % 180) // a stream has none, and may still show ours from before
            m_shown.transpose();
        if (m_picture)
            shape();
        return true;
    }
    return false;
}

void MpvWidget::shape()
{
    if (m_raw.isEmpty() || m_shown.isEmpty()) // it will be told
        return;
    // Files say themselves how to turn them; these streams don't.
    const bool sideways = m_mode != Mode::File && arrivesSideways(m_raw.width(), m_raw.height());
    if (sideways != m_sideways) {
        m_sideways = sideways;
        int64_t turn = sideways ? 270 : 0;
        mpv_set_property_async(m_mpv, 0, "video-rotate", MPV_FORMAT_INT64, &turn);
    }
    const QSize size = sideways ? m_raw.transposed() : m_shown;
    if (m_videoSize == size)
        return;
    m_videoSize = size;
    applyZoom();
    emit videoSizeChanged();
}

void MpvWidget::handleEvents()
{
    for (;;) {
        const mpv_event *e = mpv_wait_event(m_mpv, 0);
        if (e->event_id == MPV_EVENT_NONE)
            return;
        if (e->event_id == MPV_EVENT_LOG_MESSAGE) {
            const auto *l = static_cast<const mpv_event_log_message *>(e->data);
            logbook::add(QStringLiteral("player"), QStringLiteral("%1: %2").arg(QString::fromUtf8(l->prefix), QString::fromUtf8(l->text)));
            continue;
        }
        if (e->event_id == MPV_EVENT_COMMAND_REPLY) {
            if (!e->reply_userdata || e->reply_userdata != m_serial || e->error < 0)
                continue;
            const mpv_node &r = static_cast<const mpv_event_command *>(e->data)->result;
            for (int i = 0; r.format == MPV_FORMAT_NODE_MAP && i < r.u.list->num; ++i)
                if (!qstrcmp(r.u.list->keys[i], "playlist_entry_id"))
                    m_wanted = r.u.list->values[i].u.int64;
            continue;
        }
        if (e->event_id == MPV_EVENT_START_FILE) {
            m_current = static_cast<const mpv_event_start_file *>(e->data)->playlist_entry_id;
            continue;
        }
        if (e->event_id == MPV_EVENT_PROPERTY_CHANGE && learn(static_cast<const mpv_event_property *>(e->data)))
            continue;
        if (m_wanted < 0 || m_current != m_wanted)
            continue;
        if (e->event_id == MPV_EVENT_PLAYBACK_RESTART) {
            m_picture = true;
            m_seeking = m_over = false;
            shape();
            setMessage({});
            emit started();
        } else if (e->event_id == MPV_EVENT_END_FILE) {
            const auto *f = static_cast<const mpv_event_end_file *>(e->data);
            if (f->reason == MPV_END_FILE_REASON_ERROR) {
                m_picture = false;
                emit ended(QString::fromUtf8(mpv_error_string(f->error)));
            } else if (f->reason == MPV_END_FILE_REASON_EOF) {
                emit ended({});
            }
        } else if (e->event_id == MPV_EVENT_PROPERTY_CHANGE) {
            const auto *p = static_cast<const mpv_event_property *>(e->data);
            if (p->format == MPV_FORMAT_DOUBLE) {
                m_position = *static_cast<double *>(p->data);
                if (m_live && m_picture) // only while pictures come in, so the clock stops when they do
                    setTime(QDateTime::currentDateTime());
                emit positionChanged(m_position);
            } else if (p->format == MPV_FORMAT_FLAG) {
                m_over = *static_cast<int *>(p->data);
                if (m_over)
                    emit ended({});
            }
        }
        update();
    }
}

void MpvWidget::initializeGL()
{
    if (m_render) { // Qt made a new context, e.g. after the widget moved
        mpv_render_context_free(m_render);
        m_render = nullptr;
    }
    // Without a graphics chip, Mesa paints with the processor. Its compute shaders leave holes in enlarged
    // pictures there, and the plain way is faster anyway.
    const QByteArray chip(reinterpret_cast<const char *>(context()->functions()->glGetString(GL_RENDERER)));
    if (chip.contains("llvmpipe") || chip.contains("softpipe"))
        mpv_set_property_string(m_mpv, "gpu-dumb-mode", "yes");
    mpv_opengl_init_params gl{&MpvCallbacks::glAddress, nullptr};
    void *wayland = nullptr, *x11 = nullptr;
#if QT_CONFIG(wayland)
    if (auto *n = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>())
        wayland = n->display();
#endif
#if QT_CONFIG(xcb)
    if (auto *n = qGuiApp->nativeInterface<QNativeInterface::QX11Application>())
        x11 = n->display();
#endif
    mpv_render_param params[5] = {{MPV_RENDER_PARAM_API_TYPE, const_cast<char *>(MPV_RENDER_API_TYPE_OPENGL)},
                                  {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &gl}};
    int n = 2;
    if (wayland) // lets the graphics card hand decoded pictures straight to the screen
        params[n++] = {MPV_RENDER_PARAM_WL_DISPLAY, wayland};
    if (x11)
        params[n++] = {MPV_RENDER_PARAM_X11_DISPLAY, x11};
    if (mpv_render_context_create(&m_render, m_mpv, params) < 0) {
        m_render = nullptr;
        setMessage(tr("Can't display video. Check for updates to your graphics driver"));
        return;
    }
    mpv_render_context_set_update_callback(m_render, &MpvCallbacks::redraw, this);
    if (!m_early.isEmpty())
        load(std::exchange(m_early, {}));
}

void MpvWidget::nextPicture()
{
    const QWindow *w = window()->windowHandle();
    if (!m_render || (isVisible() && w && w->isExposed() && !window()->isMinimized())) {
        update();
        return;
    }
    // Nothing is painted while the window is out of sight. The player would wait for that with every picture, and
    // whoever only listens would hear the sound break up. So it is told that this one is done.
    int skip = 1, wait = 0;
    mpv_render_param params[] = {{MPV_RENDER_PARAM_SKIP_RENDERING, &skip}, {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &wait}, {MPV_RENDER_PARAM_INVALID, nullptr}};
    makeCurrent();
    mpv_render_context_render(m_render, params);
    doneCurrent();
}

void MpvWidget::paintGL()
{
    const qreal dpr = devicePixelRatioF();
    if (m_render) {
        mpv_opengl_fbo fbo{int(defaultFramebufferObject()), int(width() * dpr), int(height() * dpr), 0};
        int flip = 1, wait = 0;
        mpv_render_param params[] = {{MPV_RENDER_PARAM_OPENGL_FBO, &fbo}, {MPV_RENDER_PARAM_FLIP_Y, &flip},
                                     {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &wait}, {MPV_RENDER_PARAM_INVALID, nullptr}};
        mpv_render_context_render(m_render, params);
    }
}
