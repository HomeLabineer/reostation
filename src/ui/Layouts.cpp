// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Layouts.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <algorithm>
#include <limits>
#include <utility>

namespace layouts {

QString key(Preset p)
{
    switch (p) {
    case Preset::Grid: return QStringLiteral("grid");
    case Preset::OneLarge: return QStringLiteral("one-large");
    case Preset::TwoLarge: return QStringLiteral("two-large");
    default: return QStringLiteral("fitted");
    }
}

QString pagesKey(int n) { return QStringLiteral("pages-%1").arg(n); }
int perPage(const QString &key) { return key.startsWith(u"pages-") ? qMax(0, key.mid(6).toInt()) : 0; }

QList<QList<int>> chunks(const QList<int> &channels, int perPage)
{
    QList<QList<int>> out;
    for (qsizetype i = 0; i < channels.size(); i += qMax(1, perPage))
        out << channels.mid(i, qMax(1, perPage));
    return out;
}

struct Pack {
    QList<QRectF> rects;
    double covered = 0;
};

// Splits a list into rows, in order, so the rows come out equally wide; then scales it all to fit.
static Pack fitRows(const QList<double> &shape, const QRectF &area)
{
    Pack best;
    const int n = int(shape.size());
    if (!n || area.isEmpty())
        return best;
    QList<double> sum{0};
    for (double s : shape)
        sum << sum.last() + s;
    for (int rows = 1; rows <= qMin(n, 12); ++rows) {
        const double mean = sum.last() / rows;
        const double inf = std::numeric_limits<double>::infinity();
        QList<QList<double>> cost(rows + 1, QList<double>(n + 1, inf));
        QList<QList<int>> from(rows + 1, QList<int>(n + 1, 0));
        cost[0][0] = 0;
        for (int r = 1; r <= rows; ++r)
            for (int end = r; end <= n; ++end)
                for (int begin = r - 1; begin < end; ++begin) {
                    const double d = sum[end] - sum[begin] - mean, c = cost[r - 1][begin] + d * d;
                    if (c < cost[r][end]) {
                        cost[r][end] = c;
                        from[r][end] = begin;
                    }
                }
        QList<int> cut{n};
        for (int r = rows; r > 0; --r)
            cut.prepend(from[r][cut.first()]);
        double height = 0;
        for (int r = 0; r < rows; ++r)
            height += area.width() / (sum[cut[r + 1]] - sum[cut[r]]);
        const double scale = qMin(1.0, area.height() / height), width = area.width() * scale;
        Pack p;
        double y = area.y() + (area.height() - height * scale) / 2;
        for (int r = 0; r < rows; ++r) {
            const double h = width / (sum[cut[r + 1]] - sum[cut[r]]);
            double x = area.x() + (area.width() - width) / 2;
            for (int i = cut[r]; i < cut[r + 1]; ++i) {
                p.rects << QRectF(x, y, h * shape[i], h);
                x += h * shape[i];
            }
            y += h;
        }
        p.covered = width * height * scale;
        if (p.covered > best.covered)
            best = p;
    }
    return best;
}

static QRectF bounds(const Pack &p)
{
    QRectF all;
    for (const QRectF &r : p.rects)
        all |= r;
    return all;
}

static Pack large(const QList<double> &shape, int big, const QSizeF &area)
{
    if (shape.size() <= big)
        return fitRows(shape, QRectF({0, 0}, area));
    const auto bigs = shape.first(big), rest = shape.sliced(big);
    Pack best;
    double bestScore = -1;
    for (int pass = 0; pass < 2 && bestScore < 0; ++pass) {
        double tried[] = {-1, -1}; // where the large ones ended last time; often that stays the same
        for (int split = 50; split <= 88; split += 2)
            for (bool side : {true, false}) {
                const double f = split / 100.0, w = area.width(), h = area.height();
                const Pack pa = fitRows(bigs, side ? QRectF(0, 0, w * f, h) : QRectF(0, 0, w, h * f));
                const QRectF a = bounds(pa);
                // The others get their share, or also what the large ones leave of theirs.
                const double share = side ? w * f : h * f, end = side ? a.width() : a.height();
                for (const double from : {share, end}) {
                    if (from == end && qFuzzyCompare(std::exchange(tried[side], end), end))
                        continue;
                    const Pack pb = fitRows(rest, side ? QRectF(from, 0, w - from, h) : QRectF(0, from, w, h - from));
                    double smallestBig = 1e18, largestSmall = 0;
                    for (const auto &r : pa.rects)
                        smallestBig = qMin(smallestBig, r.width() * r.height());
                    for (const auto &r : pb.rects)
                        largestSmall = qMax(largestSmall, r.width() * r.height());
                    if (!pass && smallestBig < 2 * largestSmall)
                        continue; // "large" has to look large
                    const double score = pa.covered + pb.covered;
                    if (score <= bestScore)
                        continue;
                    bestScore = score;
                    // Side by side in the middle, with no gap between them.
                    const QRectF b = bounds(pb);
                    const double start = side ? (w - a.width() - b.width()) / 2 : (h - a.height() - b.height()) / 2;
                    best = {{}, score};
                    for (const QRectF &r : pa.rects)
                        best.rects << (side ? r.translated(start - a.left(), 0) : r.translated(0, start - a.top()));
                    for (const QRectF &r : pb.rects)
                        best.rects << (side ? r.translated(start + a.width() - b.left(), 0) : r.translated(0, start + a.height() - b.top()));
                }
            }
    }
    return best;
}

QList<Placement> arrange(Preset preset, const QList<int> &channels, const QHash<int, double> &shapes, const QSizeF &area)
{
    if (channels.isEmpty() || area.isEmpty())
        return {};
    QList<double> shape;
    for (int c : channels)
        shape << qBound(0.3, shapes.value(c, 16.0 / 9), 5.0);
    Pack p;
    if (preset == Preset::Grid) {
        const int n = int(channels.size());
        int columns = 1;
        double best = 0;
        for (int c = 1; c <= n; ++c) {
            const double w = qMin(area.width() / c, area.height() / ((n + c - 1) / c) * 16 / 9);
            if (w > best) {
                best = w;
                columns = c;
            }
        }
        const double w = area.width() / columns, h = area.height() / ((n + columns - 1) / columns);
        for (int i = 0; i < n; ++i)
            p.rects << QRectF(i % columns * w, i / columns * h, w, h);
    } else if (preset == Preset::Fitted) {
        p = fitRows(shape, QRectF({0, 0}, area));
    } else {
        p = large(shape, preset == Preset::OneLarge ? 1 : 2, area);
    }
    QList<Placement> out;
    for (int i = 0; i < channels.size(); ++i) {
        const QRectF &r = p.rects[i];
        out.append({channels[i], QRectF(r.x() / area.width(), r.y() / area.height(), r.width() / area.width(), r.height() / area.height())});
    }
    return out;
}

QList<Placement> refit(const QList<Placement> &tiles, const QHash<int, double> &shapes, const QSizeF &area)
{
    // As one reads: a camera that begins above the middle of the row's first one is in that row.
    QList<Placement> left = tiles, order;
    std::stable_sort(left.begin(), left.end(), [](const Placement &a, const Placement &b) { return a.rect.top() < b.rect.top(); });
    while (!left.isEmpty()) {
        const double below = left.first().rect.center().y();
        const auto end = std::find_if(left.begin(), left.end(), [&](const Placement &p) { return p.rect.top() >= below; });
        const auto row = left.first(end - left.begin());
        left.remove(0, row.size());
        order += row;
        std::stable_sort(order.end() - row.size(), order.end(), [](const Placement &a, const Placement &b) { return a.rect.left() < b.rect.left(); });
    }
    // Wide pictures cover more without looking larger, so the height has to say so as well.
    QList<Placement> size = order;
    const auto covers = [](const Placement &p) { return p.rect.width() * p.rect.height(); };
    std::stable_sort(size.begin(), size.end(), [&](const Placement &a, const Placement &b) { return covers(a) > covers(b); });
    const auto stands = [&](int n) { // the first n of them, before all others
        if (size.size() <= n)
            return false;
        double lowest = 1, highest = 0;
        for (qsizetype i = 0; i < size.size(); ++i)
            i < n ? lowest = qMin(lowest, size[i].rect.height()) : highest = qMax(highest, size[i].rect.height());
        return covers(size[n - 1]) > 1.9 * covers(size[n]) && lowest > 1.3 * highest;
    };
    const int large = stands(1) ? 1 : stands(2) ? 2 : 0;
    QList<int> channels;
    for (const Placement &p : std::as_const(order))
        channels << p.channel;
    for (int i = 0, to = 0; i < channels.size() && to < large; ++i) // to the front, in the order they had
        if (std::any_of(size.begin(), size.begin() + large, [&](const Placement &p) { return p.channel == channels[i]; }))
            channels.move(i, to++);
    return arrange(large == 1 ? Preset::OneLarge : large == 2 ? Preset::TwoLarge : Preset::Fitted, channels, shapes, area);
}

QList<Placement> enlarge(QList<Placement> tiles, int channel)
{
    if (tiles.isEmpty())
        return tiles;
    qsizetype big = 0, own = -1;
    for (qsizetype i = 0; i < tiles.size(); ++i) {
        const auto size = [&](qsizetype k) { return tiles[k].rect.width() * tiles[k].rect.height(); };
        if (size(i) > size(big) * 1.001)
            big = i;
        if (tiles[i].channel == channel)
            own = i;
    }
    if (own >= 0)
        tiles[own].channel = tiles[big].channel;
    tiles[big].channel = channel;
    return tiles;
}

static constexpr int kLabelGap = 8;

QRect labelRect(const QSize &picture, const QSize &label, const QPointF &place)
{
    const auto at = [](int room, double share) { return kLabelGap + qRound(qMax(0, room - 2 * kLabelGap) * share); };
    return {QPoint(at(picture.width() - label.width(), place.x()), at(picture.height() - label.height(), place.y())), label};
}

QPointF labelPlace(const QSize &picture, const QSize &label, const QPointF &topLeft)
{
    const auto share = [](int room, double at) { return room <= 2 * kLabelGap ? 0.0 : qBound(0.0, (at - kLabelGap) / (room - 2 * kLabelGap), 1.0); };
    return {share(picture.width() - label.width(), topLeft.x()), share(picture.height() - label.height(), topLeft.y())};
}

const Layout *State::find(const QString &name) const
{
    for (const Layout &l : custom)
        if (l.name == name)
            return &l;
    return nullptr;
}

void State::put(const Layout &l)
{
    for (Layout &o : custom)
        if (o.name == l.name) {
            o = l;
            return;
        }
    custom << l;
}

State State::load(const QString &path)
{
    State s;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return s;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    s.current = o.value("current").toString(s.current);
    s.singleClear = o.value("singleClear").toBool(true);
    s.follow = o.value("follow").toBool();
    s.group = o.value("group").toInt();
    s.turn = qBound(0, o.value("turn").toInt(), 3600);
    s.followMotion = o.value("followMotion").toBool(true);
    for (const auto &v : o.value("order").toArray())
        s.order << v.toInt();
    const QJsonObject shapes = o.value("shapes").toObject();
    for (auto it = shapes.begin(); it != shapes.end(); ++it)
        s.shapes[it.key().toInt()] = it.value().toDouble(16.0 / 9);
    s.timeline = o.value("timeline").toBool();
    const QJsonObject zooms = o.value("zooms").toObject();
    for (auto it = zooms.begin(); it != zooms.end(); ++it) {
        const QJsonObject z = it->toObject();
        const double size = z.value("size").toDouble();
        const QRectF r(z.value("x").toDouble(), z.value("y").toDouble(), size, size);
        if (size >= 0.05 && size < 1 && QRectF(-0.001, -0.001, 1.002, 1.002).contains(r))
            s.zooms[it.key().toInt()] = r;
    }
    const QJsonObject labels = o.value("labels").toObject();
    for (auto it = labels.begin(); it != labels.end(); ++it)
        s.labels[it.key().toInt()] = {qBound(0.0, it->toObject().value("x").toDouble(), 1.0), qBound(0.0, it->toObject().value("y").toDouble(), 1.0)};
    for (const auto &v : o.value("custom").toArray()) {
        Layout l{v.toObject().value("name").toString(), {}, v.toObject().value("shape").toDouble()};
        if (l.shape < 0.1 || l.shape > 10)
            l.shape = 0;
        const auto read = [](const QJsonArray &tiles) {
            QList<Placement> out;
            for (const auto &t : tiles) {
                const QJsonObject p = t.toObject();
                const QRectF r = QRectF(p.value("x").toDouble(), p.value("y").toDouble(), p.value("w").toDouble(), p.value("h").toDouble())
                                     .intersected(QRectF(0, 0, 1, 1));
                if (r.width() > 0.01 && r.height() > 0.01)
                    out.append({p.value("channel").toInt(), r});
            }
            return out;
        };
        l.tiles = read(v.toObject().value("tiles").toArray());
        for (const auto &page : v.toObject().value("more").toArray())
            if (const auto tiles = read(page.toArray()); !tiles.isEmpty())
                l.more << tiles;
        if (!l.name.isEmpty() && !l.tiles.isEmpty())
            s.put(l);
    }
    return s;
}

bool State::save(const QString &path) const
{
    QJsonArray orderJson, customJson;
    for (int c : order)
        orderJson << c;
    QJsonObject shapesJson, labelsJson, zoomsJson;
    for (auto it = zooms.begin(); it != zooms.end(); ++it)
        zoomsJson[QString::number(it.key())] = QJsonObject{{"x", it->x()}, {"y", it->y()}, {"size", it->width()}};
    for (auto it = labels.begin(); it != labels.end(); ++it)
        labelsJson[QString::number(it.key())] = QJsonObject{{"x", it->x()}, {"y", it->y()}};
    for (auto it = shapes.begin(); it != shapes.end(); ++it)
        shapesJson[QString::number(it.key())] = it.value();
    for (const Layout &l : custom) {
        const auto write = [](const QList<Placement> &page) {
            QJsonArray tiles;
            for (const Placement &p : page)
                tiles << QJsonObject{{"channel", p.channel}, {"x", p.rect.x()}, {"y", p.rect.y()}, {"w", p.rect.width()}, {"h", p.rect.height()}};
            return tiles;
        };
        QJsonObject one{{"name", l.name}, {"shape", l.shape}, {"tiles", write(l.tiles)}};
        QJsonArray more;
        for (const auto &page : l.more)
            more << QJsonValue(write(page));
        if (!more.isEmpty())
            one["more"] = more;
        customJson << one;
    }
    QDir().mkpath(QFileInfo(path).path());
    QSaveFile f(path);
    return f.open(QIODevice::WriteOnly)
        && f.write(QJsonDocument(QJsonObject{{"current", current}, {"singleClear", singleClear}, {"follow", follow}, {"group", group}, {"turn", turn}, {"followMotion", followMotion}, {"order", orderJson},
                                             {"shapes", shapesJson}, {"labels", labelsJson}, {"zooms", zoomsJson}, {"timeline", timeline}, {"custom", customJson}}).toJson()) > 0
        && f.commit();
}

} // namespace layouts
