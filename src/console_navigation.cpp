#include "console_navigation.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QListWidget>
#include <QStackedWidget>
#include <QVBoxLayout>

ConsoleNavigation::ConsoleNavigation(QWidget *parent) : QWidget(parent)
{
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto *sidebar = new QFrame;
    sidebar->setObjectName("consoleSidebar");
    sidebar->setMinimumWidth(152);
    sidebar->setMaximumWidth(200);
    sidebar->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    auto *sidebarLayout = new QVBoxLayout(sidebar);
    sidebarLayout->setContentsMargins(10, 16, 10, 10);
    sidebarLayout->setSpacing(16);
    auto *brand = new QLabel(tr("Legion Console"));
    brand->setObjectName("consoleBrand");
    sidebarLayout->addWidget(brand);

    navigation_ = new QListWidget;
    navigation_->setObjectName("consoleNavigation");
    navigation_->setAccessibleName(tr("Console pages"));
    navigation_->setFrameShape(QFrame::NoFrame);
    navigation_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    navigation_->setUniformItemSizes(true);
    navigation_->setIconSize(QSize(18, 18));
    navigation_->setMinimumWidth(0);
    sidebarLayout->addWidget(navigation_, 1);
    layout->addWidget(sidebar);

    pages_ = new QStackedWidget;
    layout->addWidget(pages_, 1);
    connect(navigation_, &QListWidget::currentRowChanged, pages_, &QStackedWidget::setCurrentIndex);
}

void ConsoleNavigation::addPage(QWidget *page, const QString &name, const QString &icon)
{
    pages_->addWidget(page);
    page->setAccessibleName(name);
    auto *item = new QListWidgetItem(QIcon::fromTheme(icon), name, navigation_);
    item->setSizeHint(QSize(132, 40));
    if (navigation_->currentRow() < 0)
        navigation_->setCurrentRow(0);
}
