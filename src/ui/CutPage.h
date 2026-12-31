// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Cutting: trim, leave parts out and switch cameras, on a local copy of the footage in Clear.
#pragma once
#include "CutLanes.h"
#include "Movie.h"
#include "Recordings.h"
#include <QElapsedTimer>
#include <atomic>
#include <memory>
#include <optional>

class MpvWidget;
class QLabel;
class QPushButton;
class QTimer;
class QToolButton;

class CutPage : public QWidget
{
    Q_OBJECT
public:
    explicit CutPage(QWidget *parent = nullptr);
    ~CutPage() override;
    static inline QString root; // where footage is kept; for tests
    static constexpr int MaxMinutes = 30;

    // Forgets the cut before it. Returns a problem, or nothing.
    QString open(const QList<Camera> &cams, const QDateTime &from, const QDateTime &to);
    bool restore(); // the last cut, from disk
    static bool hasSaved();
    struct Saved {
        QDateTime touched, from; // last changed; when the video begins
        QStringList cameras;
        qint64 bytes = 0;
        bool fresh() const { return touched.secsTo(QDateTime::currentDateTime()) < 24 * 3600; } // else nobody expects it any more
    };
    static std::optional<Saved> saved(); // the last cut, as it is on disk
    static void touch(); // it is being worked on again
    static void discard(); // deletes it
    void putAway(); // stays on disk
    static inline int restMs = 600'000; // so long after it was left, the players go; for tests
    bool isOpen() const { return !m_panes.isEmpty(); }
    bool ready() const { return m_ready; }
    bool changed() const { return m_edit.changed() || m_restored; }
    void leave();

    Edit &edit() { return m_edit; }
    void applied(); // after a change to edit()
    void seek(qint64 t);
    void setPlaying(bool on);
    bool isPlaying() const { return m_rate > 0; }
    qint64 playhead() const { return m_playhead; }
    CutLanes *lanes() const { return m_lanes; }
    MpvWidget *video(int channel) const;
    bool stripsReady() const;
    int showing() const; // the camera on screen, or Edit::All
    QList<Footage> footage() const;
    movie::Plan plan() const;

signals:
    void saveRequested(bool asMovie);
    void message(const QString &text);
    void openChanged();

protected:
    void keyPressEvent(QKeyEvent *) override;
    bool eventFilter(QObject *o, QEvent *e) override;
    void showEvent(QShowEvent *) override;

private:
    struct Pane {
        Footage footage;
        MpvWidget *view = nullptr;
        QList<std::pair<qint64, QImage>> strip;
        QString problem;
        double progress = 0;
        bool done = false, loaded = false, gap = false, striped = false;
    };
    void close();
    void fetch();
    void addPane(const Footage &f);
    void load(Pane *p);
    void makeStrip(Pane *p);
    void allFetched();
    void updateLanes();
    void updateText();
    void arrange();
    void tick();
    bool store(); // false if there is something to store and it couldn't be written
    void setRate(int rate);
    void split();
    void removePiece();
    void toggleZoom();
    void fitBar();
    int zoomPiece() const; // the part on screen, if it shows a single camera; or -1
    QList<QRectF> places() const;
    double frameMs() const;
    Pane *find(int channel) const;

    QList<Camera> m_cams;
    QString m_dir;
    Edit m_edit;
    QList<Pane *> m_panes;
    std::shared_ptr<std::atomic<bool>> m_cancel;
    quint64 m_generation = 0;
    bool m_ready = false, m_restored = false, m_waiting = false;
    int m_rate = 0, m_selected = 0;
    qint64 m_playhead = 0;
    QElapsedTimer m_since, m_step;
    QTimer *m_tick, *m_storeLater, *m_rest;
    // What isn't on disk, of the cut that was put away because nobody was working on it.
    struct Aside {
        QString dir;
        QJsonObject edited;
        Edit edit;
        qint64 playhead;
        bool restored;
    };
    std::optional<Aside> m_aside;
    QWidget *m_stage;
    CutLanes *m_lanes;
    QLabel *m_clock, *m_length;
    QToolButton *m_play, *m_undo, *m_redo;
    QTimer *m_zoomDone;
    QWidget *m_bar;
    bool m_brief = false; // no room for words
    QPushButton *m_zoom;
    QPushButton *m_split, *m_remove, *m_originals, *m_movie;
};
