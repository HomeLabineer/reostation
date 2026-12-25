// Where each camera goes on the live page. Plain arithmetic, no widgets.
#pragma once
#include <QHash>
#include <QList>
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
};

namespace layouts {

enum class Preset { Fitted, Grid, OneLarge, TwoLarge };
QString key(Preset p);

// Presets follow the shape of each camera and of the window. The first channels get the large places.
QList<Placement> arrange(Preset p, const QList<int> &channels, const QHash<int, double> &shapes, const QSizeF &area);

// What the live page remembers between runs.
struct State {
    QString current = QStringLiteral("fitted"); // a preset's key, or "custom:NAME"
    QList<int> order;
    bool singleClear = true; // full quality when one camera fills the page; layouts are always light
    QHash<int, double> shapes;
    QList<Layout> custom;

    const Layout *find(const QString &name) const;
    void put(const Layout &l);
    static State load(const QString &path);
    bool save(const QString &path) const;
};

} // namespace layouts
