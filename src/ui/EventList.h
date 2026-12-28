// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Detections as rows with three pictures each; a row opens up to show one for every few seconds.
// Painted rather than made of widgets, since there can be thousands in a day.
#pragma once
#include "Recordings.h"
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
    };
    struct Wanted {
        Item item;
        bool seconds = false; // or else the three of the closed row
    };
    struct Head { // above the first of its rows, and at the top while they scroll by
        QString text, about;
        int rows = 0;
        bool operator==(const Head &) const = default;
    };
    explicit EventList(EventStore *store, QWidget *parent = nullptr);
    // What is open, selected and in view stays so.
    void setItems(const QList<Item> &items, const QList<Head> &heads = {});
    const QList<Head> &heads() const { return m_heads; }
    const QList<Item> &items() const { return m_items; }
    void setEmptyText(const QString &t);
    QString emptyText() const { return m_empty; }
    void setStep(int seconds); // between the pictures of an open row
    void setOpen(int index, bool on);
    bool isOpen(int index) const { return m_open.contains(m_keys.value(index)); }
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
    void picked(int index, int offset); // play it from there
    void viewChanged();

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void scrollContentsBy(int, int) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    bool viewportEvent(QEvent *) override;

private:
    static constexpr int kHead = 34;
    struct Spot {
        int index = -1;
        enum { Nothing, Row, Arrow, Main, Second } what = Nothing;
        int which = 0;
        bool operator==(const Spot &) const = default;
    };
    Spot spotAt(const QPoint &p) const;
    std::optional<int> offsetAt(const Spot &s) const;
    QList<int> shown(int index) const; // the offsets of an open row's pictures, as far as known
    void measure();
    int rowAt(int y) const; // y in the contents
    QRect rowRect(int index) const;
    QSize mainSize() const;
    int columns() const;
    QSize secondSize() const;
    int over() const { return m_heads.isEmpty() ? 0 : kHead; } // what the heading at the top covers
    int top() const; // of what is in view below it, in the contents
    void paintRow(QPainter &p, int index) const;
    void paintHeads(QPainter &p) const;
    void paintPicture(QPainter &p, const QRect &r, const QPixmap &pic, const QString &label, bool lit, bool playing) const;

    EventStore *m_store;
    QList<Item> m_items;
    QStringList m_keys;
    QList<int> m_tops, m_high; // of the rows, in the contents
    QList<Head> m_heads;
    QList<int> m_headTops;
    QSet<QString> m_open;
    QString m_selected, m_empty;
    std::optional<int> m_playing;
    Spot m_hover;
    int m_step = 1;
};
