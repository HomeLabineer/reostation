// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Keeps the screen on while a window shows live video or a playing recording in full screen. Neither Qt nor
// libmpv does that for a video drawn into a window of ours. The desktop ends it by itself if we are gone.
#pragma once
#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QVariantMap>
#include <QWidget>

class QTimer;

class KeepAwake : public QObject
{
    Q_OBJECT
public:
    explicit KeepAwake(QObject *parent = nullptr);
    ~KeepAwake() override;
    void watch(QWidget *window); // one more
    bool wanted() const { return m_wanted; }
    bool on() const { return m_by != Nobody; } // the desktop has agreed

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private slots:
    void answered(uint response, const QVariantMap &);

private:
    enum By { Nobody, Portal, ScreenSaver }; // who keeps it on; also the order in which they are asked
    void look();
    void ask(By by);
    void refused(By by, const QString &why);
    void release();
    void listen(bool on);

    QList<QPointer<QWidget>> m_windows;
    QTimer *m_look, *m_again;
    bool m_wanted = false, m_soon = false;
    By m_by = Nobody, m_asking = Nobody;
    QElapsedTimer m_unseen; // since it seems that nothing of the window can be seen
    int m_serial = 0; // of the question whose answer counts
    QString m_request; // the portal's name for it
    uint m_cookie = 0; // the other one's
};
