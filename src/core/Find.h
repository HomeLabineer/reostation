// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Looks for Reolink devices on the network. Nothing but a greeting is sent, no name or password.
#pragma once
#include <QStringList>
#include <functional>

namespace find {

// Networks this computer is on, and those of `known` addresses, each as its first three numbers: "192.168.1".
QStringList networks(const QStringList &known);
// The network someone typed, from "192.168.20", "192.168.20." or a whole address; empty if it is none.
// Only private ones: what is out on the internet is none of our business.
QString network(const QString &typed);

// Every address of these networks. Blocking, a few seconds; from any thread. progress gets 0..1 and
// returns false to stop. Both are called one at a time, from other threads.
QStringList devices(const QStringList &networks, const std::function<bool(double)> &progress);

inline quint16 port = 9000;
inline int last = 254; // of the addresses; both for tests

}
