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
    sidebarLayout->setContentsMargins(12, 18, 12, 12);
    sidebarLayout->setSpacing(18);
    auto *identity = new QHBoxLayout;
    identity->setSpacing(8);
    auto *mark = new QLabel;
    mark->setPixmap(QIcon(QStringLiteral(":/icons/app.svg")).pixmap(QSize(32, 32), devicePixelRatioF()));
    mark->setAlignment(Qt::AlignCenter);
    mark->setFixedSize(32, 32);
    identity->addWidget(mark);
    auto *brand = new QLabel(tr("Legion Console"));
    brand->setObjectName("consoleBrand");
    identity->addWidget(brand, 1);
    sidebarLayout->addLayout(identity);

    navigation_ = new QListWidget;
    navigation_->setObjectName("consoleNavigation");
    navigation_->setAccessibleName(tr("Console pages"));
    navigation_->setFrameShape(QFrame::NoFrame);
    navigation_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    navigation_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    navigation_->setUniformItemSizes(true);
    navigation_->setIconSize(QSize(18, 18));
    navigation_->setMinimumWidth(0);
    sidebarLayout->addWidget(navigation_, 1);

    auto *context = new QFrame;
    context->setObjectName("consoleDevice");
    auto *contextLayout = new QVBoxLayout(context);
    contextLayout->setContentsMargins(10, 9, 10, 9);
    contextLayout->setSpacing(4);
    device_ = new QLabel;
    device_->setObjectName("deviceName");
    device_->setTextFormat(Qt::PlainText);
    device_->setWordWrap(true);
    source_ = new QLabel;
    source_->setObjectName("deviceSource");
    source_->setTextFormat(Qt::PlainText);
    source_->setWordWrap(true);
    contextLayout->addWidget(device_);
    contextLayout->addWidget(source_);
    context->hide();
    sidebarLayout->addWidget(context);
    layout->addWidget(sidebar);

    pages_ = new QStackedWidget;
    layout->addWidget(pages_, 1);
    connect(navigation_, &QListWidget::currentRowChanged, pages_, &QStackedWidget::setCurrentIndex);
}

void ConsoleNavigation::setDeviceContext(const QString &device, const QString &source)
{
    device_->setText(device);
    source_->setText(source);
    source_->setVisible(!source.isEmpty());
    device_->parentWidget()->show();
}

int ConsoleNavigation::addPage(QWidget *page, const QString &name, const QString &icon, bool showTitle)
{
    page->setAccessibleName(name);
    if (showTitle) {
        auto *section = new QWidget;
        auto *layout = new QVBoxLayout(section);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);
        auto *title = new QLabel(name);
        title->setTextFormat(Qt::PlainText);
        title->setObjectName("pageHeading");
        layout->addWidget(title);
        layout->addWidget(page, 1);
        pages_->addWidget(section);
    } else {
        pages_->addWidget(page);
    }
    const auto pageIcon = icon.isEmpty() ? QIcon() : QIcon(QStringLiteral(":/icons/%1.svg").arg(icon));
    auto *item = new QListWidgetItem(pageIcon, name, navigation_);
    item->setSizeHint(QSize(132, 40));
    if (navigation_->currentRow() < 0)
        navigation_->setCurrentRow(0);
    return navigation_->row(item);
}

void ConsoleNavigation::showPage(int index)
{
    navigation_->setCurrentRow(index);
    navigation_->setFocus();
}
