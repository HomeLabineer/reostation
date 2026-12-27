// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Named groups of cameras, such as "Front of house", from any number of recorders.
#pragma once
#include "NvrHttp.h"
#include <QSet>
#include <functional>

class QWidget;

struct CameraGroup {
    int id = 0; // never 0; the live page remembers it, so a new name changes nothing
    QString name;
    QSet<int> cameras; // may name some that aren't there right now
    bool operator==(const CameraGroup &) const = default;
};

namespace groups {

const CameraGroup *find(const QList<CameraGroup> &all, int id);
const CameraGroup *named(const QList<CameraGroup> &all, const QString &name); // capitals don't matter
int put(QList<CameraGroup> &all, const QString &name, const QSet<int> &cameras); // the id; one of that name is replaced
void forget(QList<CameraGroup> &all, int recorder); // its cameras are gone for good, and so are groups without any
QSet<int> there(const CameraGroup &g, const QList<Camera> &cams); // those of its cameras that are known now

// Asks for a name to save these cameras under.
void ask(QWidget *parent, const QList<CameraGroup> &all, const QString &name, const QStringList &cameras, const std::function<void(const QString &name)> &done);
// Other names for them, or away with them.
void edit(QWidget *parent, const QList<CameraGroup> &all, const QList<Camera> &cams, const std::function<void(const QList<CameraGroup> &)> &done);

} // namespace groups
