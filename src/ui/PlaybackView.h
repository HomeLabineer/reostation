#pragma once
#include "Recordings.h"
#include <QDate>
#include <QWidget>
#include <memory>

class MpvWidget;
class QCalendarWidget;
class QComboBox;
class QLabel;
class QListWidget;
class QPushButton;
class QToolButton;
class RecordingFeed;
class Timeline;

class PlaybackView : public QWidget
{
    Q_OBJECT
public:
    explicit PlaybackView(QWidget *parent = nullptr);
    ~PlaybackView() override;
    void setDevice(const bc::Endpoint &ep, const QList<Camera> &cams);
    void showCamera(int channel);
    void goTo(const QDateTime &t);
    void leave(); // stops the download when the page is hidden
    QDateTime now() const { return m_now; }
    int channel() const { return m_cam.channel; }
    int detectionCount() const { return int(m_detections.size()); }
    bool hasPicture() const;
    bool audible() const;
    void toggleMute();
    MpvWidget *video() const { return m_video; }
    void clipRange(QDateTime &from, QDateTime &to) const;
    void selectRange(const QDateTime &a, const QDateTime &b);

signals:
    void saveRequested(int channel, const QDateTime &from, const QDateTime &to);
    void message(const QString &text);

protected:
    void keyPressEvent(QKeyEvent *) override;

private:
    void loadDay(const QDate &day);
    void loadDetections();
    void cancelSearch();
    void loadMonth(int year, int month);
    void fillEvents();
    void togglePause();
    void step(int seconds);
    void jumpEvent(int direction);
    int kindMask() const;

    bc::Endpoint m_ep;
    QByteArray m_cert;
    QList<Camera> m_cams;
    Camera m_cam;
    QDate m_day;
    QDateTime m_now, m_markIn;
    QList<Detection> m_detections;
    int m_request = 0;
    struct Search;
    std::shared_ptr<Search> m_search; // set while a search for detections is running
    bool m_searchWaiting = false;

    MpvWidget *m_video;
    RecordingFeed *m_feed;
    Timeline *m_timeline;
    QCalendarWidget *m_calendar;
    QListWidget *m_events;
    QLabel *m_clock, *m_eventTitle;
    QToolButton *m_play, *m_mute;
    QComboBox *m_speed, *m_quality;
    QPushButton *m_save;
    QList<QToolButton *> m_filters;
};
