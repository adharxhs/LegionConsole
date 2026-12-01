#include "history.h"

#include <QComboBox>
#include <QDateTime>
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

namespace {

constexpr auto historyQuery =
    "SELECT time, value FROM samples WHERE metric = ? AND time BETWEEN ? AND ? ORDER BY time";
constexpr qint64 hour = 3600000;
constexpr qint64 day = 24 * hour;
const std::array<const char *, legion::MetricCount> units{"%", "%", "%", "°C", "RPM", "%", "RPM", "RPM", "W", "°C"};
const std::array<const char *, legion::MetricCount> columns{
    "cpu_usage", "igpu_usage", "dgpu_usage", "cpu_temperature", "fan_speed", "battery_charge",
    "fan_2_speed", "fan_3_speed", "battery_power", "battery_temperature"
};

class Chart : public QWidget {
public:
    Chart(QSqlDatabase &database, QComboBox &metric, QComboBox &range, QWidget *parent)
        : QWidget(parent), database_(database), metric_(metric), range_(range)
    {
        setMinimumHeight(160);
        setAccessibleName(tr("Telemetry history chart"));
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const auto area = QRectF(rect()).adjusted(10, 24, -10, -24);
        const auto metric = metric_.currentData().toInt();
        const auto end = QDateTime::currentDateTime();
        const auto duration = range_.currentData().toLongLong();
        const auto start = end.addMSecs(-duration);
        QSqlQuery query(database_);
        query.prepare(historyQuery);
        query.addBindValue(metric);
        query.addBindValue(start.toMSecsSinceEpoch());
        query.addBindValue(end.toMSecsSinceEpoch());
        if (!query.exec()) {
            painter.drawText(rect(), Qt::AlignCenter, tr("Could not read telemetry history"));
            return;
        }

        QList<QPointF> points;
        double high = QString::fromUtf8(units[metric]) == "%" ? 100 : 1;
        bool hasReadings = false;
        while (query.next()) {
            const auto value = query.value(1);
            const auto x = (query.value(0).toLongLong() - start.toMSecsSinceEpoch()) / double(duration);
            points.append({x, value.isNull() ? qQNaN() : value.toDouble()});
            if (!value.isNull()) {
                hasReadings = true;
                high = qMax(high, value.toDouble());
            }
        }

        const auto foreground = palette().color(QPalette::Text);
        painter.setPen(foreground);
        if (!hasReadings) {
            painter.drawText(rect(), Qt::AlignCenter, tr("No readings in this time range"));
            return;
        }
        double low = 0;
        for (const auto &point : points) {
            if (qIsFinite(point.y()))
                low = qMin(low, point.y());
        }
        painter.drawText(QPointF(area.left(), area.top() - 6),
                         QStringLiteral("%1 %2").arg(high).arg(QString::fromUtf8(units[metric])));
        painter.drawText(QPointF(area.left(), area.bottom() + 16), start.toString(duration == day ? QStringLiteral("ddd HH:mm") : QStringLiteral("HH:mm")));
        painter.drawText(QRectF(area.left(), area.bottom(), area.width(), 20),
                         Qt::AlignRight | Qt::AlignVCenter, tr("Now"));
        painter.setPen(QPen(palette().color(QPalette::Highlight), 2));
        QPainterPath line;
        bool connected = false;
        double previousX = 0;
        for (const auto &point : points) {
            if (!qIsFinite(point.y())) {
                connected = false;
                continue;
            }
            const QPointF position(area.left() + point.x() * area.width(),
                                   area.bottom() - (point.y() - low) / (high - low) * area.height());
            if (connected && (point.x() - previousX) * duration <= 20000) {
                line.lineTo(position);
            } else {
                line.moveTo(position);
                painter.drawPoint(position);
            }
            previousX = point.x();
            connected = true;
        }
        painter.drawPath(line);
    }

private:
    QSqlDatabase &database_;
    QComboBox &metric_;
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
    metric_ = new QComboBox(this);
    metric_->setAccessibleName(tr("History metric"));
    metric_->addItem(tr("CPU usage"), int(legion::CpuUsage));
    metric_->addItem(tr("CPU temperature"), int(legion::CpuTemperature));
    metric_->addItem(tr("Fan 1 speed"), int(legion::FanSpeed));
    metric_->addItem(tr("Battery charge"), int(legion::Battery));
    metric_->addItem(tr("Battery power"), int(legion::BatteryPower));
    metric_->addItem(tr("Battery temperature"), int(legion::BatteryTemperature));
    metric_->addItem(tr("Fan 2 speed"), int(legion::SecondFanSpeed));
    range_ = new QComboBox(this);
    range_->setAccessibleName(tr("History time range"));
    range_->addItem(tr("Last 15 minutes"), hour / 4);
    range_->addItem(tr("Last hour"), hour);
    range_->addItem(tr("Last 6 hours"), 6 * hour);
    range_->addItem(tr("Last 24 hours"), day);
    range_->setCurrentIndex(1);
    auto *filters = new QHBoxLayout;
    filters->addWidget(metric_, 1);
    filters->addWidget(range_);
    layout->addLayout(filters);
    chart_ = new Chart(database_, *metric_, *range_, this);
    layout->addWidget(chart_, 1);
    status_ = new QLabel(simulated ? tr("Simulated samples for this session") : tr("Live telemetry is retained for 24 hours"), this);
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
    metric_->setEnabled(ready);
    range_->setEnabled(ready);
    export_->setEnabled(ready);
    if (!ready) {
        database_.close();
        status_->setText(tr("Telemetry history could not be opened"));
    }
    connect(metric_, &QComboBox::currentIndexChanged, chart_, qOverload<>(&QWidget::update));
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
    const auto updateOptionalMetric = [&](legion::Metric metric, const QString &name) {
        const auto index = metric_->findData(int(metric));
        const bool supported = snapshot[metric].status != legion::Status::Unsupported;
        if (supported && index < 0)
            metric_->addItem(name, int(metric));
        else if (!supported && index >= 0)
            metric_->removeItem(index);
    };
    if (snapshot[legion::ThirdFanSpeed].status != legion::Status::Missing)
        updateOptionalMetric(legion::ThirdFanSpeed, tr("Fan 3 speed"));
    updateOptionalMetric(legion::IntegratedGpuUsage, tr("Integrated GPU usage"));
    updateOptionalMetric(legion::GpuUsage, tr("Discrete GPU usage"));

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
            || (i == legion::ThirdFanSpeed && metric_->findData(int(legion::ThirdFanSpeed)) < 0))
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
