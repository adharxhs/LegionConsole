#pragma once

#include <QWidget>

class QListWidget;
class QLabel;
class QStackedWidget;

class ConsoleNavigation final : public QWidget {
public:
    explicit ConsoleNavigation(QWidget *parent = nullptr);
    int addPage(QWidget *page, const QString &name, const QString &icon, bool showTitle = true);
    void showPage(int index);
    void setDeviceContext(const QString &device, const QString &source);

private:
    QListWidget *navigation_;
    QStackedWidget *pages_;
    QLabel *device_;
    QLabel *source_;
};
