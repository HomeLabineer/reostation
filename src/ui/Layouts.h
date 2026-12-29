// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Where each camera goes on the live page. Plain arithmetic, no widgets.
#pragma once
#include <QHash>
#include <QList>
#include <QRect>
#include <QRectF>
#include <QString>

struct Placement {
    int channel = 0;
    QRectF rect; // fractions of the page, 0..1
    bool operator==(const Placement &) const = default;
};

struct Layout {
    QString name;
    QList<Placement> tiles;
    double shape = 0; // width / height of the page it was made on; 0 fills any page
    QList<QList<Placement>> more = {}; // further pages; most layouts have none
    QList<QList<Placement>> pages() const { return QList<QList<Placement>>{tiles} + more; }
};

namespace layouts {

// Where a camera's label sits, as a share of the room it has: 0,0 top left, 1,1 bottom right.
// So it stays in its corner whatever size the picture has.
QRect labelRect(const QSize &picture, const QSize &label, const QPointF &place);
QPointF labelPlace(const QSize &picture, const QSize &label, const QPointF &topLeft);

enum class Preset { Fitted, Grid, OneLarge, TwoLarge };
QString key(Preset p);

// Several pages with so many cameras each; 0 if the key means something else.
QString pagesKey(int perPage);
int perPage(const QString &key);
QList<QList<int>> chunks(const QList<int> &channels, int perPage);

// Presets follow the shape of each camera and of the window. The first channels get the large places.
QList<Placement> arrange(Preset p, const QList<int> &channels, const QHash<int, double> &shapes, const QSizeF &area);

// The same cameras once more, arranged for a page of another shape: in the order they had, and one or two that stood out still do.
QList<Placement> refit(const QList<Placement> &tiles, const QHash<int, double> &shapes, const QSizeF &area);

// Puts a camera into the largest place; whoever had it takes the camera's own, if it has one.
QList<Placement> enlarge(QList<Placement> tiles, int channel);

// What the live page remembers between runs.
struct State {
    QString current = QStringLiteral("fitted"); // a preset's key, or "custom:NAME"
    QList<int> order;
    int group = 0; // only its cameras in the ready-made layouts; 0 for all. See CameraGroup
    bool follow = false, followMotion = true; // the largest place goes to the camera that sees something; see Follow
    int turn = 0; // seconds until the next page comes by itself; 0 for never
    bool singleClear = true; // full quality when one camera fills the page; layouts are always light
    bool timeline = false; // the last hours under a single camera
    QHash<int, double> shapes;
    QHash<int, QRectF> zooms; // the part of the picture a camera opens with; missing is all of it
    QHash<int, QPointF> labels; // by camera, the same in every layout; missing is top left
    QList<Layout> custom;

    const Layout *find(const QString &name) const;
    void put(const Layout &l);
    static State load(const QString &path);
    bool save(const QString &path) const;
};

} // namespace layouts
