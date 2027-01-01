// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// A video surface drawn by libmpv into Qt's own OpenGL context.
#pragma once
#include "Boxes.h"
#include "ByteQueue.h"
#include <QDateTime>
#include <QHash>
#include <QMutex>
#include <QOpenGLWidget>
#include <array>
#include <memory>
#include <vector>

struct mpv_handle;
struct mpv_event_property;
struct mpv_render_context;

class MpvWidget : public QOpenGLWidget
{
    Q_OBJECT
public:
    enum class Mode { Live, Recording, File };
    explicit MpvWidget(Mode mode, QWidget *parent = nullptr);
    ~MpvWidget() override;

    void playUrl(const QString &url);
    void playQueue(std::shared_ptr<ByteQueue> queue);
    void stop();
    void setPaused(bool on);
    void seek(double seconds); // files only: to the exact picture
    bool seeking() const { return m_seeking; }
    bool isPaused() const { return m_paused; }
    void setSpeed(double s);
    void setMuted(bool on);
    double volume() const; // percent
    bool audible() const; // a sound track is playing and not muted
    static void *glFunction(const char *name); // what the player draws with
    static inline bool silent = false; // for tests: play sound without a speaker
    bool saveSnapshot(const QString &path);
    double position() const { return m_position; }
    bool hasPicture() const { return m_picture; }
    bool running() const { return m_picture && !m_paused && !m_over; }

    void setAudioTrack(bool on); // live streams only fetch sound while it is wanted
    bool hasSoundTrack() const { return m_hasSound; }
    QSize videoSize() const { return m_videoSize; }
    double zoom() const { return m_zoom; }
    void zoomAt(const QPointF &at, double factor);
    void panBy(const QPointF &delta);
    void resetZoom();
    void setZoomable(bool on);
    QRectF visiblePart() const; // of the picture, in fractions; right when the widget has its shape
    QRectF partAround() const; // the same around its middle, so it comes back in a widget of any shape
    void setVisiblePart(const QRectF &r);
    // Where a point of the picture (0..1 each way) currently appears in the widget.
    QPointF pictureToWidget(const QPointF &p) const;

    void setTitle(const QString &t, int channel);
    static inline QHash<int, QPointF> titlePlaces; // see layouts::labelRect; call update() like for titles
    static inline bool titles = true; // call update() on what is on screen after a change
    static inline bool clock = false; // the same, for the date and time
    // When the picture was taken. Live pictures know that themselves.
    void setTime(const QDateTime &t);
    // What fits: name, date and time; at least the time without its date.
    static QString labelText(const QString &name, const QDateTime &t, const QFontMetrics &fm, int width);
    QString label() const; // as on screen now; empty if there is none
    bool titleShown() const; // always while there is a message, or nobody knows which camera it is about
    void setBoxes(const QList<Box> &b);
    int boxCount() const;
    void setMessage(const QString &t);
    QString message() const;
    void setCovered(bool on); // hides the picture behind the message
    QString hwdec() const;

signals:
    void positionChanged(double seconds);
    void started();
    void ended(const QString &error); // empty when the video simply finished
    void doubleClicked();
    void clicked();
    void videoSizeChanged();
    void soundTrackChanged(); // there is one now, or none any more
    void zoomed(bool done); // by hand; done when the mouse or the fingers let go

protected:
    void initializeGL() override;
    void paintGL() override;
    void resizeEvent(QResizeEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override { emit doubleClicked(); }
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;

private:
    friend struct MpvCallbacks;
    friend class Pinches;
    void handleEvents();
    bool learn(const mpv_event_property *p);
    void shape();
    void nextPicture();
    void applyVolume();
    QSizeF shownSize() const;
    void applyZoom();
    void command(const QByteArrayList &args, quint64 id = 0);
    void load(const QByteArray &url);

    mpv_handle *m_mpv = nullptr;
    mpv_render_context *m_render = nullptr;
    QMutex m_queueMutex;
    std::shared_ptr<ByteQueue> m_queue;
    std::vector<std::shared_ptr<void>> m_opened; // what mpv holds on to, see Cookie
    QByteArray m_queueUrl, m_early; // asked for before there was a surface to draw on
    int m_queueCount = 0;
    QWidget *m_overlay;
    // Events from a video that was replaced meanwhile are ignored.
    quint64 m_serial = 0;
    qint64 m_wanted = -1, m_current = -1;
    double m_position = 0;
    QDateTime m_time;
    bool m_live = false, m_sideways = false;
    Mode m_mode;
    QSize m_videoSize;
    QSize m_raw, m_shown; // as it comes, and as the player shows it
    std::array<double, 3> m_told{}; // zoom and place the player knows
    bool m_hasSound = false;
    double m_zoom = 1, m_little = 1; // little: small steps of a touchpad, until there is enough to see
    QPointF m_pan; // of the picture's centre from the widget's, in pixels
    QPointF m_pressed, m_last;
    QPointF m_aimAt, m_aim; // where the wheel is zooming, and the spot of the picture there
    bool m_zoomable = true, m_down = false, m_dragging = false;
    bool m_paused = false, m_picture = false, m_seeking = false, m_over = false;
};
