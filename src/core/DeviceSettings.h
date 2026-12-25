// What can be set on the recorder and its cameras. The device says which values it allows, so a page
// is built from its answers: a setting it doesn't mention isn't offered. Blocking, like NvrHttp.
#pragma once
#include "NvrHttp.h"
#include <QHash>
#include <QJsonValue>

namespace device {

struct Field {
    enum Kind { Switch, Choice, Number, Text, Secret, Hours, Info };
    QString path; // inside the reply, parts separated by dots
    QString label, hint;
    Kind kind = Info;
    QJsonValue value;
    QList<std::pair<QJsonValue, QString>> choices;
    int min = 0, max = 0, maxLength = 0;
    QString risk; // what to say before changing it
    bool riskOnlyOff = false; // only switching it off needs saying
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
Page load(NvrHttp &http, int camera, int any);
// Reads the group again, changes only what is asked, writes it and looks whether the device kept it.
// Returns the labels of settings it did not keep.
QStringList save(NvrHttp &http, const Group &g, const Changes &changes);

// The parts of the above that need no device.
Group describe(const Group &wanted, const QJsonObject &value, const QJsonObject &range, const QJsonObject &abilities);
QJsonObject request(const Group &g, const QJsonObject &now, const Changes &changes, const QJsonObject &range = {});
QJsonValue at(const QJsonValue &root, const QString &path);

// Hours that are the same every day: "" never, "0-24" always, "18-6" over midnight. "days" when days differ.
QString hoursOf(const QString &table);
QString tableOf(const QString &hours);

} // namespace device
