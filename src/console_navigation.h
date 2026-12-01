#pragma once

#include <QWidget>

class QListWidget;
class QStackedWidget;

class ConsoleNavigation final : public QWidget {
public:
    explicit ConsoleNavigation(QWidget *parent = nullptr);
    void addPage(QWidget *page, const QString &name, const QString &icon);

private:
    QListWidget *navigation_;
    QStackedWidget *pages_;
};
