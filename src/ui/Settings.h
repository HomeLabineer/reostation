#pragma once
#include "BcSession.h"
#include "Secrets.h"

// Everything but the password, which stays in the keyring.
struct Settings {
    QString host, user = QStringLiteral("admin"), clipFolder;
    QByteArray certificate;
    QString keyring; // "name=value,name=value" to use an entry another program made
    static Settings load();
    void save() const;
    secrets::Attributes keyringEntry() const;
};
