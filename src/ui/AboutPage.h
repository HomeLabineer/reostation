// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// What this is, where to find it, and whose work it stands on.
#pragma once
#include "Updates.h"
#include <QWidget>

class QLabel;
class QPushButton;

class AboutPage : public QWidget
{
    Q_OBJECT
public:
    explicit AboutPage(QWidget *parent = nullptr);

    void check(); // for a newer version, because someone asked
    void show(const updates::Release &r);
    void setDaily(bool on); // only says so

signals:
    void reportRequested();
    void settingsRequested(); // where the daily check is turned on
    void checked();

private:
    void showText(const QString &title, const QString &file, bool newest = false);
    QLabel *m_update, *m_daily;
    QPushButton *m_check, *m_get, *m_copy;
    updates::Release m_found;
};
