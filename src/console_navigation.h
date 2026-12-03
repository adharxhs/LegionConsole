#pragma once

#include <QWidget>

class QListWidget;
class QStackedWidget;

class ConsoleNavigation final : public QWidget {
public:
    explicit ConsoleNavigation(QWidget *parent = nullptr);
    int addPage(QWidget *page, const QString &name, const QString &icon, bool showTitle = true);
    void showPage(int index);

private:
    QListWidget *navigation_;
    QStackedWidget *pages_;
};
