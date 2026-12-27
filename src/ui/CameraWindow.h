// One camera in a window of its own.
#pragma once
#include "LiveView.h"

class CameraWindow : public QWidget
{
    Q_OBJECT
public:
    explicit CameraWindow(const Camera &cam);
    LiveView *live() const { return m_live; }
    void setCamera(const Camera &cam);

protected:
    void closeEvent(QCloseEvent *e) override;
    void changeEvent(QEvent *e) override;
    void enterEvent(QEnterEvent *e) override;
    void leaveEvent(QEvent *e) override;

private:
    void apply();
    LiveView *m_live;
};
