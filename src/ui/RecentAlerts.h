// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The latest alerts beside live video, with the best picture of each. Everything it finds and every picture it makes
// goes into the store of the events page, and the other way round, so nothing is asked for twice.
#pragma once
#include "Devices.h"
#include "AlertList.h"
#include "Alerts.h"
#include "Groups.h"
#include "EventStore.h"
#include <QDate>
#include <QElapsedTimer>
#include <QSet>
#include <QWidget>
#include <functional>
#include <memory>
#include <optional>

class CameraPick;
class EventJob;
class QHBoxLayout;
class QLabel;
class QTimer;
class QToolButton;

namespace recent {

constexpr int Usual = Detection::Person | Detection::Vehicle | Detection::Animal;
constexpr int Most = 40; // alerts in the list
constexpr int Days = 7;  // to look back, today included

// Whether it is in the list with these buttons on. Whoever rings is a person; packages, lines and zones have no button
// and are always there, unless every button is off.
bool shown(int kinds, int buttons);
QString when(const QDateTime &at, const QDateTime &now); // "2 min ago", or else the time
QString during(const QDateTime &from, const QDateTime &to, const QDateTime &now); // the same for a visit
// The latest first, of these cameras, as far as the store knows.
QList<EventList::Item> latest(const EventStore &store, const QList<Camera> &cams, int buttons, const QDateTime &now, int most = Most, const alerts::Grouping &how = {});
// Whether to ask for a day again: never asked, or it may have grown since.
bool stale(const EventStore::Found *known, const QDate &day, const QDateTime &now);
int pause(int failures); // seconds until the next try

} // namespace recent

class RecentAlerts : public QWidget
{
    Q_OBJECT
public:
    explicit RecentAlerts(EventStore *store, QWidget *parent = nullptr);
    ~RecentAlerts() override;
    void setCameras(const QList<Camera> &cams); // after the store was opened for them
    void setOnline(int channel, bool on);
    void follow(const QSet<int> &channels); // the cameras on screen
    void setGroups(const QList<CameraGroup> &all);
    // Whose alerts to show: those of the cameras on screen, or of these; none means all.
    void choose(bool onScreen, const QSet<int> &channels);
    void setActive(bool on); // nothing is asked for while it isn't
    void setButtons(int kinds);
    int buttons() const { return m_buttons; }
    void setGrouping(const alerts::Grouping &how); // as it is set; the menu can turn it on or off for now
    void notice(const alerts::Seen &what); // a camera sees something, or doesn't any more

    std::function<bool()> loading, talking; // live video is just starting, or someone speaks: that goes first
    std::function<bool(int)> awake; // a battery camera that is on anyway
    static inline std::function<QDateTime()> clock; // for tests

    const QList<EventList::Item> &items() const { return m_items; }
    bool hasPicture(int row) const;
    AlertList *list() const { return m_list; }
    QHBoxLayout *head() const { return m_head; } // the top row
    QString stateText() const;
    int asked() const { return m_asked; } // how often a recorder was asked for something

signals:
    void picked(const EventList::Item &event);
    void buttonsChanged(int kinds);
    void choiceChanged(bool onScreen, const QSet<int> &channels); // by hand
    void groupWanted(const QSet<int> &cameras, const QString &name);
    void groupsWanted();

private:
    struct Rest {
        int failures = 0;
        qint64 until = 0;
    };
    struct Ask {
        QList<Camera> cams; // all on one recorder
        QDate day;
    };
    QDateTime now() const { return clock ? clock() : QDateTime::currentDateTime(); }
    QDateTime now(int channel) const { return clock ? clock() : devices::now(channel); } // as its recorder's clock shows it
    void next(); // gets what is needed most, one thing at a time
    bool mayAsk(const Camera &c) const;
    bool rests(const Rest &r) const { return r.until > m_time.elapsed(); }
    void fail(Rest &r, int factor = 1);
    void add(Ask &a, const Camera &c, const QDate &day, const std::function<bool(const QDate &day)> &needed) const;
    std::optional<Ask> news() const, older() const, changes() const;
    std::optional<EventList::Item> pictureless() const;
    void search(const Ask &a);
    void getPicture(const EventList::Item &i);
    void hint(int channel, int ms, int looks);
    void cancel();
    void gather(); // whose alerts are wanted now
    void fill();
    void tell();

    EventStore *m_store;
    QList<Camera> m_cams; // all of them
    QList<Camera> m_on;   // those whose alerts are shown
    QSet<int> m_screen, m_chosen;
    bool m_onScreen = true;
    QList<CameraGroup> m_groups;
    QList<EventList::Item> m_items; // with those inside the open ones
    QSet<QString> m_open;           // visits, by AlertList::id()
    int m_buttons = recent::Usual;
    alerts::Grouping m_how;
    bool m_active = false;
    std::shared_ptr<EventJob> m_job;
    QElapsedTimer m_time, m_since; // since it was made, and since live video last changed
    struct Hint {
        qint64 due = 0;
        int looks = 0; // the recorder may need a moment to know it, too
    };
    QHash<int, Hint> m_hints; // cameras to look at soon
    QSet<int> m_busy;         // that see something now
    QHash<int, qint64> m_seen; // when they last did
    QHash<int, Rest> m_recorders, m_cameras;
    QHash<QString, Rest> m_pictures;
    QSet<QDate> m_days; // whose pictures on disk are known
    int m_asked = 0, m_ticks = 0;
    QTimer *m_tick, *m_soon;
    QHBoxLayout *m_head;
    CameraPick *m_pick;
    QLabel *m_state;
    AlertList *m_list;
};
