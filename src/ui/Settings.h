// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "Alerts.h"
#include "Groups.h"
#include "Secrets.h"
#include <QSet>
#include <functional>

// Everything but the password, which stays in the keyring.
struct Settings {
    struct Recorder {
        int number = 0; // stays with it, see Devices
        QString name; // empty: called after its model
        QString host, user = QStringLiteral("admin");
        QByteArray certificate;
        quint16 port = 9000, webPort = 443, rtspPort = 554; // only in the file: hardly anyone changes them on the recorder
        QString keyring; // "name=value,name=value" to use an entry another program made
        secrets::Attributes keyringEntry() const;
        bc::Endpoint endpoint(const QString &password) const { return {host, port, user, password, webPort, rtspPort}; }
    };
    QList<Recorder> recorders; // by number
    const Recorder *recorder(int number) const;
    void put(const Recorder &r);
    void remove(int number);
    int freeNumber() const { return next; } // never one that was in use before: layouts may still know its cameras
    int next = 0;
    QString clipFolder;
    QString theme = QStringLiteral("system");
    bool boxes = false; // draw what the cameras recognise
    bool dayColumn = true; // calendar and detections beside recordings
    bool previews = true; // a picture above a timeline, of where the pointer is
    bool names = true, clock = false; // the camera's name, and date and time, on its picture
    bool sidebar = true, sidebarFull = false; // shown in a window, and in full screen
    bool swapped = false; // the sidebars: this one on the right, recent alerts on the left
    bool doorbell = true; // say when someone rings
    alerts::Rules alerts;
    alerts::Grouping grouping;
    bool alertPictures = true; // a small one in each alert on the desktop
    int returnAfter = 0; // minutes without anyone touching anything until all cameras are back; 0 for never
    bool ownVolume = false; // per camera, on top of the system's
    QHash<int, int> volumes; // percent; those not in here are at 100
    bool offline = true; // say when a camera or recorder goes away, and when it is back
    bool startFull = false; // open in full screen, for a computer that only shows cameras
    enum class Opens { Window, Full, Tray };
    // byDesktop: at sign-in. full: asked for on the command line. With nothing set up yet there is a question to answer first.
    Opens opens(bool byDesktop, bool full) const
    {
        return (full || startFull) && !recorders.isEmpty() ? Opens::Full : byDesktop && tray ? Opens::Tray : Opens::Window;
    }
    bool tray = false, trayTold = false; // keep running when the window is closed; and whether that was explained
    // The buttons for a camera's light and siren: whether they work here, and whether they want the PIN.
    bool light = true, siren = true, lightPin = false, sirenPin = false;
    bool allLights = true, allSirens = true, allLightsPin = false, allSirensPin = false; // the ones for all cameras
    QSet<int> noLight, noSiren; // cameras that those leave out
    struct Way {
        QString host, user;
    };
    QHash<int, Way> direct; // cameras on a recorder that were asked something by their own address; see MainWindow::restartCamera
    bool checkUpdates = false; // once a day, by asking GitHub
    QDateTime checkedUpdates; // when that was
    QString toldUpdate; // the version it told about, so it does that once
    QList<CameraGroup> groups;
    QSet<int> eventCameras; // shown on the events page; empty for all
    bool eventsByCamera = false; // or else by time
    int eventsShape = 0; // by camera; see EventList::Shape
    QList<int> eventsOrder; // of the cameras there, if it isn't the usual one
    bool recent = false, recentFull = false; // the latest alerts beside live video, in a window and in full screen
    int recentKinds = Detection::Person | Detection::Vehicle | Detection::Animal; // of those with a button there
    bool recentOnScreen = true; // of the cameras on screen, or else of these; empty for all
    QSet<int> recentCameras;
    QStringList reportNames; // what the cameras are or were called, so a report leaves that out also while they can't be reached
    void remember(const QStringList &names); // the newest last; not all of them forever
    QString pin; // see PinLock; empty when the settings are open to anyone
    static inline bool readOnly = false; // for tests
    static Settings load();
    void save() const;
    static inline std::function<void(const QString &file)> unsaved; // told when they couldn't be written, until they can
};
