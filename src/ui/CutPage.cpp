// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "CutPage.h"
#include "Async.h"
#include "Devices.h"
#include "Layouts.h"
#include "MpvWidget.h"
#include "Theme.h"

#include <QBoxLayout>
#include <QDir>
#include <QEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollArea>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QThread>
#include <QTimer>
#include <QToolButton>
#include <algorithm>
#include <cmath>

static QString folder()
{
    if (CutPage::root.isEmpty())
        CutPage::root = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/cut");
    return CutPage::root;
}
static QString lengthText(qint64 ms)
{
    const qint64 tenths = (ms + 50) / 100;
    return QStringLiteral("%1:%2.%3").arg(tenths / 600).arg(tenths / 10 % 60, 2, 10, QLatin1Char('0')).arg(tenths % 10);
}

CutPage::CutPage(QWidget *parent) : QWidget(parent), m_cancel(std::make_shared<std::atomic<bool>>(false))
{
    setFocusPolicy(Qt::StrongFocus);
    m_stage = new QWidget;
    m_stage->setMinimumSize(320, 180);
    m_stage->installEventFilter(this);
    m_lanes = new CutLanes;
    connect(m_lanes, &CutLanes::scrubbed, this, [this](qint64 t) { setRate(0); seek(t); setFocus(); });
    connect(m_lanes, &CutLanes::clicked, this, [this](int piece, int channel, qint64 t) {
        setFocus();
        m_selected = piece;
        // One click chooses the part and the camera for it.
        if (piece >= 0 && m_panes.size() > 1 && m_edit.show(piece, channel))
            applied();
        seek(t);
    });
    connect(m_lanes, &CutLanes::unfold, this, [this](int piece) {
        if (m_edit.setRemoved(piece, false))
            applied();
    });
    connect(m_lanes, &CutLanes::edgeMoved, this, [this](int edge, qint64 t, bool last) {
        setRate(0);
        m_edit.moveEdge(edge, t, last);
        const auto &p = m_edit.pieces();
        const qint64 at = edge < p.size() ? p[edge].from : p.last().to;
        // Show the last picture that stays, or the first.
        seek(edge > 0 && !p[edge - 1].removed && (edge == p.size() || p[edge].removed) ? at - qint64(frameMs()) : at);
        applied();
    });
    connect(m_lanes, &CutLanes::soundToggled, this, [this](int ch) {
        if (m_edit.setMuted(ch, !m_edit.isMuted(ch)))
            applied();
    });

    const auto button = [this](const QString &icon, const QString &tip, auto fn) {
        auto *b = new QToolButton;
        b->setIcon(theme::icon(icon));
        b->setIconSize({20, 20});
        b->setToolTip(tip);
        b->setAccessibleName(tip);
        b->setFocusPolicy(Qt::TabFocus);
        connect(b, &QToolButton::clicked, this, fn);
        return b;
    };
    const auto text = [this](const QString &label, const QString &icon, const QString &tip, auto fn) {
        auto *b = new QPushButton(label);
        b->setIcon(theme::icon(icon));
        b->setToolTip(tip);
        b->setFocusPolicy(Qt::TabFocus);
        connect(b, &QPushButton::clicked, this, fn);
        return b;
    };
    m_bar = new QWidget;
    m_bar->setMinimumWidth(1); // it leaves words out instead
    m_bar->installEventFilter(this);
    auto *bar = new QHBoxLayout(m_bar);
    bar->setContentsMargins(0, 0, 0, 0);
    bar->setSpacing(4);
    bar->addWidget(button(QStringLiteral("previous"), tr("Previous frame (,)"), [this] { setRate(0); seek(m_playhead - qint64(std::ceil(frameMs()))); }));
    m_play = button(QStringLiteral("play"), tr("Play or pause (Space)"), [this] { setPlaying(!isPlaying()); });
    m_play->setProperty("round", true);
    bar->addWidget(m_play);
    bar->addWidget(button(QStringLiteral("next"), tr("Next frame (.)"), [this] { setRate(0); seek(m_playhead + qint64(std::ceil(frameMs()))); }));
    m_clock = new QLabel;
    m_clock->setObjectName(QStringLiteral("title"));
    QFont tabular = m_clock->font();
    tabular.setFeature("tnum", 1);
    m_clock->setFont(tabular);
    bar->addSpacing(8);
    bar->addWidget(m_clock);
    bar->addSpacing(16);
    // Their words can go, so they need names of their own.
    m_split = text(tr("Split"), QStringLiteral("split"), tr("Split at the white line (S)"), [this] { split(); });
    m_remove = text(tr("Remove"), QStringLiteral("trash"), tr("Remove the selected part (Delete)"), [this] { removePiece(); });
    bar->addWidget(m_split);
    bar->addWidget(m_remove);
    m_zoom = text(tr("Zoom"), QStringLiteral("zoom"), tr("Scroll to zoom, drag to reposition (Z). To zoom only part of the video, split it first"), [this] { toggleZoom(); });
    m_zoom->setCheckable(true);
    m_split->setAccessibleName(tr("Split"));
    m_remove->setAccessibleName(tr("Remove"));
    m_zoom->setAccessibleName(tr("Zoom"));
    m_zoom->setObjectName(QStringLiteral("cutZoom"));
    bar->addWidget(m_zoom);
    m_undo = button(QStringLiteral("undo"), tr("Undo (Ctrl+Z)"), [this] { m_edit.undo(); applied(); });
    m_redo = button(QStringLiteral("redo"), tr("Redo (Ctrl+Shift+Z)"), [this] { m_edit.redo(); applied(); });
    bar->addWidget(m_undo);
    bar->addWidget(m_redo);
    bar->addStretch();
    m_length = new QLabel;
    m_length->setObjectName(QStringLiteral("muted"));
    m_length->setFont(tabular);
    bar->addWidget(m_length);
    bar->addSpacing(8);
    m_originals = text(tr("Save originals"), QStringLiteral("save"), tr("Save each part you kept as a separate file for each camera, exactly as recorded"), [this] { emit saveRequested(false); });
    m_movie = text(tr("Save as one video"), QStringLiteral("save"), tr("Combine your edits into one video, cut to the exact frame"), [this] { emit saveRequested(true); });
    m_movie->setProperty("primary", true);
    m_movie->setIcon(theme::icon(QStringLiteral("save"), QColor(0x231500)));
    bar->addWidget(m_originals);
    bar->addWidget(m_movie);

    auto *card = new QFrame;
    card->setObjectName(QStringLiteral("card"));
    auto *cardBox = new QVBoxLayout(card);
    cardBox->setContentsMargins(10, 8, 6, 6);
    auto *scroll = new QScrollArea;
    scroll->setWidget(m_lanes);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setFocusPolicy(Qt::NoFocus);
    scroll->viewport()->setAutoFillBackground(false);
    m_lanes->setAutoFillBackground(false);
    cardBox->addWidget(scroll);
    m_lanes->installEventFilter(this);
    card->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    scroll->setProperty("lanes", true);

    auto *box = new QVBoxLayout(this);
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(10);
    box->addWidget(m_stage, 1);
    box->addWidget(m_bar);
    box->addWidget(card);

    m_tick = new QTimer(this);
    m_tick->setInterval(33);
    m_tick->setTimerType(Qt::PreciseTimer);
    connect(m_tick, &QTimer::timeout, this, &CutPage::tick);
    m_zoomDone = new QTimer(this); // turning the wheel is many small steps, but one to undo
    m_zoomDone->setSingleShot(true);
    m_zoomDone->setInterval(700);
    connect(m_zoomDone, &QTimer::timeout, this, [this] {
        m_edit.settle();
        updateText();
    });
    m_storeLater = new QTimer(this);
    m_storeLater->setSingleShot(true);
    m_storeLater->setInterval(400);
    connect(m_storeLater, &QTimer::timeout, this, &CutPage::store);
    m_rest = new QTimer(this); // several players in Clear take hundreds of megabytes
    m_rest->setSingleShot(true);
    connect(m_rest, &QTimer::timeout, this, [this] {
        if (isVisible() || !m_ready)
            return;
        m_storeLater->stop();
        if (!store()) { // then it is only here
            m_rest->start(restMs);
            return;
        }
        Aside a{m_dir, m_edit.toJson(), m_edit, m_playhead, m_restored};
        putAway();
        m_aside = std::move(a);
    });
    updateText();
}

CutPage::~CutPage()
{
    *m_cancel = true;
    if (m_storeLater->isActive())
        store();
    qDeleteAll(m_panes);
}

CutPage::Pane *CutPage::find(int channel) const
{
    for (Pane *p : m_panes)
        if (p->footage.channel == channel)
            return p;
    return nullptr;
}

MpvWidget *CutPage::video(int channel) const
{
    const Pane *p = find(channel);
    return p ? p->view : nullptr;
}

void CutPage::close()
{
    ++m_generation;
    *m_cancel = true;
    m_cancel = std::make_shared<std::atomic<bool>>(false);
    m_storeLater->stop();
    setRate(0);
    for (Pane *p : m_panes) {
        delete p->view;
        delete p;
    }
    m_panes.clear();
    m_ready = m_restored = m_waiting = false;
    m_selected = 0;
    m_edit = {};
}

QString CutPage::open(const QList<Camera> &cams, const QDateTime &from, const QDateTime &to)
{
    const qint64 secs = from.secsTo(to);
    if (secs < 1 || cams.isEmpty())
        return tr("Select at least one second of video.");
    if (secs > MaxMinutes * 60)
        return tr("You can cut up to %1 minutes at a time. Shift+drag on the timeline to select a shorter range.").arg(MaxMinutes);
    const QString base = folder();
    QDir().mkpath(base);
    // Clear is about 1 MB a second for each camera.
    if (QStorageInfo(base).bytesAvailable() < (secs + 20) * cams.size() * 1'500'000 + 1'000'000'000)
        return tr("There isn't enough free disk space to copy the video. Free up space or select a shorter range.");
    close();
    m_rest->stop();
    m_aside.reset();
    // The folder holds nothing but the last cut. That one stays until this one has its footage.
    const auto old = QDir(base).entryList({QStringLiteral("cut-*")}, QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &d : old)
        if (!QFile::exists(base + u'/' + d + QStringLiteral("/cut.json")))
            QDir(base + u'/' + d).removeRecursively();
    m_dir = base + QStringLiteral("/cut-%1").arg(QDateTime::currentMSecsSinceEpoch());
    if (!QDir().mkpath(m_dir))
        return tr("Couldn't create the folder %1. Check your free disk space and folder permissions.").arg(m_dir);
    m_cams = cams;
    // A little more on both sides, to be able to lengthen it.
    const qint64 a = from.toMSecsSinceEpoch(), b = to.toMSecsSinceEpoch(), now = QDateTime::currentMSecsSinceEpoch();
    m_edit = Edit({a - 10000, std::max(b, std::min(b + 10000, now - 5000))}, {a, b}, cams.size() > 1 ? int(Edit::All) : cams.first().channel);
    m_playhead = a;
    for (const Camera &c : cams) {
        Footage f;
        f.channel = c.channel;
        f.name = c.name;
        f.path = m_dir + QStringLiteral("/%1.mp4").arg(c.channel);
        addPane(f);
    }
    applied();
    arrange();
    fetch();
    emit openChanged();
    return {};
}

void CutPage::addPane(const Footage &f)
{
    auto *p = new Pane;
    p->footage = f;
    p->view = new MpvWidget(MpvWidget::Mode::File, m_stage);
    p->view->setMinimumSize(0, 0); // small tiles must keep to their place
    p->view->setTitle(m_panes.isEmpty() ? QString() : f.name, f.channel);
    p->view->setMessage(tr("Loading the video in Clear…"));
    p->view->setCovered(true);
    m_panes << p;
    if (m_panes.size() == 2)
        m_panes.first()->view->setTitle(m_panes.first()->footage.name, m_panes.first()->footage.channel);
    connect(p->view, &MpvWidget::clicked, this, [this] { setFocus(); setPlaying(!isPlaying()); });
    connect(p->view, &MpvWidget::zoomed, this, [this, p](bool done) {
        const int i = zoomPiece();
        if (i < 0 || m_edit.pieces()[i].channel != p->footage.channel)
            return;
        m_edit.setView(i, p->view->visiblePart(), done);
        done ? m_zoomDone->stop() : m_zoomDone->start();
        m_selected = i;
        applied();
    });
    connect(p->view, &MpvWidget::started, this, [this, p] {
        if (p->loaded)
            return;
        p->loaded = true;
        if (const auto us = p->footage.find(m_playhead))
            p->view->seek(double(*us) / 1e6);
    });
    connect(p->view, &MpvWidget::ended, this, [p](const QString &error) {
        if (!error.isEmpty())
            p->view->setMessage(error);
    });
    p->view->show();
}

// One camera after the other: the recorder has better things to do.
void CutPage::fetch()
{
    const auto cancel = m_cancel;
    const auto cams = m_cams;
    const auto range = m_edit.footage();
    const QString dir = m_dir;
    const quint64 generation = m_generation;
    QPointer<CutPage> self(this);
    const auto tell = [self, generation](auto fn) {
        QMetaObject::invokeMethod(QCoreApplication::instance(), [=] {
            if (self && self->m_generation == generation)
                fn(self.data());
        }, Qt::QueuedConnection);
    };
    const QDateTime from = QDateTime::fromMSecsSinceEpoch(range.from), to = QDateTime::fromMSecsSinceEpoch(range.to);
    runAsync(this, [=] {
        for (int i = 0; i < cams.size() && !*cancel; ++i) {
            Footage f;
            f.channel = cams[i].channel;
            f.name = cams[i].name;
            f.path = dir + QStringLiteral("/%1.mp4").arg(f.channel);
            QString problem;
            for (int attempt = 1; !*cancel; ++attempt) {
                problem.clear();
                try {
                    int last = -1;
                    const auto clip = recordings::save(devices::of(cams[i].channel).ep, cams[i], from, to, true, f.path, [&](double p) {
                        if (const int v = int(p * 100); v != last) {
                            last = v;
                            tell([ch = f.channel, p](CutPage *page) {
                                if (Pane *q = page->find(ch))
                                    q->progress = p;
                                page->updateLanes();
                            });
                        }
                        return !cancel->load();
                    });
                    f.seconds = clip.seconds;
                    f.clock = clip.clock;
                    if (f.clock.stretches().isEmpty())
                        f.clock.add(0, range.from);
                    VideoSource v(f.path);
                    f.size = v.size();
                    f.fps = v.fps();
                    f.sound = v.hasSound();
                    break;
                } catch (const bc::Busy &e) { // also when there is no footage, so not for long
                    problem = QString::fromUtf8(e.what());
                    if (attempt == 3)
                        break;
                    for (int k = 0; k < 10 * attempt && !*cancel; ++k)
                        QThread::msleep(100);
                } catch (const std::exception &e) {
                    problem = QString::fromUtf8(e.what());
                    break;
                }
            }
            tell([f, problem](CutPage *page) {
                Pane *p = page->find(f.channel);
                if (!p)
                    return;
                p->done = true;
                p->problem = problem;
                if (problem.isEmpty()) {
                    p->footage = f;
                    page->load(p);
                } else {
                    p->footage.path.clear();
                    p->view->setMessage(tr("No video: %1").arg(problem));
                }
                page->updateLanes();
            });
        }
        return true;
    }, [this, generation](bool) {
        if (m_generation == generation)
            allFetched();
    }, [](const QString &) {});
}

void CutPage::load(Pane *p)
{
    p->view->setCovered(false);
    p->view->setMessage({});
    p->view->playUrl(p->footage.path);
    makeStrip(p);
    arrange();
}

void CutPage::allFetched()
{
    int usable = 0;
    for (Pane *p : m_panes)
        usable += p->problem.isEmpty();
    if (!usable) {
        emit message(tr("These cameras have no recordings from that time."));
        return;
    }
    m_ready = true;
    store();
    if (QFile::exists(m_dir + QStringLiteral("/cut.json"))) // the one before has been replaced now
        for (const QString &d : QDir(folder()).entryList({QStringLiteral("cut-*")}, QDir::Dirs | QDir::NoDotAndDotDot))
            if (folder() + u'/' + d != m_dir)
                QDir(folder() + u'/' + d).removeRecursively();
    applied();
    seek(m_playhead);
    if (!isVisible()) // nobody waited for it
        m_rest->start(restMs);
}

void CutPage::makeStrip(Pane *p)
{
    const quint64 generation = m_generation;
    const int ch = p->footage.channel;
    const auto cancel = m_cancel;
    const auto range = m_edit.footage();
    runAsync(this, [f = p->footage, cancel, range] {
        QList<std::pair<qint64, QImage>> out;
        VideoSource v(f.path, true);
        const qint64 step = std::max<qint64>(1000, (range.to - range.from) / 90);
        for (qint64 t = range.from + step / 2; t < range.to && !*cancel; t += step) {
            const auto us = f.find(t);
            if (!us)
                continue;
            const auto pic = movie::thumbnail(v, *us, 96);
            if (!pic.rgb.isEmpty())
                out.append({t, QImage(reinterpret_cast<const uchar *>(pic.rgb.constData()), pic.width, pic.height, pic.width * 3, QImage::Format_RGB888).convertToFormat(QImage::Format_RGB32)});
        }
        return out;
    }, [this, generation, ch](const QList<std::pair<qint64, QImage>> &strip) {
        Pane *q = generation == m_generation ? find(ch) : nullptr;
        if (!q)
            return;
        q->strip = strip;
        q->striped = true;
        updateLanes();
    }, [](const QString &) {}); // a lane without pictures works too
}

bool CutPage::stripsReady() const
{
    return std::all_of(m_panes.begin(), m_panes.end(), [](const Pane *p) { return p->striped || !p->problem.isEmpty(); });
}

bool CutPage::store()
{
    if (!m_ready)
        return true;
    QJsonArray all;
    for (const Pane *p : m_panes) {
        const Footage &f = p->footage;
        if (f.path.isEmpty())
            continue;
        QJsonArray clock;
        for (const auto &s : f.clock.stretches())
            clock.append(QJsonArray{s.from, s.low, s.high});
        all.append(QJsonObject{{"channel", f.channel}, {"name", f.name}, {"seconds", f.seconds}, {"width", f.size.width()},
                               {"height", f.size.height()}, {"fps", f.fps}, {"sound", f.sound}, {"clock", clock}});
    }
    QSaveFile out(m_dir + QStringLiteral("/cut.json"));
    if (!out.open(QIODevice::WriteOnly) || out.write(QJsonDocument(QJsonObject{{"footage", all}, {"edit", m_edit.toJson()}}).toJson()) < 0 || !out.commit()) {
        emit message(tr("Couldn't save your cut. %1").arg(out.errorString()));
        return false;
    }
    return true;
}

bool CutPage::hasSaved()
{
    const auto dirs = QDir(folder()).entryInfoList({QStringLiteral("cut-*")}, QDir::Dirs | QDir::NoDotAndDotDot);
    return std::any_of(dirs.begin(), dirs.end(), [](const QFileInfo &d) { return QFileInfo::exists(d.filePath() + QStringLiteral("/cut.json")); });
}

std::optional<CutPage::Saved> CutPage::saved()
{
    const auto dirs = QDir(folder()).entryList({QStringLiteral("cut-*")}, QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::Reversed);
    for (const QString &d : dirs) {
        const QString dir = folder() + u'/' + d;
        QFile in(dir + QStringLiteral("/cut.json"));
        if (!in.open(QIODevice::ReadOnly))
            continue;
        const QJsonObject o = QJsonDocument::fromJson(in.readAll()).object();
        const auto edit = Edit::fromJson(o["edit"].toObject());
        Saved s;
        s.touched = QFileInfo(in).lastModified();
        const auto all = o["footage"].toArray();
        for (const auto &f : all)
            s.cameras << f.toObject()["name"].toString();
        if (!edit || s.cameras.isEmpty())
            continue;
        s.from = QDateTime::fromMSecsSinceEpoch(edit->nextKept(0).value_or(edit->footage().from));
        for (const QFileInfo &f : QDir(dir).entryInfoList(QDir::Files))
            s.bytes += f.size();
        return s;
    }
    return {};
}

void CutPage::touch()
{
    const auto dirs = QDir(folder()).entryList({QStringLiteral("cut-*")}, QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::Reversed);
    for (const QString &d : dirs)
        if (QFile f(folder() + u'/' + d + QStringLiteral("/cut.json")); f.open(QIODevice::ReadWrite | QIODevice::ExistingOnly)) {
            f.setFileTime(QDateTime::currentDateTime(), QFileDevice::FileModificationTime);
            return;
        }
}

void CutPage::discard()
{
    for (const QString &d : QDir(folder()).entryList({QStringLiteral("cut-*")}, QDir::Dirs | QDir::NoDotAndDotDot))
        QDir(folder() + u'/' + d).removeRecursively();
}

void CutPage::putAway()
{
    if (!isOpen())
        return;
    if (m_storeLater->isActive())
        store();
    close();
    emit openChanged();
}

bool CutPage::restore()
{
    const auto dirs = QDir(folder()).entryList({QStringLiteral("cut-*")}, QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::Reversed);
    for (const QString &d : dirs) {
        const QString dir = folder() + u'/' + d;
        QFile in(dir + QStringLiteral("/cut.json"));
        if (!in.open(QIODevice::ReadOnly))
            continue;
        const QJsonObject o = QJsonDocument::fromJson(in.readAll()).object();
        const auto edit = Edit::fromJson(o["edit"].toObject());
        QList<Footage> all;
        const auto saved = o["footage"].toArray();
        for (const auto &v : saved) {
            const QJsonObject q = v.toObject();
            Footage f;
            f.channel = q["channel"].toInt();
            f.name = q["name"].toString();
            f.path = dir + QStringLiteral("/%1.mp4").arg(f.channel);
            f.seconds = q["seconds"].toDouble();
            f.size = {q["width"].toInt(), q["height"].toInt()};
            f.fps = q["fps"].toDouble();
            f.sound = q["sound"].toBool();
            QList<StreamClock::Stretch> s;
            const auto clock = q["clock"].toArray();
            for (const auto &w : clock) {
                const QJsonArray a = w.toArray();
                s.append({a[0].toInteger(), a[1].toInteger(), a[2].toInteger()});
            }
            f.clock.setStretches(s);
            if (QFileInfo::exists(f.path) && !f.size.isEmpty())
                all << f;
        }
        if (!edit || all.isEmpty())
            continue;
        close();
        m_dir = dir;
        m_edit = *edit;
        m_playhead = edit->nextKept(0).value_or(0);
        for (const Footage &f : std::as_const(all)) {
            addPane(f);
            m_panes.last()->done = true;
        }
        m_ready = m_restored = true;
        if (const auto a = std::exchange(m_aside, {}); a && a->dir == dir && a->edited == o["edit"].toObject()) { // as if it had never been away
            m_edit = a->edit;
            m_playhead = a->playhead;
            m_restored = a->restored;
        }
        for (Pane *p : std::as_const(m_panes))
            load(p);
        applied();
        emit openChanged();
        return true;
    }
    return false;
}

QList<Footage> CutPage::footage() const
{
    QList<Footage> out;
    for (const Pane *p : m_panes)
        if (p->done && p->problem.isEmpty())
            out << p->footage;
    return out;
}

QList<QRectF> CutPage::places() const
{
    QList<int> order;
    QHash<int, double> shapes;
    const auto all = footage();
    for (const Footage &f : all) {
        order << f.channel;
        shapes[f.channel] = double(f.size.width()) / std::max(1, f.size.height());
    }
    QList<QRectF> out(all.size(), QRectF(0, 0, 1, 1));
    if (all.size() < 2)
        return out;
    const auto placed = layouts::arrange(layouts::Preset::Fitted, order, shapes, QSizeF(2560, 1440));
    for (const Placement &p : placed)
        if (const auto i = order.indexOf(p.channel); i >= 0)
            out[i] = p.rect;
    return out;
}

movie::Plan CutPage::plan() const
{
    movie::Plan p;
    p.cameras = footage();
    p.places = places();
    p.edit = m_edit;
    p.size = movie::pickSize(p.cameras, m_edit);
    p.fps = movie::pickFps(p.cameras, m_edit);
    return p;
}

int CutPage::showing() const
{
    const auto &all = m_edit.pieces();
    if (all.isEmpty())
        return Edit::All;
    const int i = m_edit.pieceAt(m_playhead);
    return i >= 0 ? all[i].channel : m_playhead < all.first().from ? all.first().channel : all.last().channel;
}

void CutPage::arrange()
{
    const QList<Footage> have = footage();
    const int on = showing();
    const QRectF whole(m_stage->rect());
    QList<QRectF> where = places();
    const QSizeF frame = QSizeF(16, 9).scaled(whole.size(), Qt::KeepAspectRatio);
    const QPointF corner((whole.width() - frame.width()) / 2, (whole.height() - frame.height()) / 2);
    // A single camera is exactly as large as its picture, so what is seen is what gets saved.
    QRect alone = m_stage->rect();
    for (const Footage &f : have)
        if (f.channel == on) {
            const QSizeF s = QSizeF(f.size).scaled(whole.size(), Qt::KeepAspectRatio);
            alone = QRectF((whole.width() - s.width()) / 2, (whole.height() - s.height()) / 2, s.width(), s.height()).toRect();
        }
    const int zoom = zoomPiece();
    // Every picture keeps running; those not wanted lie under the one that is.
    for (Pane *p : std::as_const(m_panes)) {
        qsizetype i = 0;
        while (i < have.size() && have[i].channel != p->footage.channel)
            ++i;
        QRect r = alone;
        const bool usable = i < have.size();
        if (on == Edit::All && usable && have.size() > 1) {
            const QRectF q = where[i];
            r = QRectF(corner.x() + q.x() * frame.width(), corner.y() + q.y() * frame.height(), q.width() * frame.width(), q.height() * frame.height()).toAlignedRect();
        }
        const bool zooms = zoom >= 0 && usable && on == p->footage.channel;
        p->view->setGeometry(r);
        p->view->setZoomable(zooms);
        if (zooms)
            p->view->setVisiblePart(m_edit.pieces()[zoom].view);
        p->view->setVisible(usable || have.isEmpty());
        if (on == p->footage.channel)
            p->view->raise();
    }
}

void CutPage::updateLanes()
{
    QList<CutLanes::Lane> all;
    for (const Pane *p : std::as_const(m_panes)) {
        CutLanes::Lane l;
        l.channel = p->footage.channel;
        l.name = p->footage.name;
        l.progress = p->done ? -1 : p->progress;
        l.usable = p->done && p->problem.isEmpty();
        l.sound = l.usable && p->footage.sound;
        l.note = p->problem.isEmpty() ? QString() : tr("No recording at this time");
        l.strip = p->strip;
        all << l;
    }
    m_lanes->setLanes(all);
    // As tall as its lanes, but the picture keeps the larger part of the page.
    if (auto *scroll = qobject_cast<QScrollArea *>(m_lanes->parentWidget()->parentWidget()))
        scroll->setFixedHeight(std::min(m_lanes->sizeHint().height(), std::max(140, height() * 2 / 5)));
}

void CutPage::updateText()
{
    const bool some = !m_edit.pieces().isEmpty();
    m_clock->setText(some ? QDateTime::fromMSecsSinceEpoch(m_playhead).toString(QStringLiteral("ddd d MMM  HH:mm:ss.z")).left(200) : QString());
    if (some) {
        const QDateTime t = QDateTime::fromMSecsSinceEpoch(m_playhead);
        for (const auto &p : m_panes)
            p->view->setTime(t);
        m_clock->setText(QLocale().toString(t, QStringLiteral("ddd d MMM  HH:mm:ss")) + u'.' + QString::number(t.time().msec() / 100));
    }
    const auto &p = m_edit.pieces();
    m_length->setText(some ? tr("Kept: %1 of %2").arg(lengthText(m_edit.length()), lengthText(p.last().to - p.first().from)) : QString());
    m_play->setIcon(theme::icon(m_rate > 0 ? QStringLiteral("pause") : QStringLiteral("play"), QColor(0x231500)));
    m_undo->setEnabled(m_edit.canUndo());
    m_redo->setEnabled(m_edit.canRedo());
    m_split->setEnabled(m_ready);
    m_zoom->setEnabled(m_ready);
    const int z = zoomPiece();
    const double by = z >= 0 ? p[z].zoom() : 1;
    m_zoom->setChecked(by > 1);
    m_split->setText(m_brief ? QString() : tr("Split"));
    m_remove->setText(m_brief ? QString() : tr("Remove"));
    m_zoom->setText(by > 1 ? tr(m_brief ? "%1×" : "Zoom %1×").arg(by, 0, 'f', 1) : m_brief ? QString() : tr("Zoom"));
    m_play->setEnabled(m_ready);
    int left = 0;
    for (const auto &q : p)
        left += !q.removed;
    m_remove->setEnabled(m_ready && left > 1);
    m_originals->setEnabled(m_ready);
    m_movie->setEnabled(m_ready);
}

void CutPage::applied()
{
    m_selected = std::clamp(m_selected, -1, int(m_edit.pieces().size()) - 1);
    m_lanes->setEdit(&m_edit);
    m_lanes->setSelected(m_selected);
    m_lanes->setPlayhead(m_playhead);
    updateLanes();
    for (Pane *p : std::as_const(m_panes))
        p->view->setMuted(m_edit.isMuted(p->footage.channel));
    arrange();
    updateText();
    if (m_ready)
        m_storeLater->start();
}

double CutPage::frameMs() const
{
    for (const Pane *p : m_panes)
        if ((showing() == Edit::All || showing() == p->footage.channel) && p->footage.fps > 1)
            return 1000 / p->footage.fps;
    return 50;
}

void CutPage::seek(qint64 t)
{
    if (m_edit.pieces().isEmpty())
        return;
    const auto range = m_edit.footage();
    m_playhead = std::clamp(t, range.from, range.to - 1);
    for (Pane *p : std::as_const(m_panes)) {
        if (!p->done || !p->problem.isEmpty())
            continue;
        const auto us = p->footage.find(m_playhead);
        p->gap = !us;
        p->view->setCovered(!us);
        p->view->setMessage(us ? QString() : tr("No recording at this time"));
        if (us && p->loaded)
            p->view->seek(double(*us) / 1e6);
    }
    if (const int i = m_edit.pieceAt(m_playhead); i >= 0 && !m_edit.pieces()[i].removed)
        m_selected = i;
    if (m_rate > 0) { // start again together, once all are there
        for (Pane *p : std::as_const(m_panes))
            p->view->setPaused(true);
        m_waiting = true;
        m_since.start();
    }
    m_lanes->setSelected(m_selected);
    m_lanes->setPlayhead(m_playhead);
    arrange();
    updateText();
}

void CutPage::setPlaying(bool on) { setRate(on ? 1 : 0); }

void CutPage::setRate(int rate)
{
    if (rate == m_rate || (rate && !m_ready))
        return;
    const bool fresh = m_rate <= 0 && rate > 0;
    m_rate = rate;
    m_waiting = false;
    for (Pane *p : std::as_const(m_panes)) {
        p->view->setSpeed(std::max(1, rate));
        if (rate <= 0)
            p->view->setPaused(true);
    }
    if (fresh) { // at the end, begin again
        const auto t = m_edit.nextKept(m_playhead);
        const Edit::Range last = m_edit.kept().last();
        seek(t && *t < last.to - 100 ? *t : *m_edit.nextKept(0));
    }
    m_step.start();
    rate ? m_tick->start() : m_tick->stop();
    updateText();
}

void CutPage::tick()
{
    const qint64 passed = m_step.restart();
    if (m_rate < 0) { // backwards: a series of single pictures
        if (m_since.isValid() && m_since.elapsed() < 200)
            return;
        m_since.start();
        const qint64 t = m_playhead + m_rate * 200;
        if (t <= m_edit.footage().from)
            setRate(0);
        else
            seek(t);
        return;
    }
    if (m_waiting) {
        bool all = true;
        for (const Pane *p : std::as_const(m_panes))
            all = all && (!p->loaded || p->gap || !p->view->seeking());
        if (!all && m_since.elapsed() < 2500)
            return;
        m_waiting = false;
        for (Pane *p : std::as_const(m_panes))
            if (p->loaded && !p->gap)
                p->view->setPaused(false);
        return;
    }
    // The camera on screen sets the time; where it has a hole, any other, or simply the clock.
    const int on = showing();
    const Pane *leader = nullptr;
    for (const Pane *p : std::as_const(m_panes))
        if (p->loaded && !p->gap && (!leader || p->footage.channel == on))
            leader = p;
    qint64 t = m_playhead + passed * m_rate;
    if (leader)
        t = std::max(m_playhead, leader->footage.clock.at(qint64(leader->view->position() * 1e6)).value_or(t));
    const int i = m_edit.pieceAt(t);
    if (i < 0 || m_edit.pieces()[i].removed) {
        if (const auto next = m_edit.nextKept(t)) {
            seek(*next);
        } else {
            setRate(0);
            seek(m_edit.kept().last().to - qint64(frameMs()));
        }
        return;
    }
    const bool other = i != m_edit.pieceAt(m_playhead);
    m_playhead = t;
    if (other) {
        m_selected = i;
        m_lanes->setSelected(i);
        arrange();
    }
    for (Pane *p : std::as_const(m_panes)) {
        if (!p->loaded)
            continue;
        const auto us = p->footage.find(t);
        if (p->gap != !us) {
            p->gap = !us;
            p->view->setCovered(p->gap);
            p->view->setMessage(p->gap ? tr("No recording at this time") : QString());
            if (us)
                p->view->seek(double(*us) / 1e6);
            p->view->setPaused(p->gap);
        } else if (us && p != leader && !p->view->seeking()) {
            const double off = p->view->position() - double(*us) / 1e6;
            if (std::abs(off) > 0.7)
                p->view->seek(double(*us) / 1e6 + 0.15 * m_rate);
            else
                p->view->setSpeed(m_rate * (off > 0.05 ? 0.92 : off < -0.05 ? 1.08 : 1.0));
        }
    }
    m_lanes->setPlayhead(t);
    updateText();
}

void CutPage::split()
{
    if (!m_ready)
        return;
    if (m_edit.split(m_playhead)) {
        m_selected = m_edit.pieceAt(m_playhead);
        applied();
    } else {
        emit message(tr("Move the white line into a part first"));
    }
}

void CutPage::fitBar()
{
    // With words, the zoom button at its widest; the length of the video goes last.
    const auto word = [this](const QString &t) { return fontMetrics().horizontalAdvance(t) + 8; };
    const int words = word(tr("Split")) + word(tr("Remove")) + word(tr("Zoom %1×").arg(8.8)), now = m_brief ? 0 : word(m_split->text()) + word(m_remove->text()) + word(m_zoom->text());
    const int bare = m_bar->layout()->sizeHint().width() - now - (m_length->isHidden() ? 0 : m_length->sizeHint().width());
    const int length = m_length->fontMetrics().horizontalAdvance(tr("Kept: %1 of %2").arg(QStringLiteral("00:00.0"), QStringLiteral("00:00.0"))) + 8;
    const bool brief = bare + length + words > m_bar->width();
    m_length->setVisible(bare + length + (brief ? word(QStringLiteral("8.8×")) : words) <= m_bar->width());
    if (brief != m_brief) {
        m_brief = brief;
        updateText();
    }
}

int CutPage::zoomPiece() const
{
    const int i = m_edit.pieceAt(m_playhead);
    return i >= 0 && m_edit.pieces()[i].channel != Edit::All && !m_edit.pieces()[i].removed ? i : -1;
}

void CutPage::toggleZoom()
{
    const int i = zoomPiece();
    if (i < 0) {
        updateText(); // the button goes back up
        emit message(m_edit.pieceAt(m_playhead) >= 0 && showing() == Edit::All ? tr("You can only zoom one camera at a time. Click a camera's lane to use it for this part.") : tr("Move the white line into a part first"));
        return;
    }
    const bool in = m_edit.pieces()[i].zoom() > 1;
    if (!in)
        emit message(tr("Scroll or pinch on the picture to zoom, then drag it into place"));
    m_edit.setView(i, in ? QRectF(0, 0, 1, 1) : QRectF(0.25, 0.25, 0.5, 0.5));
    applied();
}

void CutPage::removePiece()
{
    if (!m_ready)
        return;
    const int i = m_selected;
    if (i < 0 || m_edit.pieces().value(i).removed || !m_edit.setRemoved(i, true)) {
        emit message(tr("Split the video first, then remove the part you don't want"));
        return;
    }
    applied();
    if (const auto t = m_edit.nextKept(m_playhead))
        seek(*t);
    else
        seek(m_edit.kept().last().to - qint64(frameMs()));
}

void CutPage::leave()
{
    setRate(0);
    if (m_storeLater->isActive()) {
        m_storeLater->stop();
        store();
    }
    // Nothing came for this one: make room for the last one, which is still there.
    if (isOpen() && !m_ready && std::all_of(m_panes.begin(), m_panes.end(), [](const Pane *p) { return p->done && !p->problem.isEmpty(); })) {
        close();
        emit openChanged();
    }
    if (m_ready && !m_rest->isActive()) // it is called again with every other page
        m_rest->start(restMs);
}

void CutPage::showEvent(QShowEvent *e)
{
    m_rest->stop();
    QWidget::showEvent(e);
}

bool CutPage::eventFilter(QObject *o, QEvent *e)
{
    if (o == m_bar && e->type() == QEvent::Resize)
        fitBar();
    if (o == m_stage && e->type() == QEvent::Resize) {
        arrange();
        updateLanes();
    }
    return QWidget::eventFilter(o, e);
}

void CutPage::keyPressEvent(QKeyEvent *e)
{
    if (!m_ready || e->matches(QKeySequence::Undo) || e->matches(QKeySequence::Redo)) {
        if (m_ready) {
            e->matches(QKeySequence::Undo) ? m_edit.undo() : m_edit.redo();
            applied();
        }
        return;
    }
    if (e->modifiers() & (Qt::ControlModifier | Qt::AltModifier)) {
        QWidget::keyPressEvent(e);
        return;
    }
    const auto step = [this](double ms) { setRate(0); seek(m_playhead + qint64(ms)); };
    switch (e->key()) {
    case Qt::Key_Space: setPlaying(!isPlaying()); break;
    case Qt::Key_K: setRate(0); break;
    case Qt::Key_L: setRate(m_rate <= 0 ? 1 : std::min(8, m_rate * 2)); break;
    case Qt::Key_J: setRate(m_rate >= 0 ? -1 : std::max(-8, m_rate * 2)); break;
    case Qt::Key_Comma: step(-std::ceil(frameMs())); break;
    case Qt::Key_Period: step(std::ceil(frameMs())); break;
    case Qt::Key_Left: step(-1000); break;
    case Qt::Key_Right: step(1000); break;
    case Qt::Key_Home: setRate(0); seek(*m_edit.nextKept(0)); break;
    case Qt::Key_End: setRate(0); seek(m_edit.kept().last().to - qint64(frameMs())); break;
    case Qt::Key_I:
        if (m_edit.begin(m_playhead)) { m_selected = 0; applied(); }
        break;
    case Qt::Key_O:
        if (m_edit.end(m_playhead + qint64(frameMs()))) applied();
        break;
    case Qt::Key_S: split(); break;
    case Qt::Key_Z: toggleZoom(); break;
    case Qt::Key_Delete:
    case Qt::Key_Backspace: removePiece(); break;
    default: QWidget::keyPressEvent(e);
    }
}
