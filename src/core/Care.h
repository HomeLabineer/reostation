// Looking after the recorder: who may use it, its disks, its firmware, and restarting it.
// Blocking, like NvrHttp. Everything but users() and findUpdate() changes something.
#pragma once
#include "NvrHttp.h"

namespace care {

struct User {
    QString name;
    bool admin = false; // or may only watch
    bool self = false;  // the one ReoViewer signs in with
};
QList<User> users(NvrHttp &http, const QString &self);
QString nameProblem(const QString &name, const QList<User> &there); // empty if it is fine
QString passwordProblem(const QString &password);
void addUser(NvrHttp &http, const QString &name, const QString &password, bool admin);
void removeUser(NvrHttp &http, const QString &name);

void eraseDisk(NvrHttp &http, int number); // as in Disk::number, counted from 1

// Asks the recorder to look on the internet. Empty if it has the newest; a version if it says which.
struct Update {
    bool there = false;
    QString version;
};
Update findUpdate(NvrHttp &http);
void startUpdate(NvrHttp &http);
int updateProgress(NvrHttp &http); // percent, or -1 when none is going on

void restart(NvrHttp &http);

} // namespace care
