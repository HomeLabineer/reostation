// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Writes a finished cut: every camera's originals, or one movie.
#pragma once
#include "Movie.h"
#include <QDialog>
#include <atomic>
#include <memory>

class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;

class CutSave : public QDialog
{
    Q_OBJECT
public:
    CutSave(const movie::Plan &plan, bool asMovie, const QString &folder, QWidget *parent);
    ~CutSave() override { *m_cancel = true; }
    QLineEdit *titleEdit() const { return m_title; }
    void begin();

signals:
    void saved(const QString &folder);

protected:
    void reject() override;

private:
    void check();
    movie::Plan m_plan;
    bool m_movie;
    QString m_base;
    QDate m_day;
    QLineEdit *m_title;
    QLabel *m_status;
    QProgressBar *m_progress;
    QPushButton *m_save;
    std::shared_ptr<std::atomic<bool>> m_cancel = std::make_shared<std::atomic<bool>>(false);
};
