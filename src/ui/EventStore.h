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
    static constexpr qint64 Most = 500'000'000; // bytes on disk, all pictures together
    static inline qint64 often = 25'000'000; // after so many new ones that is made sure of
    struct Entry {
        QHash<int, int> main;  // Begin, Best and End: when, in tenths of a second
        QList<int> seconds;    // in order
        bool all = false;      // seconds is complete
        bool failed = false;   // no use in asking again for now
        bool ready() const { return main.size() == 3; }
    };

    explicit EventStore(const QString &folder = {}) { open(folder); }
    void open(const QString &folder);
    // What was found on a day. The events page and the alerts beside live video both add to it, so that
    // neither has to ask for what the other one knows.
    struct Found {
        QList<Detection> all; // in no particular order
        QDateTime until;      // it is complete up to here
        bool whole(const QDate &day) const { return until >= day.addDays(1).startOfDay().addSecs(60); } // nothing can be added
    };
    const Found *found(int channel, const QDate &day) const; // null if nobody asked yet
    // What there was from a time on. Events that were known from then on, or that were still going on, are replaced.
    void clockSetBack(int number, const QDateTime &now); // of that recorder: what was known up to later than now isn't complete
    void learn(int channel, const QDate &day, const QDateTime &from, const QDateTime &until, const QList<Detection> &found);
    void keep(const QList<QDate> &days) { m_keep = days; } // these aren't forgotten, however old
    static QString key(int channel, const Detection &d);
    void loadDay(const QDate &day); // what is on disk, and nothing else
    const Entry &entry(const QString &key) const;
    void add(const QString &key, Role role, int offset, const QImage &image);
    void finish(const QString &key);
    void fail(const QString &key);
    void forgetFailures();
    QPixmap picture(const QString &key, Role role, int offset) const;
    void rest(); // nobody is looking: what is on disk needn't be in memory

    // These may be called from any thread.
    static QImage image(const movie::Picture &p);
    static void save(const QString &folder, const QString &key, Role role, int offset, const QImage &image);
    static void saveFinished(const QString &folder, const QString &key);
    static void wrote(const QString &folder, qint64 bytes); // now and then this makes room again
    static void prune(const QString &folder, qint64 most); // with the folders in it; the oldest go first
    QString folder() const { return m_folder; }

private:
    static QString path(const QString &folder, const QString &key, Role role, int offset);
    QString m_folder;
    QHash<std::pair<int, QDate>, Found> m_found;
    QList<QDate> m_keep;
    QHash<QString, Entry> m_all;
    mutable QCache<QString, QPixmap> m_near;
};
