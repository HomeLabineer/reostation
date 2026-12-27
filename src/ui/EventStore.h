// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The pictures of detections, kept on disk so that each has to be fetched only once.
#pragma once
#include "EventPictures.h"
#include <QCache>
#include <QHash>
#include <QPixmap>

class EventStore
{
public:
    using Role = eventpictures::Shot::Role;
    static constexpr int Width = 480; // of a picture, in pixels
    struct Entry {
        QHash<int, int> main;  // Begin, Best and End: when, in tenths of a second
        QList<int> seconds;    // in order
        bool all = false;      // seconds is complete
        bool failed = false;   // no use in asking again for now
        bool ready() const { return main.size() == 3; }
    };

    explicit EventStore(const QString &folder = {}) { open(folder); }
    void open(const QString &folder);
    static QString key(int channel, const Detection &d);
    void loadDay(const QDate &day); // what is on disk already
    const Entry &entry(const QString &key) const;
    void add(const QString &key, Role role, int offset, const QImage &image);
    void finish(const QString &key);
    void fail(const QString &key);
    void forgetFailures();
    QPixmap picture(const QString &key, Role role, int offset) const;

    // These may be called from any thread.
    static QImage image(const movie::Picture &p);
    static void save(const QString &folder, const QString &key, Role role, int offset, const QImage &image);
    static void saveFinished(const QString &folder, const QString &key);
    static void prune(const QString &folder, qint64 most); // with the folders in it; the oldest go first
    QString folder() const { return m_folder; }

private:
    static QString path(const QString &folder, const QString &key, Role role, int offset);
    QString m_folder;
    QHash<QString, Entry> m_all;
    mutable QCache<QString, QPixmap> m_near;
};
