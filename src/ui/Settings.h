#pragma once
#include "BcSession.h"
#include "Secrets.h"

// Everything but the password, which stays in the keyring.
struct Settings {
    QString host, user = QStringLiteral("admin"), clipFolder;
    QByteArray certificate;
    QString theme = QStringLiteral("system");
    bool boxes = false; // draw what the cameras recognise
    bool names = true; // the camera's name on its picture
    bool doorbell = true; // say when someone rings
    QString pin; // see PinLock; empty when the settings are open to anyone
    static inline bool readOnly = false; // for tests
    QString keyring; // "name=value,name=value" to use an entry another program made
    static Settings load();
    void save() const;
    secrets::Attributes keyringEntry() const;
};
