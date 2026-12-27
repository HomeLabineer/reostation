// What this is, where to find it, and whose work it stands on.
#pragma once
#include <QWidget>

class AboutPage : public QWidget
{
    Q_OBJECT
public:
    explicit AboutPage(QWidget *parent = nullptr);

signals:
    void reportRequested();

private:
    void showLicences();
};
