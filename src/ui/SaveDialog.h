// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Saves a stretch of time from one or more cameras into a named folder.
#pragma once
#include "Recordings.h"
#include <QDeadlineTimer>
#include <QDialog>
#include <atomic>
#include <memory>

class QCheckBox;
class QDateTimeEdit;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;

class SaveDialog : public QDialog
{
    Q_OBJECT
public:
    SaveDialog(const QList<Camera> &cams, const QList<int> &chosen, const QDateTime &from,
               const QDateTime &to, const QString &folder, QWidget *parent);
    ~SaveDialog() override;
    static QString folderName(const QString &title, const QDate &day);
    static QString pictureName(const QString &camera, const QDateTime &when);
    static QString fileName(const Camera &cam, const QDateTime &from, const QDateTime &to);
    QLineEdit *titleEdit() const { return m_title; }
    void setReady(const QDeadlineTimer &at) { m_ready = at; } // the device needs until then to write down what just happened
    void begin();

signals:
    void saved(const QString &folder, const QString &warning);

protected:
    void reject() override;

private:
    void check();
    QList<Camera> m_cams;
    QString m_base;
    QLineEdit *m_title;
    QDateTimeEdit *m_from, *m_to;
    QList<QCheckBox *> m_boxes;
    QPlainTextEdit *m_notes;
    QLabel *m_status;
    QProgressBar *m_progress;
    QPushButton *m_save;
    QDeadlineTimer m_ready{0};
    std::shared_ptr<std::atomic<bool>> m_cancel;
};
