#include "fan_page.h"

#include <QHeaderView>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QtConcurrentRun>

class FanPreview final : public QWidget {
public:
    explicit FanPreview(QWidget *parent = nullptr) : QWidget(parent)
    {
        setMinimumHeight(190);
        setAccessibleName(tr("Fan PWM by upper CPU temperature"));
    }

    void setPoints(std::vector<legion::FanCurvePoint> points)
    {
        points_ = std::move(points);
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const auto area = QRectF(rect()).adjusted(38, 16, -22, -26);
        painter.setPen(palette().color(QPalette::Mid));
        painter.drawRect(area);
        painter.setPen(palette().color(QPalette::Text));
        painter.drawText(QPointF(0, area.top() + 5), "255");
        painter.drawText(QPointF(0, area.bottom()), "0");
        painter.drawText(QPointF(area.left(), area.bottom() + 18), "0 °C");
        painter.drawText(QRectF(0, area.bottom(), width(), 22), Qt::AlignRight, "127 °C");
        const bool dark = palette().color(QPalette::Window).lightness() < 128;
        const std::array colors{QColor(dark ? "#81e0d3" : "#00796f"),
                                QColor(dark ? "#ffaa79" : "#ab420d")};
        for (std::size_t fan = 0; fan < colors.size(); ++fan) {
            painter.setPen(QPen(QColor(colors[fan]), 2));
            std::optional<QPointF> prior;
            for (const auto &point : points_) {
                if (!point.pwm[fan] || !point.upper[0]) {
                    prior.reset();
                    continue;
                }
                const QPointF current(area.left() + area.width() * *point.upper[0] / 127,
                                      area.bottom() - area.height() * *point.pwm[fan] / 255);
                if (prior)
                    painter.drawLine(*prior, current);
                painter.drawEllipse(current, 2, 2);
                prior = current;
            }
        }
    }

private:
    std::vector<legion::FanCurvePoint> points_;
};

FanPage::FanPage(bool simulated, QWidget *parent) : QWidget(parent), simulated_(simulated)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 20, 24, 24);
    status_ = new QLabel(tr("Read the active fan curve from the driver."));
    status_->setWordWrap(true);
    layout->addWidget(status_);
    refresh_ = new QPushButton(tr("Read fan curve"));
    layout->addWidget(refresh_, 0, Qt::AlignLeft);

    preview_ = new FanPreview;
    layout->addWidget(preview_);
    table_ = new QTableWidget(0, 8);
    table_->setHorizontalHeaderLabels({tr("Fan 1 PWM"), tr("Fan 2 PWM"), tr("CPU upper °C"),
        tr("CPU lower °C"), tr("GPU upper °C"), tr("GPU lower °C"), tr("IC upper °C"), tr("IC lower °C")});
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setAlternatingRowColors(true);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table_->setAccessibleName(tr("Active fan curve points"));
    layout->addWidget(table_, 1);
    preview_->hide();
    table_->hide();

    connect(refresh_, &QPushButton::clicked, this, &FanPage::refresh);
    connect(&watcher_, &QFutureWatcherBase::finished, this, [this] {
        showCurve(watcher_.result());
        refresh_->setEnabled(true);
    });
}

FanPage::~FanPage()
{
    watcher_.waitForFinished();
}

void FanPage::refresh()
{
    refresh_->setEnabled(false);
    status_->setText(tr("Reading fan curve…"));
    const bool simulated = simulated_;
    watcher_.setFuture(QtConcurrent::run([simulated] {
        if (!simulated)
            return legion::readFanCurve();

        std::vector<legion::FanCurvePoint> points;
        for (int i = 0; i < 7; ++i) {
            const int temp = 35 + i * 10;
            points.push_back({{i * 40, i * 37}, {temp, temp - 3, {}}, {temp - 4, temp - 7, {}}});
        }
        return points;
    }));
}

void FanPage::showCurve(const std::vector<legion::FanCurvePoint> &points)
{
    status_->setText(points.empty() ? tr("The driver did not report a complete active fan curve.")
        : simulated_ ? tr("Simulated curve · Fan 1 teal · Fan 2 orange")
                     : tr("Active curve · Read only · Fan 1 teal · Fan 2 orange"));
    preview_->setPoints(points);
    preview_->setVisible(!points.empty());
    table_->setVisible(!points.empty());
    table_->setRowCount(int(points.size()));
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto &point = points[i];
        const std::array values{point.pwm[0], point.pwm[1], point.upper[0], point.lower[0],
            point.upper[1], point.lower[1], point.upper[2], point.lower[2]};
        for (std::size_t column = 0; column < values.size(); ++column) {
            table_->setItem(int(i), int(column), new QTableWidgetItem(
                values[column] ? QString::number(*values[column]) : QStringLiteral("—")));
        }
    }
}
