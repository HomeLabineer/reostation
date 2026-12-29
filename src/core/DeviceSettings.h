// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// What can be set on the recorder and its cameras. The device says which values it allows, so a page
// is built from its answers: a setting it doesn't mention isn't offered. Blocking, like NvrHttp.
#pragma once
#include "NvrHttp.h"
#include <QHash>
#include <QJsonValue>
#include <QSet>

namespace device {

struct Field {
    enum Kind { Switch, Choice, Number, Text, Secret, Hours, Zone, Masks, Address, Info };
    QString path; // inside the reply, parts separated by dots
    QString label, hint;
    Kind kind = Info;
    QJsonValue value;
    QList<std::pair<QJsonValue, QString>> choices;
    int min = 0, max = 0, maxLength = 0;
    // Zone: the grid; the value has a "1" for each cell that is watched, row by row.
    // Masks: the size their places are given in; the value is a list of [x, y, width, height] in
    // fractions of the picture, `max` of them at most.
    int columns = 0, rows = 0;
    QString risk; // what to say before changing it
    bool riskOnlyOff = false; // only switching it off needs saying
    bool idle = false; // the device goes by another setting at the moment, which isn't shown here
};

struct Group {
    enum Style {
        Whole, // send everything back with the changes in it
        Parts, // send only the outermost entries that changed
        Leaves // send only the changed values
    };
    QString title;
    QString command; // without Get or Set
    QString key;     // the entry the reply is wrapped in; empty if it isn't
    int channel = -1; // of the camera, or of any camera for a recorder setting that needs one to be read
    bool wide = false; // concerns the whole recorder: written without a camera
    QString aiType;
    Style style = Whole;
    QList<Field> fields;
};

using Changes = QHash<QString, QJsonValue>; // by Field::path

struct Page {
    QList<Group> groups;
    QStringList missing; // groups the device refused to tell about
};

// camera < 0: the recorder itself, with `any` a camera that is online.
// single: it is a camera without a recorder, and gets called one.
// only: just the groups with these ids, to ask for less. abilities: the camera's, if they are known already.
Page load(NvrHttp &http, int camera, int any, bool single = false, const QSet<QString> &only = {}, const QJsonObject &abilities = {});
inline QString idOf(const Group &g) { return g.command + g.aiType; } // of the answer it comes from
QString called(QString text, bool single); // "the recorder" or "the camera" in a sentence
// Reads the group again, changes only what is asked, writes it and looks whether the device kept it.
// Returns the labels of settings it did not keep.
QStringList save(NvrHttp &http, const Group &g, const Changes &changes);

// Whether a change could lose something, and `risk` is to be said first.
bool takesAway(const Field &f, const QJsonValue &to);

// ---- The same setting on another camera ----
// What makes sense there at all. Names, zones, masks and video sizes belong to one camera.
bool copyable(const Group &g, const Field &f);
// The field of `page` that is the same setting; null if that camera has none.
struct Place {
    const Group *group = nullptr;
    const Field *field = nullptr;
};
Place counterpart(const Page &page, const Group &g, const Field &f);
// Whether the other one can be set to exactly this value. Groups count, too: people and vehicles have the same paths.
bool accepts(const Group &fromGroup, const Field &from, const Group &toGroup, const Field &to);
QJsonValue carried(const Field &from, const Field &to); // its value, as the other one writes it
struct Copied {
    QStringList refused; // by label
    QStringList changed; // somebody else changed these since they were read, so they were left alone
    bool unsure = false; // sent, but the camera could not be asked whether it kept it
    QString error; // it could not be reached
};
// Like save(), but only over the values that `to` was read with. What is the same already isn't sent.
Copied copy(NvrHttp &http, const Group &to, const Changes &wanted);

// The parts of the above that need no device.
Group describe(const Group &wanted, const QJsonObject &value, const QJsonObject &range, const QJsonObject &abilities);
QJsonObject request(const Group &g, const QJsonObject &now, const Changes &changes, const QJsonObject &range = {});
QJsonValue at(const QJsonValue &root, const QString &path);

// Hours that are the same every day: "" never, "0-24" always, "18-6" over midnight. "days" when days differ;
// a field then holds the table itself, and tableOf() takes either.
QString hoursOf(const QString &table);
QString tableOf(const QString &hours);
// The day such a table begins with, 1 for Monday to 7 for Sunday. Not documented; found out on an RLN36
// by leaving one hour out of a recording schedule and seeing on which day it stopped.
constexpr int firstDay = 7;

} // namespace device
