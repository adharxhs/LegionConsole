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
#include <QSqlDatabase>
#include <QSignalBlocker>
#include <functional>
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

struct ChartSample {
    qint64 time;
    std::array<legion::Value, series.size()> values;
};
using MonitorFrames = std::vector<std::pair<qint64, LiveHistory::Readings>>;

bool persistedMetric(const QString &key)
{
    return key == "cpu/total" || key == "cpu/temp" || key.startsWith("ram/") ||
        key.startsWith("swap/") || key.startsWith("gpu/") || key.startsWith("fan/") ||
        key.startsWith("net/") || key.startsWith("disk/");
}

QString csvField(QString field)
{
    field.replace('"', "\"\"");
    return '"' + field + '"';
}

QString monitorUnit(const QString &key)
{
    if (key.endsWith("/used"))
        return QStringLiteral("GiB");
    if (key.endsWith("/temp") || key.endsWith("/temperature"))
        return QStringLiteral("°C");
    if (key.startsWith("fan/"))
        return QStringLiteral("RPM");
    if (key.endsWith("/reads") || key.endsWith("/writes"))
        return QStringLiteral("ops/s");
    if (key.startsWith("net/") || (key.startsWith("disk/") && !key.endsWith("/active")))
        return QStringLiteral("MiB/s");
    return QStringLiteral("%");
}

QString monitorLabel(const QString &key)
{
    const auto tr = [](const char *text) { return QCoreApplication::translate("HistoryPage", text); };
    if (key == "cpu/total") return tr("CPU utilization");
    if (key == "cpu/temp") return tr("CPU temperature");
    if (key == "ram/percent") return tr("RAM utilization");
    if (key == "ram/used") return tr("RAM used");
    if (key == "swap/percent") return tr("Swap utilization");
    const auto parts = key.split('/');
    if (parts.value(0) == "fan")
        return tr("Fan %1 speed").arg(parts.value(1));
    if (parts.value(0) == "gpu")
        return (parts.back() == "temperature" ? tr("GPU %1 temperature") : tr("GPU %1 utilization")).arg(parts.value(1));
    if (parts.value(0) == "net")
        return (parts.back() == "tx" ? tr("%1 upload") : tr("%1 download")).arg(parts.value(1));
    if (parts.value(0) == "disk") {
        const auto device = parts.value(1) == "total" ? tr("All drives") : parts.value(2);
        if (parts.back() == "read") return tr("%1 read throughput").arg(device);
        if (parts.back() == "write") return tr("%1 write throughput").arg(device);
        if (parts.back() == "reads") return tr("%1 read operations").arg(device);
        if (parts.back() == "writes") return tr("%1 write operations").arg(device);
        if (parts.back() == "active") return tr("%1 active time").arg(device);
    }
    return key;
}

class HistoryStore final : public QObject {
public:
    bool open(const QString &path)
    {
        if (path.isEmpty())
            return false;
        name_ = QStringLiteral("legion-history-%1").arg(quintptr(this));
        database_ = QSqlDatabase::addDatabase("QSQLITE", name_);
        database_.setDatabaseName(path);
        if (!database_.open())
            return false;
        const bool ready = [&] {
            QSqlQuery query(database_);
            // SQLite reuses pages released by the retention delete.
            return query.exec("PRAGMA max_page_count=65536") &&
                query.exec("CREATE TABLE IF NOT EXISTS samples (time INTEGER, metric INTEGER, "
                           "value REAL, status INTEGER, PRIMARY KEY(metric, time))") &&
                query.exec("CREATE INDEX IF NOT EXISTS samples_time ON samples (time)") &&
                query.exec("CREATE TABLE IF NOT EXISTS monitor_samples (metric TEXT, time INTEGER, value REAL, "
                           "PRIMARY KEY(metric, time)) WITHOUT ROWID") &&
                query.exec("CREATE INDEX IF NOT EXISTS monitor_samples_time ON monitor_samples (time)");
        }();
        if (!ready)
            database_.close();
        return ready;
    }

    ~HistoryStore() override
    {
        if (!name_.isEmpty()) {
            database_ = QSqlDatabase();
            QSqlDatabase::removeDatabase(name_);
        }
    }

    bool record(qint64 now, const std::optional<legion::Snapshot> &snapshot, const MonitorFrames &frames)
    {
        if (!database_.isOpen() || !database_.transaction())
            return false;
        const bool saved = [&] {
            for (const auto *statement : {"DELETE FROM samples WHERE time < ? OR time > ?",
                                          "DELETE FROM monitor_samples WHERE time < ? OR time > ?"}) {
                QSqlQuery prune(database_);
                if (!prune.prepare(statement))
                    return false;
                prune.addBindValue(now - day);
                prune.addBindValue(now);
                if (!prune.exec())
                    return false;
            }
            if (snapshot) {
                QSqlQuery insert(database_);
                if (!insert.prepare("INSERT OR REPLACE INTO samples VALUES (?, ?, ?, ?)"))
                    return false;
                for (std::size_t i = 0; i < snapshot->size(); ++i) {
                    const auto reading = (*snapshot)[i];
                    if (((i == legion::IntegratedGpuUsage || i == legion::GpuUsage)
                            && reading.status == legion::Status::Unsupported)
                        || (i == legion::ThirdFanSpeed && (reading.status == legion::Status::Unsupported
                                                           || reading.status == legion::Status::Missing)))
                        continue;
                    insert.bindValue(0, now);
                    insert.bindValue(1, int(i));
                    insert.bindValue(2, reading.status == legion::Status::Available ? QVariant(reading.value) : QVariant());
                    insert.bindValue(3, int(reading.status));
                    if (!insert.exec())
                        return false;
                }
            }
            QSqlQuery insert(database_);
            if (!insert.prepare("INSERT OR REPLACE INTO monitor_samples VALUES (?, ?, ?)"))
                return false;
            for (const auto &[time, readings] : frames) {
                for (const auto &[key, value] : readings) {
                    insert.bindValue(0, key);
                    insert.bindValue(1, time);
                    insert.bindValue(2, value && std::isfinite(*value) ? QVariant(*value) : QVariant());
                    if (!insert.exec())
                        return false;
                }
            }
            return true;
        }();
        if (saved && database_.commit())
            return true;
        database_.rollback();
        return false;
    }

    std::optional<std::vector<ChartSample>> chart(qint64 from, qint64 to)
    {
        QStringList metricIds;
        for (const auto &item : series)
            metricIds.append(QString::number(item.metric));
        QSqlQuery query(database_);
        query.prepare(QStringLiteral("SELECT time, metric, value FROM samples "
                                     "WHERE time BETWEEN ? AND ? AND metric IN (%1) ORDER BY time")
                          .arg(metricIds.join(',')));
        query.addBindValue(from);
        query.addBindValue(to);
        if (!query.exec())
            return {};
        std::vector<ChartSample> points;
        while (query.next()) {
            const auto metric = query.value(1).toUInt();
            const auto found = std::ranges::find_if(series, [metric](const auto &item) { return item.metric == metric; });
            if (found == series.end())
                continue;
            const auto time = query.value(0).toLongLong();
            if (points.empty() || points.back().time != time)
                points.push_back({time, {}});
            points.back().values[found - series.begin()] = number(query.value(2));
        }
        return points;
    }

    std::map<QString, LiveHistory::Points> recent(qint64 now)
    {
        QSqlQuery query(database_);
        query.prepare("SELECT metric, time, value FROM monitor_samples WHERE time BETWEEN ? AND ? ORDER BY time");
        query.addBindValue(now - 300 * second);
        query.addBindValue(now);
        std::map<QString, LiveHistory::Points> readings;
        if (query.exec()) {
            while (query.next())
                readings[query.value(0).toString()].push_back({query.value(1).toLongLong(), number(query.value(2))});
        }
        return readings;
    }

    QStringList metrics(qint64 from, qint64 to)
    {
        QSqlQuery query(database_);
        query.prepare("SELECT DISTINCT metric FROM monitor_samples WHERE time BETWEEN ? AND ? ORDER BY metric");
        query.addBindValue(from);
        query.addBindValue(to);
        QStringList result;
        if (query.exec()) {
            while (query.next())
                result << query.value(0).toString();
        }
        return result;
    }

    LiveHistory::Points metric(const QString &key, qint64 from, qint64 to)
    {
        QSqlQuery query(database_);
        query.prepare("SELECT time, value FROM monitor_samples WHERE metric = ? AND time BETWEEN ? AND ? ORDER BY time");
        query.addBindValue(key);
        query.addBindValue(from);
        query.addBindValue(to);
        LiveHistory::Points output;
        if (!query.exec())
            return output;
        // Keep first, minimum, maximum and last readings per pixel-sized time bucket.
        // Start a fresh bucket at missing readings or interruptions so lines keep their gaps.
        std::vector<LiveHistory::Point> bucket;
        const qint64 span = std::max<qint64>(1000, (to - from) / 600);
        const auto flush = [&] {
            if (bucket.empty())
                return;
            auto min = bucket.front(), max = bucket.front();
            for (const auto &point : bucket) {
                if (point.value < min.value) min = point;
                if (point.value > max.value) max = point;
            }
            std::array points{bucket.front(), min, max, bucket.back()};
            std::ranges::sort(points, {}, &LiveHistory::Point::time);
            for (const auto &point : points)
                if (output.empty() || output.back().time != point.time)
                    output.push_back(point);
            bucket.clear();
        };
        std::optional<qint64> last;
        while (query.next()) {
            LiveHistory::Point point{query.value(0).toLongLong(), number(query.value(1))};
            if (last && point.time - *last > 12000) {
                flush();
                if (!output.empty() && output.back().value)
                    output.push_back({*last + 1, {}});
            }
            last = point.time;
            if (!bucket.empty() && (!point.value ||
                (point.time - from) / span != (bucket.front().time - from) / span))
                flush();
            if (point.value)
                bucket.push_back(point);
            else if (output.empty() || output.back().value)
                output.push_back(point);
        }
        flush();
        return output;
    }

    bool exportCsv(const QString &path, qint64 from, qint64 to)
    {
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
            return false;
        QTextStream out(&file);
        out << "timestamp_utc,metric,unit,value,status\n";
        constexpr std::array<const char *, 4> states{"available", "missing", "unsupported", "stale"};
        for (const bool monitoring : {false, true}) {
            QSqlQuery query(database_);
            query.prepare(monitoring
                ? "SELECT time, metric, value, CASE WHEN value IS NULL THEN 1 ELSE 0 END FROM monitor_samples WHERE time BETWEEN ? AND ? ORDER BY time, metric"
                : "SELECT time, metric, value, status FROM samples WHERE time BETWEEN ? AND ? ORDER BY time, metric");
            query.addBindValue(from);
            query.addBindValue(to);
            if (!query.exec())
                return false;
            while (query.next()) {
                const auto state = query.value(3).toInt();
                const auto id = query.value(1).toInt();
                if ((!monitoring && (id < 0 || id >= legion::MetricCount)) || state < 0 || state >= int(states.size()))
                    continue;
                const auto metric = monitoring ? query.value(1).toString() : QString::fromLatin1(columns[id]);
                const auto unit = monitoring ? monitorUnit(metric) : QString::fromUtf8(units[id]);
                out << QDateTime::fromMSecsSinceEpoch(query.value(0).toLongLong(), QTimeZone::UTC).toString(Qt::ISODateWithMs)
                    << ',' << csvField(metric) << ',' << csvField(unit) << ',' << query.value(2).toString()
                    << ',' << states[state] << '\n';
            }
        }
        out.flush();
        return out.status() == QTextStream::Ok && file.commit();
    }

private:
    static legion::Value number(const QVariant &value)
    {
        return !value.isNull() && std::isfinite(value.toDouble()) ? legion::Value{value.toDouble()} : legion::Value{};
    }

    QString name_;
    QSqlDatabase database_;
};

class HistoryChart final : public QWidget {
public:
    HistoryChart(QLabel &timestamp, SeriesButtons buttons, std::function<void()> reload)
        : timestamp_(timestamp), buttons_(buttons), reload_(std::move(reload))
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

    void setSamples(qint64 from, qint64 to, std::optional<std::vector<ChartSample>> points)
    {
        start_ = from;
        end_ = to;
        loadFailed_ = !points;
        points_ = std::move(points).value_or(std::vector<ChartSample>{});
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
        reload_();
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
    QRectF area_;

    QPen seriesPen(std::size_t index) const
    {
        return telemetrySeriesPen(index);
    }

    std::size_t closest(qint64 time) const
    {
        const auto next = std::ranges::lower_bound(points_, time, {}, &ChartSample::time);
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

    QLabel &timestamp_;
    SeriesButtons buttons_;
    std::vector<ChartSample> points_;
    std::function<void()> reload_;
    std::optional<qint64> inspection_;
    qint64 start_ = 0;
    qint64 end_ = 0;
    bool loadFailed_ = false;
};

HistoryPage::HistoryPage(bool simulated, QWidget *parent, LiveHistory *recent, const QString &databasePath)
    : QWidget(parent), store_(new HistoryStore)
{
    const auto directory = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    QString path = databasePath;
    if (path.isEmpty() && simulated)
        path = QStringLiteral(":memory:");
    else if (path.isEmpty() && !directory.isEmpty() && QDir().mkpath(directory))
        path = QDir(directory).filePath("telemetry.sqlite");

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 20, 24, 24);
    range_ = new QComboBox(this);
    range_->setAccessibleName(tr("History time range"));
    for (const qint64 seconds : {60, 300, 900, 3600, 21600, 86400})
        range_->addItem(formatSeconds(seconds), seconds * second);
    auto *toolbar = new QHBoxLayout;
    toolbar->addWidget(new QLabel(tr("Time range")));
    toolbar->addWidget(range_);
    metric_ = new QComboBox;
    metric_->setAccessibleName(tr("History metric"));
    metric_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    metric_->setMinimumContentsLength(18);
    metric_->addItem(tr("Combined CPU, GPU and fans"));
    toolbar->addWidget(metric_, 1);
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
    chart_ = new HistoryChart(*timestamp, buttons, [this] { reload(); });
    cardLayout->addWidget(chart_, 1);
    layout->addWidget(card, 1);
    archiveGraph_ = new LiveGraph(archive_, tr("Recorded monitoring history"), {{tr("Reading"), {}}}, 0, false, true);
    archiveGraph_->useLatestRecordedValue();
    layout->addWidget(archiveGraph_, 1);
    archiveGraph_->hide();
    status_ = new QLabel(simulated ? tr("Simulated samples for this session") : tr("Samples are retained for 24 hours"), this);
    status_->setObjectName("secondary");
    layout->addWidget(status_);

    range_->setEnabled(false);
    metric_->setEnabled(false);
    export_->setEnabled(false);
    connect(range_, &QComboBox::currentIndexChanged, this, [this] { reload(); });
    connect(metric_, &QComboBox::currentIndexChanged, this, [this, card](int index) {
        archiveGraph_->setVisible(index > 0);
        card->setVisible(index == 0);
        if (index > 0)
            reload();
    });
    connect(export_, &QPushButton::clicked, this, &HistoryPage::exportCsv);
    store_->moveToThread(&worker_);
    connect(&worker_, &QThread::finished, store_, &QObject::deleteLater);
    worker_.start();
    QMetaObject::invokeMethod(store_, [this, recent, path] {
        const bool ready = store_->open(path);
        auto readings = ready && recent ? store_->recent(QDateTime::currentMSecsSinceEpoch())
                                        : std::map<QString, LiveHistory::Points>{};
        QMetaObject::invokeMethod(this, [this, recent, ready, readings = std::move(readings)] {
            ready_ = ready;
            if (recent)
                recent->restore(readings);
            range_->setEnabled(ready);
            metric_->setEnabled(ready);
            export_->setEnabled(ready);
            if (!ready)
                status_->setText(tr("Telemetry history could not be opened"));
            reload();
        });
    });
}

HistoryPage::~HistoryPage()
{
    // Drain accepted sample batches before closing the worker-owned database.
    QMetaObject::invokeMethod(store_, [this] {
        if (!pending_.empty())
            store_->record(QDateTime::currentMSecsSinceEpoch(), {}, pending_);
    }, Qt::BlockingQueuedConnection);
    worker_.quit();
    worker_.wait();
}

void HistoryPage::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    if (metric_->currentIndex() > 0)
        reload();
}

void HistoryPage::record(const legion::Snapshot &snapshot, LiveHistory::Readings monitor, qint64 timestamp)
{
    const auto now = timestamp > 0 ? timestamp : QDateTime::currentMSecsSinceEpoch();
    if (!monitor.empty() && (now < lastMonitor_ || now - lastMonitor_ >= 4500)) {
        std::erase_if(monitor, [](const auto &entry) { return !persistedMetric(entry.first); });
        QStringList present;
        for (const auto &[key, value] : monitor)
            present << key;
        for (const auto &key : lastMetrics_)
            monitor.try_emplace(key, std::nullopt);
        lastMetrics_ = std::move(present);
        pending_.emplace_back(now, std::move(monitor));
        lastMonitor_ = now;
    }
    if (now >= lastRecord_ && now - lastRecord_ < historyWriteInterval)
        return;
    lastRecord_ = now;
    auto frames = std::exchange(pending_, {});
    QMetaObject::invokeMethod(store_, [this, now, snapshot, frames = std::move(frames)] {
        const bool saved = store_->record(now, snapshot, frames);
        QMetaObject::invokeMethod(this, [this, saved] {
            if (!saved && ready_)
                status_->setText(tr("Could not save telemetry history"));
            else if (saved)
                reload();
        });
    });
}

void HistoryPage::reload()
{
    if (!isVisible() || !ready_)
        return;
    const auto id = ++request_;
    const auto end = QDateTime::currentMSecsSinceEpoch();
    const auto span = range_->currentData().toLongLong();
    const auto key = metric_->currentData().toString();
    QMetaObject::invokeMethod(store_, [this, id, end, span, key] {
        auto metrics = store_->metrics(end - day, end);
        auto chart = key.isEmpty() ? store_->chart(end - span, end) : std::nullopt;
        auto points = key.isEmpty() ? LiveHistory::Points{} : store_->metric(key, end - span, end);
        QMetaObject::invokeMethod(this, [this, id, end, span, key, metrics = std::move(metrics),
                                        chart = std::move(chart), points = std::move(points)]() mutable {
            if (id != request_)
                return;
            {
                const QSignalBlocker blocked(metric_);
                while (metric_->count() > 1)
                    metric_->removeItem(metric_->count() - 1);
                if (!key.isEmpty() && !metrics.contains(key))
                    metrics << key;
                for (const auto &entry : metrics)
                    metric_->addItem(monitorLabel(entry), entry);
                metric_->setCurrentIndex(key.isEmpty() ? 0 : metric_->findData(key));
            }
            if (key.isEmpty()) {
                chart_->setSamples(end - span, end, std::move(chart));
            } else {
                archive_.replaceSeries(key, std::move(points), end);
                const auto unit = monitorUnit(key);
                archiveGraph_->setTimeSpan(span);
                archiveGraph_->setMinimumCeiling(unit == "%" || unit == "°C" ? 100 : 0);
                archiveGraph_->setSeries({{monitorLabel(key), unit}}, {key});
            }
        });
    });
}

void HistoryPage::exportCsv()
{
    const auto path = QFileDialog::getSaveFileName(this, tr("Export telemetry"), "telemetry.csv", tr("CSV (*.csv)"));
    if (path.isEmpty())
        return;
    export_->setEnabled(false);
    const auto now = QDateTime::currentMSecsSinceEpoch();
    const auto from = now - range_->currentData().toLongLong();
    QMetaObject::invokeMethod(store_, [this, path, from, now] {
        const bool saved = store_->exportCsv(path, from, now);
        QMetaObject::invokeMethod(this, [this, saved] {
            export_->setEnabled(ready_);
            status_->setText(saved ? tr("Telemetry history exported") : tr("Could not export telemetry history"));
        });
    });
}
