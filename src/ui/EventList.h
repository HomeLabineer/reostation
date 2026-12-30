// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Detections as rows with three pictures each; a row opens up to show one for every few seconds. Several that are one
// visit share a row, which opens up to show each of them as a row of its own.
// Painted rather than made of widgets, since there can be thousands in a day.
#pragma once
#include "Alerts.h"
#include <QAbstractScrollArea>
#include <optional>

class EventStore;

class EventList : public QAbstractScrollArea
{
    Q_OBJECT
public:
    struct Item {
        Detection what;
        int channel = 0;
        QString camera;
        // Of a visit, `what` is the first sighting.
        QDateTime last = {};        // when the last one ended
        QList<Detection> each = {}; // all of a visit, the first one first; empty if it was seen only once
        bool open = false;          // each of them follows as a row of its own, which is
        bool inside = false;
    };
    // Dogs in the yard, or someone who mows it, are seen again and again and would leave no room for anything else: what a
    // camera sees of the same kind without a longer break is one row. So whoever comes while the dogs are out still has a
    // row of their own. The doorbell, packages, lines and zones aren't put together. Takes the latest first and returns them so.
    static QList<Item> visits(const QList<Item> &all, const alerts::Grouping &how = {});
    static QList<Item> inside(const Item &visit); // its rows, the latest first
    struct Wanted {
        Item item;
        bool seconds = false; // or else the three of the closed row
    };
    struct Head { // above the first of its rows, and at the top while they scroll by
        QString text, about;
        int rows = 0;
        int channel = -1; // of one camera, which can be dragged to another place
        bool operator==(const Head &) const = default;
    };
    // Rows one below the other; or small cards with one picture each, for every heading a column of its own or a line of its own.
    enum class Shape { Rows, Columns, Lines };
    explicit EventList(EventStore *store, QWidget *parent = nullptr);
    // As they are or as visits(), and heads count them like that. What is open, selected and in view stays so.
    void setItems(const QList<Item> &items, const QList<Head> &heads = {});
    void setShape(Shape s) { m_shape = s; } // from the next setItems() on; cards need headings
    Shape shape() const { return m_shape; }
    const QList<Head> &heads() const { return m_heads; }
    const QList<Item> &items() const { return m_items; } // the rows: with those inside the open visits
    void setEmptyText(const QString &t);
    QString emptyText() const { return m_empty; }
    void setTwo(bool on); // rows side by side, if there is room; each column for itself
    bool two() const { return m_two && !cards() && viewport()->width() >= kTwoFrom; }
    void setStep(int seconds); // between the pictures of an open row
    void setOpen(int index, bool on);
    bool isOpen(int index) const { return m_open.contains(m_keys.value(index)); }
    void reveal(int channel, const QDateTime &start); // opens the visit it is in
    int selected() const { return int(m_keys.indexOf(m_selected)); }
    void select(int index, bool play);
    // Which moment is playing, in tenths of a second from the start of the selected one.
    void setPlaying(std::optional<int> offset);
    void refresh() { viewport()->update(); } // new pictures
    std::optional<Wanted> wanted() const; // the next pictures to get, for what is in view
    // Where things are, in the viewport.
    QRect arrowRect(int index) const;
    QRect pictureRect(int index, int which) const; // 0, 1, 2
    QRect secondRect(int index, int which) const;
    int secondCount(int index) const;
    QRect headRect(int which) const;

signals:
    void picked(int index, int offset); // play it from there; of a visit, from the start of the first sighting
    void viewChanged();
    void moved(int channel, int beside, bool after); // a camera was dragged to the place before or after another one

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void scrollContentsBy(int, int) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    bool viewportEvent(QEvent *) override;
    bool event(QEvent *) override;

private:
    static constexpr int kHead = 34, kTwoFrom = 1000;
    struct Spot {
        int index = -1;
        enum { Nothing, Row, Arrow, Main, Second } what = Nothing;
        int which = 0;
        bool operator==(const Spot &) const = default;
    };
    void build();
    bool cards() const { return m_shape != Shape::Rows && !m_heads.isEmpty(); }
    int cardWidth() const;
    int cardHeight(int width) const;
    void paintCard(QPainter &p, int index) const;
    int headOf(int index) const;
    int beside(int index, int heads) const; // the nearest one that many headings further
    QList<int> cameras() const; // of the headings, each once
    int headAt(const QPoint &p) const; // one that can be dragged
    int dropAt() const; // the place among cameras() it has been dragged to
    void drop(int channel, int place);
    void paintDrag(QPainter &p) const;
    bool expanded(int index) const { return isOpen(index) && !isVisit(index) && !cards(); } // with a picture for every few seconds
    bool isVisit(int index) const { return !m_items[index].each.isEmpty(); }
    int inset(int index) const { return index >= 0 && m_items[index].inside ? 22 : 0; }
    QList<Item> shots(const Item &visit) const; // the sightings whose pictures stand for all: first, middle and last
    int rowOf(const QString &key) const; // or of the closed visit it is in; -1 if it is gone
    Spot spotAt(const QPoint &p) const;
    std::optional<int> offsetAt(const Spot &s) const;
    QList<int> shown(int index) const; // the offsets of an open row's pictures, as far as known
    void measure();
    int rowAt(int y) const; // the first one that ends below y in the contents
    QList<int> between(int from, int to, int ahead = 0) const; // all that can be seen there, from the top down
    int across() const; // how wide a column is
    int left(int index) const; // where it begins, without its inset
    QRect rowRect(int index) const;
    QSize mainSize() const;
    int columns(int index) const;
    QSize secondSize(int index) const;
    int over() const { return m_heads.isEmpty() ? 0 : kHead; } // what the heading at the top covers
    int top() const; // of what is in view below it, in the contents
    void paintRow(QPainter &p, int index) const;
    void paintHeads(QPainter &p) const;
    void paintPicture(QPainter &p, const QRect &r, const QPixmap &pic, const QString &label, bool lit, bool playing) const;

    EventStore *m_store;
    QList<Item> m_given, m_items;
    QList<Head> m_givenHeads;
    QStringList m_keys;
    QList<bool> m_right; // in the second column
    QList<int> m_lefts, m_wide; // of cards
    bool m_dated = false; // they are of several days
    Shape m_shape = Shape::Rows;
    int m_pressed = -1, m_drag = -1; // the camera whose heading is held, and once it moves
    QPoint m_from, m_to;
    QList<int> m_tops, m_high; // of the rows, in the contents
    QList<Head> m_heads;
    QList<int> m_headTops;
    QSet<QString> m_open;
    QString m_selected, m_empty;
    std::optional<int> m_playing;
    Spot m_hover;
    int m_step = 1;
    bool m_two = false;
};
