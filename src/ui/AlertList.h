// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Alerts as pictures below each other. A list of Qt's own, so that keys and screen readers work as everywhere.
#pragma once
#include "EventList.h"
#include <QListWidget>

class AlertList : public QListWidget
{
    Q_OBJECT
public:
    explicit AlertList(EventStore *store, QWidget *parent = nullptr);
    void setItems(const QList<EventList::Item> &items, const QDateTime &now); // what is in view stays there
    void refresh() { viewport()->update(); } // new pictures
    std::pair<int, int> rowsInView() const; // of the room there is, so the last one may be more than there are
    const EventList::Item &at(int row) const { return m_items[row]; }
    QPixmap picture(int row) const; // null until there is one

signals:
    void picked(int row);
    void viewChanged();

protected:
    bool event(QEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void keyboardSearch(const QString &) override {} // letters are shortcuts
    void resizeEvent(QResizeEvent *e) override;
    void scrollContentsBy(int dx, int dy) override;

private:
    int rowHeight() const;
    EventStore *m_store;
    QList<EventList::Item> m_items;
    QStringList m_ids;             // of the rows; an event that goes on keeps its own
    QHash<QString, QString> m_had; // where its last picture is, by the same
};
