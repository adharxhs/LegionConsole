#include "history.h"
#include "graph_style.h"
#include "ui_format.h"

#include <QComboBox>
#include <QDateTime>
#include <QCoreApplication>
#include <QDir>
#include <QFileDialog>
#include <QFrame>
#include <QGridLayout>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QShowEvent>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSaveFile>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTextStream>
#include <QTimeZone>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <vector>

namespace {

constexpr qint64 second = 1000;
constexpr qint64 day = 86400 * second;
constexpr qint64 historyWriteInterval = 10 * second;
const std::array<const char *, legion::MetricCount> units{
    "%", "%", "%", "°C", "RPM", "%", "RPM", "RPM", "W", "°C", "%", "°C"
};
const std::array<const char *, legion::MetricCount> columns{
    "cpu_usage", "igpu_usage", "dgpu_usage", "cpu_temperature", "fan_speed", "battery_charge",
    "fan_2_speed", "fan_3_speed", "battery_power", "battery_temperature", "primary_gpu_usage", "gpu_temperature"
};

enum Scale { Usage, Temperature, Speed };

struct Series {
    legion::Metric metric;
    const char *label;
    Scale scale;
};

constexpr std::array series{
    Series{legion::CpuUsage, QT_TRANSLATE_NOOP("HistoryPage", "CPU usage"), Usage},
    Series{legion::CpuTemperature, QT_TRANSLATE_NOOP("HistoryPage", "CPU temperature"), Temperature},
    Series{legion::PrimaryGpuUsage, QT_TRANSLATE_NOOP("HistoryPage", "GPU usage"), Usage},
    Series{legion::GpuTemperature, QT_TRANSLATE_NOOP("HistoryPage", "GPU temperature"), Temperature},
    Series{legion::FanSpeed, QT_TRANSLATE_NOOP("HistoryPage", "Fan 1"), Speed},
    Series{legion::SecondFanSpeed, QT_TRANSLATE_NOOP("HistoryPage", "Fan 2"), Speed},
};

using SeriesButtons = std::array<QPushButton *, series.size()>;

}

class HistoryChart final : public QWidget {
public:
    HistoryChart(QSqlDatabase &database, QComboBox &range, QLabel &timestamp, SeriesButtons buttons)
        : database_(database), range_(range), timestamp_(timestamp), buttons_(buttons)
    {
        setObjectName("historyPlot");
        setMinimumHeight(230);
        setFocusPolicy(Qt::StrongFocus);
        setMouseTracking(true);
        setAccessibleName(tr("Combined telemetry chart"));
        setAccessibleDescription(tr("Use the left and right arrow keys to inspect samples."));
        for (auto *button : buttons_) {
            connect(button, &QPushButton::toggled, this, [this] {
                updateReadout();
                update();
            });
        }
        updateSwatches();
    }

    void reload()
    {
        if (!isVisible())
            return;
        points_.clear();
        end_ = QDateTime::currentMSecsSinceEpoch();
        start_ = end_ - range_.currentData().toLongLong();
        QStringList metricIds;
        for (const auto &item : series)
            metricIds.append(QString::number(item.metric));

        QSqlQuery query(database_);
        query.prepare(QStringLiteral("SELECT time, metric, value FROM samples "
                                     "WHERE time BETWEEN ? AND ? AND metric IN (%1) ORDER BY time")
                          .arg(metricIds.join(',')));
        query.addBindValue(start_);
        query.addBindValue(end_);
        loadFailed_ = !query.exec();
        while (!loadFailed_ && query.next()) {
            const auto metric = query.value(1).toUInt();
            const auto found = std::ranges::find_if(series, [metric](const auto &item) { return item.metric == metric; });
            if (found == series.end())
                continue;
            const auto time = query.value(0).toLongLong();
            if (points_.empty() || points_.back().time != time)
                points_.push_back({time, {}});
            const auto value = query.value(2);
            if (!value.isNull() && std::isfinite(value.toDouble()))
                points_.back().values[found - series.begin()] = value.toDouble();
        }
        if (inspection_ && (*inspection_ < start_ || *inspection_ > end_))
            inspection_.reset();
        updateReadout();
        update();
    }

protected:
    void changeEvent(QEvent *event) override
    {
        QWidget::changeEvent(event);
        if (event->type() == QEvent::PaletteChange)
            updateSwatches();
    }

    void showEvent(QShowEvent *event) override
    {
        QWidget::showEvent(event);
        reload();
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        const auto area = area_;
        if (area.contains(event->position()) && !points_.empty()) {
            const auto fraction = (event->position().x() - area.left()) / area.width();
            inspect(points_[closest(start_ + qRound64(fraction * (end_ - start_)))].time);
        } else {
            inspect({});
        }
    }

    void leaveEvent(QEvent *event) override
    {
        inspect({});
        QWidget::leaveEvent(event);
    }

    void keyPressEvent(QKeyEvent *event) override
    {
        if (event->key() == Qt::Key_Escape) {
            inspect({});
        } else if (!points_.empty() && (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right)) {
            auto index = closest(inspection_.value_or(points_.back().time));
            if (event->key() == Qt::Key_Left && index > 0)
                --index;
            else if (event->key() == Qt::Key_Right && index + 1 < points_.size())
                ++index;
            inspect(points_[index].time);
        } else {
            QWidget::keyPressEvent(event);
        }
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const auto foreground = palette().color(QPalette::Text);
        const auto grid = palette().color(QPalette::Mid);
        if (end_ <= start_)
            return;
        if (hasFocus()) {
            painter.setPen(QPen(window()->palette().color(QPalette::Highlight), 1));
            painter.drawRoundedRect(rect().adjusted(0, 0, -1, -1), 6, 6);
        }

        std::array<double, 3> low{};
        std::array<double, 3> high{100, 100, 1000};
        std::array<bool, 3> visible{};
        const auto anySelected = std::ranges::any_of(buttons_, &QPushButton::isChecked);
        bool hasReadings = false;
        for (std::size_t i = 0; i < series.size(); ++i) {
            if (!buttons_[i]->isChecked())
                continue;
            const auto scale = series[i].scale;
            visible[scale] = true;
            for (const auto &point : points_) {
                if (const auto value = point.values[i]) {
                    hasReadings = true;
                    low[scale] = std::min(low[scale], *value);
                    high[scale] = std::max(high[scale], *value);
                }
            }
        }
        low[Temperature] = std::floor(low[Temperature] / 20) * 20;
        high[Temperature] = std::ceil(high[Temperature] / 20) * 20;
        high[Speed] = std::ceil(high[Speed] / 1000) * 1000;
        const auto metrics = painter.fontMetrics();
        std::array<QString, 5> leftLabels, rightLabels;
        int leftMargin = 8, rightMargin = metrics.horizontalAdvance(tr("Now")) / 2 + 4;
        for (int tick = 0; tick <= 4; ++tick) {
            const auto value = [&](Scale scale) { return qRound(low[scale] + (high[scale] - low[scale]) * tick / 4); };
            QStringList labels;
            if (visible[Usage])
                labels.append(tr("%1%").arg(value(Usage)));
            if (visible[Temperature])
                labels.append(tr("%1 °C").arg(value(Temperature)));
            leftLabels[tick] = labels.join(" · ");
            if (visible[Speed])
                rightLabels[tick] = tr("%1 RPM").arg(value(Speed));
            leftMargin = std::max(leftMargin, metrics.horizontalAdvance(leftLabels[tick]) + 10);
            rightMargin = std::max(rightMargin, metrics.horizontalAdvance(rightLabels[tick]) + 10);
        }
        area_ = QRectF(rect()).adjusted(leftMargin, metrics.height() / 2.0 + 3,
                                       -rightMargin, -metrics.height() - 10);
        const auto area = area_;
        if (area.width() <= 0 || area.height() <= 0)
            return;
        const auto xAt = [&](qint64 time) {
            return area.left() + area.width() * (time - start_) / double(end_ - start_);
        };
        const auto position = [&](qint64 time, std::size_t i, double value) {
            const auto scale = series[i].scale;
            return QPointF(xAt(time), area.bottom() - area.height() * (value - low[scale]) / (high[scale] - low[scale]));
        };

        for (int tick = 0; tick <= 4; ++tick) {
            const double fraction = tick / 4.0;
            const double y = area.bottom() - area.height() * fraction;
            painter.setPen(grid);
            painter.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
            painter.setPen(foreground);
            painter.drawText(QRectF(0, y - metrics.height() / 2.0, area.left() - 8, metrics.height()),
                             Qt::AlignRight | Qt::AlignVCenter, leftLabels[tick]);
            painter.drawText(QRectF(area.right() + 8, y - metrics.height() / 2.0, rightMargin - 8, metrics.height()),
                             Qt::AlignLeft | Qt::AlignVCenter, rightLabels[tick]);
        }

        const auto duration = end_ - start_;
        const int divisions = area.width() < 570 ? 2 : 4;
        QList<QPair<double, QString>> timeTicks;
        for (int tick = 0; tick <= divisions; ++tick) {
            const auto time = start_ + duration * tick / divisions;
            const auto x = xAt(time);
            timeTicks.append({x, tick == divisions ? tr("Now")
                : formatClockTime(*window(), QDateTime::fromMSecsSinceEpoch(time),
                                  duration > 43200 * second, duration <= 60 * second)});
            painter.setPen(grid);
            painter.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
        }
        painter.setPen(foreground);
        drawHorizontalTickLabels(painter, area, width(), timeTicks);
        if (!hasReadings) {
            painter.drawText(area, Qt::AlignCenter, loadFailed_ ? tr("Could not read telemetry history")
                             : anySelected ? tr("No readings in this time range") : tr("Select a series to show its history"));
            return;
        }

        painter.setClipRect(area.adjusted(-3, -3, 3, 3));
        for (std::size_t i = 0; i < series.size(); ++i) {
            if (!buttons_[i]->isChecked())
                continue;
            painter.setPen(seriesPen(i));
            QPainterPath line;
            std::optional<qint64> previous;
            for (const auto &point : points_) {
                const auto value = point.values[i];
                if (!value) {
                    previous.reset();
                    continue;
                }
                const auto at = position(point.time, i, *value);
                if (previous && point.time - *previous <= 20000) {
                    line.lineTo(at);
                } else {
                    line.moveTo(at);
                    painter.drawEllipse(at, 1.5, 1.5);
                }
                previous = point.time;
            }
            painter.drawPath(line);
        }
        if (inspection_ && !points_.empty()) {
            const auto &point = points_[closest(*inspection_)];
            const auto x = xAt(point.time);
            painter.setPen(QPen(foreground, 1, Qt::DashLine));
            painter.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
            for (std::size_t i = 0; i < series.size(); ++i) {
                if (buttons_[i]->isChecked() && point.values[i]) {
                    painter.setPen(Qt::NoPen);
                    painter.setBrush(seriesPen(i).color());
                    painter.drawEllipse(position(point.time, i, *point.values[i]), 3, 3);
                }
            }
        }
    }

private:
    struct Sample {
        qint64 time;
        std::array<std::optional<double>, series.size()> values;
    };

    QRectF area_;

    QPen seriesPen(std::size_t index) const
    {
        return telemetrySeriesPen(index);
    }

    std::size_t closest(qint64 time) const
    {
        const auto next = std::ranges::lower_bound(points_, time, {}, &Sample::time);
        if (next == points_.end())
            return points_.size() - 1;
        if (next != points_.begin() && time - (next - 1)->time < next->time - time)
            return next - points_.begin() - 1;
        return next - points_.begin();
    }

    void inspect(std::optional<qint64> time)
    {
        if (inspection_ == time)
            return;
        inspection_ = time;
        updateReadout();
        update();
    }

    void updateReadout()
    {
        const auto *point = points_.empty() ? nullptr : &points_[closest(inspection_.value_or(points_.back().time))];
        timestamp_.setText(point && inspection_
            ? formatClockTime(*window(), QDateTime::fromMSecsSinceEpoch(point->time), true) : QString());
        for (std::size_t i = 0; i < series.size(); ++i) {
            const auto &item = series[i];
            const auto label = QCoreApplication::translate("HistoryPage", item.label);
            const auto unit = QString::fromUtf8(units[item.metric]);
            const auto value = point && point->values[i]
                ? (unit == "%" ? formatPercent(*point->values[i]) : formatNumber(*point->values[i]) + " " + unit)
                : tr("—");
            auto *button = buttons_[i];
            button->setText(tr("%1  ·  %2").arg(label, value));
            button->setAccessibleName(tr("%1, %2").arg(label, value));
            button->setToolTip(button->isChecked() ? tr("Hide %1").arg(label) : tr("Show %1").arg(label));
        }
    }

    void updateSwatches()
    {
        for (std::size_t i = 0; i < series.size(); ++i) {
            QPixmap swatch(26, 14);
            swatch.fill(Qt::transparent);
            QPainter brush(&swatch);
            brush.setPen(seriesPen(i));
            brush.drawLine(0, 7, 26, 7);
            brush.end();
            buttons_[i]->setIcon(QIcon(swatch));
        }
    }

    QSqlDatabase &database_;
    QComboBox &range_;
    QLabel &timestamp_;
    SeriesButtons buttons_;
    std::vector<Sample> points_;
    std::optional<qint64> inspection_;
    qint64 start_ = 0;
    qint64 end_ = 0;
    bool loadFailed_ = false;
};

HistoryPage::HistoryPage(bool simulated, QWidget *parent)
    : QWidget(parent), database_(QSqlDatabase::addDatabase("QSQLITE", "telemetry-history"))
{
    const auto directory = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (simulated)
        database_.setDatabaseName(":memory:");
    else if (!directory.isEmpty() && QDir().mkpath(directory))
        database_.setDatabaseName(QDir(directory).filePath("telemetry.sqlite"));

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 20, 24, 24);
    range_ = new QComboBox(this);
    range_->setAccessibleName(tr("History time range"));
    for (const qint64 seconds : {60, 300, 900, 3600, 21600, 86400})
        range_->addItem(formatSeconds(seconds), seconds * second);
    auto *toolbar = new QHBoxLayout;
    toolbar->addWidget(new QLabel(tr("Time range")));
    toolbar->addWidget(range_);
    toolbar->addStretch();
    export_ = new QPushButton(tr("Export CSV"), this);
    export_->setAccessibleName(tr("Export selected range as CSV"));
    toolbar->addWidget(export_);
    layout->addLayout(toolbar);

    auto *card = new QFrame;
    card->setObjectName("panel");
    auto *cardLayout = new QVBoxLayout(card);
    cardLayout->setContentsMargins(12, 12, 12, 12);
    auto *timestamp = new QLabel;
    timestamp->setObjectName("graphInspectionTime");
    timestamp->setMinimumHeight(timestamp->fontMetrics().height());
    cardLayout->addWidget(timestamp);
    auto *legend = new QGridLayout;
    SeriesButtons buttons{};
    for (std::size_t i = 0; i < buttons.size(); ++i) {
        auto *button = new QPushButton;
        button->setObjectName("historySeries");
        button->setCheckable(true);
        button->setChecked(true);
        button->setIconSize(QSize(26, 14));
        buttons[i] = button;
        legend->addWidget(button, int(i / 2), int(i % 2));
    }
    cardLayout->addLayout(legend);
    chart_ = new HistoryChart(database_, *range_, *timestamp, buttons);
    cardLayout->addWidget(chart_, 1);
    layout->addWidget(card, 1);
    status_ = new QLabel(simulated ? tr("Simulated samples for this session") : tr("Samples are retained for 24 hours"), this);
    status_->setObjectName("secondary");
    layout->addWidget(status_);

    bool ready = !database_.databaseName().isEmpty() && database_.open();
    if (ready) {
        QSqlQuery schema(database_);
        ready = schema.exec("CREATE TABLE IF NOT EXISTS samples (time INTEGER, metric INTEGER, "
                            "value REAL, status INTEGER, PRIMARY KEY(metric, time))")
            && schema.exec("CREATE INDEX IF NOT EXISTS samples_time ON samples (time)");
    }
    card->setVisible(ready);
    range_->setEnabled(ready);
    export_->setEnabled(ready);
    if (!ready) {
        database_.close();
        status_->setText(tr("Telemetry history could not be opened"));
    }
    connect(range_, &QComboBox::currentIndexChanged, chart_, &HistoryChart::reload);
    connect(export_, &QPushButton::clicked, this, &HistoryPage::exportCsv);
}

HistoryPage::~HistoryPage()
{
    delete chart_;
    database_ = QSqlDatabase();
    QSqlDatabase::removeDatabase("telemetry-history");
}

void HistoryPage::record(const legion::Snapshot &snapshot)
{
    const auto now = QDateTime::currentMSecsSinceEpoch();
    if (!database_.isOpen() || (now >= lastRecord_ && now - lastRecord_ < historyWriteInterval))
        return;

    if (!database_.transaction()) {
        status_->setText(tr("Could not save telemetry history"));
        return;
    }
    QSqlQuery insert(database_);
    insert.prepare("INSERT OR REPLACE INTO samples VALUES (?, ?, ?, ?)");
    bool saved = true;
    for (std::size_t i = 0; i < snapshot.size() && saved; ++i) {
        const auto reading = snapshot[i];
        if (((i == legion::IntegratedGpuUsage || i == legion::GpuUsage)
                && reading.status == legion::Status::Unsupported)
            || (i == legion::ThirdFanSpeed && (reading.status == legion::Status::Unsupported
                                               || reading.status == legion::Status::Missing)))
            continue;
        insert.bindValue(0, now);
        insert.bindValue(1, static_cast<int>(i));
        insert.bindValue(2, reading.status == legion::Status::Available ? QVariant(reading.value) : QVariant());
        insert.bindValue(3, static_cast<int>(reading.status));
        saved = insert.exec();
    }
    QSqlQuery prune(database_);
    prune.prepare("DELETE FROM samples WHERE time < ? OR time > ?");
    prune.addBindValue(now - day);
    prune.addBindValue(now);
    if (!saved || !prune.exec() || !database_.commit()) {
        database_.rollback();
        status_->setText(tr("Could not save telemetry history"));
        return;
    }
    lastRecord_ = now;
    chart_->reload();
}

void HistoryPage::exportCsv()
{
    const auto path = QFileDialog::getSaveFileName(this, tr("Export telemetry"), "telemetry.csv", tr("CSV (*.csv)"));
    if (path.isEmpty())
        return;
    QSaveFile file(path);
    QSqlQuery query(database_);
    const auto now = QDateTime::currentMSecsSinceEpoch();
    query.prepare("SELECT time, metric, value, status FROM samples WHERE time BETWEEN ? AND ? ORDER BY time, metric");
    query.addBindValue(now - range_->currentData().toLongLong());
    query.addBindValue(now);
    if (!query.exec() || !file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        status_->setText(tr("Could not export telemetry history"));
        return;
    }
    QTextStream out(&file);
    out << "timestamp_utc,metric,unit,value,status\n";
    constexpr std::array<const char *, 4> states{"available", "missing", "unsupported", "stale"};
    while (query.next()) {
        const auto metric = query.value(1).toInt();
        const auto state = query.value(3).toInt();
        if (metric < 0 || metric >= legion::MetricCount || state < 0 || state >= int(states.size()))
            continue;
        out << QDateTime::fromMSecsSinceEpoch(query.value(0).toLongLong(), QTimeZone::UTC).toString(Qt::ISODateWithMs)
            << ',' << columns[metric] << ',' << units[metric] << ',' << query.value(2).toString()
            << ',' << states[state] << '\n';
    }
    out.flush();
    if (out.status() != QTextStream::Ok || !file.commit())
        status_->setText(tr("Could not export telemetry history"));
    else
        status_->setText(tr("Telemetry history exported"));
}
