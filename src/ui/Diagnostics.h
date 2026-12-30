// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The text for a bug report: which system, which recorders and cameras, what is switched on and what went
// wrong lately. Without names, addresses, serial numbers and passwords.
#pragma once
#include "Devices.h"
#include "NvrHttp.h"
#include "Report.h"
#include "Settings.h"
#include <QDialog>

class QCheckBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;

namespace diagnostics {

// What only the running window knows.
struct State {
    Settings settings;
    QList<Camera> cameras; // named as the devices name them
    QStringList facts; // "Layout: One large", without names
    QStringList problems; // recorders that can't be reached: why
};

QString system();                  // this computer; quick
QString devices(const State &s);   // asks them; blocking, use a worker thread
QString settings(const State &s);
QString log(const State &s);       // cleaned
QString before(const State &s);    // how the last run ended, if it crashed; cleaned
Scrubber scrubber(const State &s);

// Notes that the program runs, and tells whether it ended by itself the last time.
void begin();
void end();
void listen(); // keeps what Qt has to complain about

extern const char *const kIssues; // where new ones are written
extern const char *const kEmail;  // for those without an account there

} // namespace diagnostics

class ReportDialog : public QDialog
{
    Q_OBJECT
public:
    ReportDialog(const diagnostics::State &s, QWidget *parent);
    bool ready() const { return m_ready; }
    QString text() const;

private:
    void fill();
    diagnostics::State m_state;
    QString m_system, m_devices;
    bool m_ready = false;
    QPlainTextEdit *m_text;
    QCheckBox *m_log;
    QLabel *m_status;
    QPushButton *m_copy, *m_mail, *m_open;
};
