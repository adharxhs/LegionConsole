#include "history.h"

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

constexpr qint64 minute = 60000;
constexpr qint64 hour = 60 * minute;
constexpr qint64 day = 24 * hour;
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
    Qt::PenStyle style;
    const char *darkColor;
    const char *lightColor;
};

constexpr std::array series{
    Series{legion::CpuUsage, QT_TRANSLATE_NOOP("HistoryPage", "CPU usage"), Usage, Qt::SolidLine, "#60a5fa", "#416786"},
    Series{legion::CpuTemperature, QT_TRANSLATE_NOOP("HistoryPage", "CPU temperature"), Temperature, Qt::DashLine, "#fbbf61", "#8d592f"},
    Series{legion::PrimaryGpuUsage, QT_TRANSLATE_NOOP("HistoryPage", "GPU usage"), Usage, Qt::DotLine, "#32d9b9", "#367267"},
    Series{legion::GpuTemperature, QT_TRANSLATE_NOOP("HistoryPage", "GPU temperature"), Temperature, Qt::DashDotLine, "#ff82a7", "#97546a"},
    Series{legion::FanSpeed, QT_TRANSLATE_NOOP("HistoryPage", "Fan 1"), Speed, Qt::DashDotDotLine, "#c1a4fd", "#705e8c"},
    Series{legion::SecondFanSpeed, QT_TRANSLATE_NOOP("HistoryPage", "Fan 2"), Speed, Qt::CustomDashLine, "#a7d96b", "#61703f"},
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
        // Leave room before the first sample without filling a fresh session with empty time.
        if (!points_.empty())
            start_ = std::max(start_, points_.front().time - 3000);
        if (inspection_ && (*inspection_ < start_ || *inspection_ > end_))
            inspection_.reset();
        updateReadout();
        update();
    }

protected:
    void showEvent(QShowEvent *event) override
    {
        QWidget::showEvent(event);
        updateSwatches();
        reload();
    }

    void changeEvent(QEvent *event) override
    {
        QWidget::changeEvent(event);
        if (event->type() == QEvent::PaletteChange && isVisible())
            updateSwatches();
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        const auto area = plotArea();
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
        const auto area = plotArea();
        if (area.width() <= 0 || area.height() <= 0 || end_ <= start_)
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
        high[Speed] = std::ceil(high[Speed] / 500) * 500;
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
            const auto tickValue = [&](Scale scale) { return qRound(low[scale] + (high[scale] - low[scale]) * fraction); };
            painter.setPen(grid);
            painter.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
            painter.setPen(foreground);
            QStringList labels;
            if (visible[Usage])
                labels.append(tr("%1%").arg(tickValue(Usage)));
            if (visible[Temperature])
                labels.append(tr("%1 °C").arg(tickValue(Temperature)));
            painter.drawText(QRectF(0, y - 9, area.left() - 8, 18), Qt::AlignRight | Qt::AlignVCenter, labels.join(" · "));
            if (visible[Speed])
                painter.drawText(QRectF(area.right() + 8, y - 9, 64, 18), Qt::AlignVCenter,
                                 tr("%1 RPM").arg(tickValue(Speed)));
        }

        const auto duration = end_ - start_;
        const int divisions = area.width() < 420 || duration < 15000 ? 2 : 4;
        for (int tick = 0; tick <= divisions; ++tick) {
            const auto time = start_ + (end_ - start_) * tick / divisions;
            const auto x = xAt(time);
            const auto format = duration <= minute ? QStringLiteral("HH:mm:ss")
                : duration > 12 * hour ? QStringLiteral("MMM d HH:mm") : QStringLiteral("HH:mm");
            painter.setPen(grid);
            painter.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
            painter.setPen(foreground);
            painter.drawText(QRectF(x - 42, area.bottom() + 5, 84, 20), Qt::AlignCenter,
                             tick == divisions ? tr("Now") : QDateTime::fromMSecsSinceEpoch(time).toString(format));
        }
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

    QRectF plotArea() const { return QRectF(rect()).adjusted(105, 12, -72, -31); }

    QPen seriesPen(std::size_t index) const
    {
        const auto &item = series[index];
        const bool dark = window()->palette().color(QPalette::Window).lightness() < 128;
        QPen pen(QColor(dark ? item.darkColor : item.lightColor), 2, item.style, Qt::FlatCap);
        if (item.style == Qt::CustomDashLine)
            pen.setDashPattern({7, 2, 2, 2});
        return pen;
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
        timestamp_.setText(point ? (inspection_ ? tr("Sample at %1") : tr("Latest sample at %1"))
                                       .arg(QDateTime::fromMSecsSinceEpoch(point->time).toString("MMM d, HH:mm:ss"))
                                 : tr("No samples in range"));
        for (std::size_t i = 0; i < series.size(); ++i) {
            const auto &item = series[i];
            const auto label = QCoreApplication::translate("HistoryPage", item.label);
            const auto value = point && point->values[i]
                ? tr("%1 %2").arg(*point->values[i], 0, 'g', 4).arg(QString::fromUtf8(units[item.metric]))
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
    range_->addItem(tr("Last minute"), minute);
    range_->addItem(tr("Last 5 minutes"), 5 * minute);
    range_->addItem(tr("Last 15 minutes"), hour / 4);
    range_->addItem(tr("Last hour"), hour);
    range_->addItem(tr("Last 6 hours"), 6 * hour);
    range_->addItem(tr("Last 24 hours"), day);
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
    timestamp->setObjectName("secondary");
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
        legend->addWidget(button, int(i % 2), int(i / 2));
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
    if (!database_.isOpen() || (now >= lastRecord_ && now - lastRecord_ < 10000))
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
