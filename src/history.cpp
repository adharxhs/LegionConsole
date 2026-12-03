#include "history.h"

#include <QComboBox>
#include <QDateTime>
#include <QCoreApplication>
#include <QDir>
#include <QFileDialog>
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
    Series{legion::CpuUsage, QT_TRANSLATE_NOOP("HistoryPage", "CPU usage"), Usage, Qt::SolidLine, "#60a5fa", "#1d56ad"},
    Series{legion::CpuTemperature, QT_TRANSLATE_NOOP("HistoryPage", "CPU temperature"), Temperature, Qt::DashLine, "#fbbf61", "#9a470a"},
    Series{legion::PrimaryGpuUsage, QT_TRANSLATE_NOOP("HistoryPage", "GPU usage"), Usage, Qt::DotLine, "#32d9b9", "#086e61"},
    Series{legion::GpuTemperature, QT_TRANSLATE_NOOP("HistoryPage", "GPU temperature"), Temperature, Qt::DashDotLine, "#ff82a7", "#a61d53"},
    Series{legion::FanSpeed, QT_TRANSLATE_NOOP("HistoryPage", "Fan 1"), Speed, Qt::DashDotDotLine, "#c1a4fd", "#6733b1"},
    Series{legion::SecondFanSpeed, QT_TRANSLATE_NOOP("HistoryPage", "Fan 2"), Speed, Qt::CustomDashLine, "#a7d96b", "#426c15"},
};

class Chart final : public QWidget {
public:
    Chart(QSqlDatabase &database, QComboBox &range, QWidget *parent)
        : QWidget(parent), database_(database), range_(range)
    {
        setMinimumHeight(255);
        setAccessibleName(tr("Combined history of CPU and GPU usage and temperature, and both fan speeds"));
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const auto foreground = palette().color(QPalette::Text);
        const bool dark = window()->palette().color(QPalette::Window).lightness() < 128;
        const auto linePen = [dark](const Series &item) {
            QPen pen(QColor(dark ? item.darkColor : item.lightColor), 2, item.style, Qt::FlatCap);
            if (item.style == Qt::CustomDashLine)
                pen.setDashPattern({7, 2, 2, 2});
            return pen;
        };

        const int legendColumns = width() >= 570 ? 3 : 2;
        const int legendWidth = width() / legendColumns;
        for (std::size_t i = 0; i < series.size(); ++i) {
            const auto &item = series[i];
            const int x = int(i % legendColumns) * legendWidth + 8;
            const int y = int(i / legendColumns) * 21 + 14;
            painter.setPen(linePen(item));
            painter.drawLine(x, y, x + 32, y);
            painter.setPen(foreground);
            painter.drawText(QRect(x + 39, y - 10, legendWidth - 40, 20), Qt::AlignVCenter,
                             QCoreApplication::translate("HistoryPage", item.label));
        }

        const int legendHeight = int(series.size()) / legendColumns * 21;
        const auto area = QRectF(rect()).adjusted(105, legendHeight + 14, -68, -30);
        if (area.width() <= 0 || area.height() <= 0)
            return;
        const auto end = QDateTime::currentDateTime();
        const auto duration = range_.currentData().toLongLong();
        const auto start = end.addMSecs(-duration);
        const auto startMs = start.toMSecsSinceEpoch();
        QStringList metricIds;
        for (const auto &item : series)
            metricIds.append(QString::number(item.metric));

        QSqlQuery query(database_);
        query.prepare(QStringLiteral("SELECT time, metric, value FROM samples "
                                     "WHERE time BETWEEN ? AND ? AND metric IN (%1) ORDER BY time")
                          .arg(metricIds.join(',')));
        query.addBindValue(startMs);
        query.addBindValue(end.toMSecsSinceEpoch());
        if (!query.exec()) {
            painter.drawText(area, Qt::AlignCenter, tr("Could not read telemetry history"));
            return;
        }

        std::array<QList<QPointF>, series.size()> points;
        std::array<double, 3> low{0, 0, 0};
        std::array<double, 3> high{100, 100, 1000};
        bool hasReadings = false;
        while (query.next()) {
            const auto metric = query.value(1).toUInt();
            const auto found = std::ranges::find_if(series, [metric](const auto &item) { return item.metric == metric; });
            if (found == series.end())
                continue;
            const auto x = (query.value(0).toLongLong() - startMs) / double(duration);
            const auto value = query.value(2);
            const double y = value.isNull() ? qQNaN() : value.toDouble();
            points[found - series.begin()].append({x, y});
            if (std::isfinite(y)) {
                hasReadings = true;
                low[found->scale] = std::min(low[found->scale], y);
                high[found->scale] = std::max(high[found->scale], y);
            }
        }
        low[Temperature] = std::floor(low[Temperature] / 20) * 20;
        high[Temperature] = std::ceil(high[Temperature] / 20) * 20;
        high[Speed] = std::ceil(high[Speed] / 500) * 500;

        for (int tick = 0; tick <= 4; ++tick) {
            const double fraction = tick / 4.0;
            const double y = area.bottom() - area.height() * fraction;
            const auto tickValue = [&](Scale scale) { return qRound(low[scale] + (high[scale] - low[scale]) * fraction); };
            painter.setPen(palette().color(QPalette::Mid));
            painter.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
            painter.setPen(foreground);
            painter.drawText(QRectF(0, y - 9, area.left() - 8, 18), Qt::AlignRight | Qt::AlignVCenter,
                             tr("%1% · %2 °C").arg(tickValue(Usage)).arg(tickValue(Temperature)));
            painter.drawText(QRectF(area.right() + 8, y - 9, 60, 18), Qt::AlignVCenter,
                             tr("%1 RPM").arg(tickValue(Speed)));
        }
        painter.drawText(QPointF(area.left(), area.bottom() + 22),
                         start.toString(duration == day ? QStringLiteral("ddd HH:mm") : QStringLiteral("HH:mm:ss")));
        painter.drawText(QRectF(area.left(), area.bottom() + 8, area.width(), 20),
                         Qt::AlignRight | Qt::AlignVCenter, tr("Now"));
        if (!hasReadings) {
            painter.drawText(area, Qt::AlignCenter, tr("No readings in this time range"));
            return;
        }

        painter.setClipRect(area.adjusted(-2, -2, 2, 2));
        for (std::size_t i = 0; i < series.size(); ++i) {
            const auto &item = series[i];
            const auto scale = item.scale;
            painter.setPen(linePen(item));
            QPainterPath line;
            bool connected = false;
            double previousX = 0;
            for (const auto &point : points[i]) {
                if (!std::isfinite(point.y())) {
                    connected = false;
                    continue;
                }
                const QPointF position(area.left() + point.x() * area.width(),
                                       area.bottom() - (point.y() - low[scale]) / (high[scale] - low[scale]) * area.height());
                if (connected && (point.x() - previousX) * duration <= 20000) {
                    line.lineTo(position);
                } else {
                    line.moveTo(position);
                    painter.drawEllipse(position, 1.5, 1.5);
                }
                previousX = point.x();
                connected = true;
            }
            painter.drawPath(line);
        }
    }

private:
    QSqlDatabase &database_;
    QComboBox &range_;
};

}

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
    range_->addItem(tr("Last 15 minutes"), hour / 4);
    range_->addItem(tr("Last hour"), hour);
    range_->addItem(tr("Last 6 hours"), 6 * hour);
    range_->addItem(tr("Last 24 hours"), day);
    auto *filters = new QHBoxLayout;
    filters->addStretch();
    filters->addWidget(range_);
    layout->addLayout(filters);
    chart_ = new Chart(database_, *range_, this);
    layout->addWidget(chart_, 1);
    status_ = new QLabel(simulated ? tr("Simulated samples for this session") : tr("Samples are retained for 24 hours"), this);
    layout->addWidget(status_);
    export_ = new QPushButton(tr("Export selected range as CSV"), this);
    export_->setProperty("primaryAction", true);
    layout->addWidget(export_, 0, Qt::AlignLeft);

    bool ready = !database_.databaseName().isEmpty() && database_.open();
    if (ready) {
        QSqlQuery schema(database_);
        ready = schema.exec("CREATE TABLE IF NOT EXISTS samples (time INTEGER, metric INTEGER, "
                            "value REAL, status INTEGER, PRIMARY KEY(metric, time))")
            && schema.exec("CREATE INDEX IF NOT EXISTS samples_time ON samples (time)");
    }
    chart_->setVisible(ready);
    range_->setEnabled(ready);
    export_->setEnabled(ready);
    if (!ready) {
        database_.close();
        status_->setText(tr("Telemetry history could not be opened"));
    }
    connect(range_, &QComboBox::currentIndexChanged, chart_, qOverload<>(&QWidget::update));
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
    chart_->update();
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
