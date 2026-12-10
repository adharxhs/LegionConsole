#include "live_graph.h"
#include "graph_style.h"
#include "meter_dial.h"
#include "ui_format.h"

#include <QComboBox>
#include <QDateTime>
#include <QFrame>
#include <QGridLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QResizeEvent>
#include <QScrollArea>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace {
constexpr qint64 retention = 300000;
constexpr qint64 maxGap = 4000;

QString axisValue(double value)
{
    if (std::abs(value) >= 1e6)
        return formatNumber(value / 1e6) + QStringLiteral("M");
    if (std::abs(value) >= 1e3)
        return formatNumber(value / 1e3) + QStringLiteral("k");
    return formatNumber(value);
}

QLabel *plainLabel(const QString &text, const char *name)
{
    auto *label = new QLabel(text);
    label->setObjectName(name);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}
}

void LiveHistory::record(qint64 time, const Readings &readings)
{
    // A wall clock correction must not leave a series out of time order.
    if (latest_ > time)
        data_.clear();
    for (const auto &[key, value] : readings) {
        auto &points = data_[key];
        const auto cleaned = value && std::isfinite(*value) ? value : legion::Value{};
        if (!points.empty() && points.back().time == time)
            points.back().value = cleaned;
        else
            points.push_back({time, cleaned});
    }
    for (auto it = data_.begin(); it != data_.end();) {
        auto &points = it->second;
        if (!points.empty() && points.back().time == latest_ && latest_ != time &&
            points.back().value && time - latest_ <= maxGap && !readings.contains(it->first))
            points.push_back({time, {}});
        while (!points.empty() && (points.front().time < time - retention || points.size() > 360))
            points.pop_front();
        it = points.empty() ? data_.erase(it) : std::next(it);
    }
    latest_ = time;
}

const LiveHistory::Points &LiveHistory::points(const QString &key) const
{
    static const Points empty;
    const auto it = data_.find(key);
    return it == data_.end() ? empty : it->second;
}

QString displayMetric(legion::Value value, const QString &unit)
{
    if (!value)
        return QObject::tr("Unavailable");
    if (unit == "%")
        return formatPercent(*value);
    const auto formatted = *value > 0 && *value < 0.005 ? QStringLiteral("<0.01") : formatNumber(*value);
    return formatted
        + (unit.isEmpty() ? QString() : QStringLiteral(" ")) + unit;
}

QString displayCapacity(std::optional<legion::Capacity> capacity, const QString &unit)
{
    return capacity ? QObject::tr("%1 / %2").arg(displayMetric(capacity->used, {}), displayMetric(capacity->total, unit))
                    : QObject::tr("Unavailable");
}

legion::Value availableValue(legion::Reading reading)
{
    return reading.status == legion::Status::Available ? legion::Value{reading.value} : legion::Value{};
}

legion::Value percentOf(std::optional<legion::Capacity> capacity)
{
    return capacity && capacity->total > 0 ? legion::Value{100 * capacity->used / capacity->total} : legion::Value{};
}

class LivePlot final : public QWidget {
public:
    LivePlot(LiveGraph &graph, double minimumCeiling, bool compact)
        : QWidget(&graph), graph_(graph), minimumCeiling_(minimumCeiling), compact_(compact)
    {
        setObjectName("livePlot");
        setMouseTracking(true);
        setFocusPolicy(Qt::StrongFocus);
        setMinimumHeight(compact ? 120 : 140);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setAccessibleDescription(tr("Use Left and Right to inspect readings. Escape returns to the current reading."));
    }

    void setMinimumCeiling(double value) { minimumCeiling_ = value; }

    qint64 start() const { return graph_.history_.latestTime() - graph_.range_->currentData().toLongLong(); }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const auto colors = window()->palette();
        const auto area = plotArea();
        if (hasFocus()) {
            painter.setPen(colors.color(QPalette::Highlight));
            painter.drawRoundedRect(rect().adjusted(0, 0, -1, -1), 5, 5);
        }
        if (area.width() < 1 || area.height() < 1)
            return;

        const auto end = graph_.history_.latestTime();
        qint64 first = end;
        double maximum = minimumCeiling_, minimum = 0;
        bool measured = false;
        for (const auto &key : graph_.keys_) {
            for (const auto &point : graph_.history_.points(key)) {
                if (point.time < start())
                    continue;
                first = std::min(first, point.time);
                if (!point.value)
                    continue;
                measured = true;
                maximum = std::max(maximum, *point.value);
                minimum = std::min(minimum, *point.value);
            }
        }
        const auto beginning = std::max(start(), std::min(first - 1500, end - 10000));
        if (maximum == minimum)
            maximum = minimum + 1;
        const auto position = [&](qint64 time, double value) {
            return QPointF(area.left() + area.width() * (time - beginning) / double(end - beginning),
                           area.bottom() - area.height() * (value - minimum) / (maximum - minimum));
        };
        xStart_ = beginning;
        for (int tick = 0; tick <= 2; ++tick) {
            const auto value = minimum + (maximum - minimum) * tick / 2;
            const auto y = position(end, value).y();
            painter.setPen(colors.color(QPalette::Mid));
            painter.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
            painter.setPen(colors.color(QPalette::Text));
            painter.drawText(QRectF(2, y - 9, area.left() - 9, 18), Qt::AlignRight | Qt::AlignVCenter,
                             axisValue(value));
            const auto time = beginning + (end - beginning) * tick / 2;
            const auto x = position(time, 0).x();
            painter.setPen(colors.color(QPalette::Mid));
            painter.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
            painter.setPen(colors.color(QPalette::Text));
            if (tick != 1 || area.width() > 240) {
                const auto label = tick == 2 ? tr("Now")
                    : formatClockTime(*window(), QDateTime::fromMSecsSinceEpoch(time));
                const int labelWidth = painter.fontMetrics().horizontalAdvance(label) + 4;
                const auto left = std::clamp(x - labelWidth / 2.0, 0.0, double(qMax(0, width() - labelWidth)));
                painter.drawText(QRectF(left, area.bottom() + 4, labelWidth, 19), Qt::AlignCenter, label);
            }
        }
        if (!measured) {
            painter.drawText(area.adjusted(4, 0, -4, 0), Qt::AlignCenter | Qt::TextWordWrap,
                             end ? tr("No readings in range") : tr("Waiting for readings…"));
            return;
        }
        painter.setClipRect(area.adjusted(-3, -3, 3, 3));
        for (qsizetype index = 0; index < graph_.keys_.size(); ++index) {
            const auto &points = graph_.history_.points(graph_.keys_[index]);
            const auto pen = telemetrySeriesPen(index);
            painter.setPen(pen);
            QPainterPath trace;
            std::optional<qint64> previous;
            for (const auto &point : points) {
                if (point.time < beginning || !point.value) {
                    previous.reset();
                    continue;
                }
                const auto at = position(point.time, *point.value);
                if (previous && point.time - *previous <= maxGap) {
                    trace.lineTo(at);
                } else {
                    trace.moveTo(at);
                    painter.drawEllipse(at, 1.5, 1.5);
                }
                previous = point.time;
            }
            painter.drawPath(trace);
        }
        if (graph_.hovered_) {
            const auto x = position(*graph_.hovered_, 0).x();
            painter.setPen(QPen(colors.color(QPalette::Text), 1, Qt::DashLine));
            painter.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
        }
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        const auto area = plotArea();
        if (!area.contains(event->position()) || graph_.keys_.isEmpty()) {
            inspect({});
            return;
        }
        const auto ideal = xStart_ + qRound64((event->position().x() - area.left()) / area.width()
                                             * (graph_.history_.latestTime() - xStart_));
        const auto &data = graph_.history_.points(graph_.keys_.front());
        auto point = std::ranges::lower_bound(data, ideal, {}, &LiveHistory::Point::time);
        if (point != data.begin() && (point == data.end() || ideal - std::prev(point)->time < point->time - ideal))
            --point;
        inspect(point != data.end() ? std::optional{point->time} : std::nullopt);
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
            return;
        }
        if (graph_.keys_.isEmpty() || (event->key() != Qt::Key_Left && event->key() != Qt::Key_Right)) {
            QWidget::keyPressEvent(event);
            return;
        }
        const auto &data = graph_.history_.points(graph_.keys_.front());
        if (data.empty())
            return;
        auto point = std::ranges::lower_bound(data, graph_.hovered_.value_or(data.back().time), {},
                                              &LiveHistory::Point::time);
        if (event->key() == Qt::Key_Left && point != data.begin())
            --point;
        if (event->key() == Qt::Key_Right && point != data.end() && std::next(point) != data.end())
            ++point;
        if (point != data.end() && point->time >= start())
            inspect(point->time);
    }

private:
    QRectF plotArea() const { return QRectF(rect()).adjusted(compact_ ? 32 : 56, 12, -31, -25); }
    void inspect(std::optional<qint64> time)
    {
        if (graph_.hovered_ == time)
            return;
        graph_.hovered_ = time;
        graph_.updateLegend();
        update();
    }
    LiveGraph &graph_;
    double minimumCeiling_;
    bool compact_;
    qint64 xStart_ = 0;
};

LiveGraph::LiveGraph(const LiveHistory &history, const QString &title, std::vector<Series> series,
                     double minimumCeiling, bool compact, bool externalRange)
    : history_(history), series_(std::move(series))
{
    setAccessibleName(title);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(5);
    auto *heading = new QHBoxLayout;
    heading->addWidget(plainLabel(title, "panelTitle"), 1);
    range_ = new QComboBox;
    if (externalRange)
        range_->hide();
    range_->setAccessibleName(tr("%1 time range").arg(title));
    configureLiveTimeRanges(*range_);
    heading->addWidget(range_);
    layout->addLayout(heading);
    if (compact) {
        dial_ = new MeterDial;
        dial_->setObjectName("utilizationDial");
        dial_->setAccessibleName(series_.front().name);
        dial_->valueLabel()->setObjectName("monitorHeadline");
        layout->addWidget(dial_);
    }
    plot_ = new LivePlot(*this, minimumCeiling, compact);
    plot_->setAccessibleName(title);
    layout->addWidget(plot_, 1);
    legendScroll_ = new QScrollArea;
    legendScroll_->setFrameShape(QFrame::NoFrame);
    legendScroll_->setWidgetResizable(true);
    legendScroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *legendContents = new QWidget;
    legendLayout_ = new QGridLayout(legendContents);
    legendLayout_->setContentsMargins(0, 0, 0, 0);
    legendLayout_->setHorizontalSpacing(6);
    legendLayout_->setVerticalSpacing(3);
    legendScroll_->setWidget(legendContents);
    layout->addWidget(legendScroll_);
    rebuildLegend();
    time_ = plainLabel({}, "graphInspectionTime");
    time_->setMinimumHeight(time_->fontMetrics().height());
    layout->addWidget(time_);
    connect(range_, &QComboBox::currentIndexChanged, this, [this] {
        hovered_.reset();
        refresh();
    });
    updateLegend();
}

QWidget *LiveGraph::meterWidget() const
{
    return dial_;
}

void LiveGraph::setKeys(QStringList keys)
{
    if (keys_ == keys)
        return;
    keys_ = std::move(keys);
    hovered_.reset();
    refresh();
}

void LiveGraph::setSeries(std::vector<Series> series, QStringList keys)
{
    series_ = std::move(series);
    keys_ = std::move(keys);
    hovered_.reset();
    rebuildLegend();
    refresh();
}

void LiveGraph::rebuildLegend()
{
    while (auto *item = legendLayout_->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    legendColumns_ = 0;
    legends_.clear();
    swatches_.clear();
    for (std::size_t i = 0; i < series_.size(); ++i) {
        auto *entry = plainLabel({}, "graphLegend");
        auto *swatch = new QLabel;
        swatch->setFixedSize(24, 12);
        swatch->setProperty("seriesIndex", int(i));
        legends_.push_back(entry);
        swatches_.push_back(swatch);
    }
    arrangeLegend();
    updateSwatches();
}

void LiveGraph::arrangeLegend()
{
    const int size = int(legends_.size());
    const bool visible = size > 0 && !(dial_ && size == 1);
    legendScroll_->setVisible(visible);
    const int columns = size <= 4 ? 1 : std::clamp(width() / 150, 1, 5);
    if (columns == legendColumns_)
        return;
    legendColumns_ = columns;
    for (int column = 0; column < 10; ++column)
        legendLayout_->setColumnStretch(column, column < columns * 2 && column % 2 == 1 ? 1 : 0);
    for (int i = 0; i < size; ++i) {
        const int column = (i % columns) * 2;
        legendLayout_->removeWidget(swatches_[i]);
        legendLayout_->removeWidget(legends_[i]);
        legendLayout_->addWidget(swatches_[i], i / columns, column);
        legendLayout_->addWidget(legends_[i], i / columns, column + 1);
    }
    const int rows = (size + columns - 1) / columns;
    legendScroll_->setFixedHeight(std::min(76, rows * (fontMetrics().height() + 3) + 3));
}

void LiveGraph::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    if (legendLayout_)
        arrangeLegend();
}

void LiveGraph::refresh()
{
    if (hovered_ && *hovered_ < plot_->start())
        hovered_.reset();
    if (isVisible()) {
        updateLegend();
        plot_->update();
    }
}

void LiveGraph::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    updateLegend();
    plot_->update();
}

void LiveGraph::updateSwatches()
{
    for (auto *swatch : findChildren<QLabel *>()) {
        const auto index = swatch->property("seriesIndex");
        if (!index.isValid())
            continue;
        QPixmap stripe(24, 12);
        stripe.fill(Qt::transparent);
        QPainter painter(&stripe);
        painter.setPen(telemetrySeriesPen(index.toUInt()));
        painter.drawLine(0, 6, 24, 6);
        painter.end();
        swatch->setPixmap(stripe);
    }
}

void LiveGraph::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange && plot_) {
        updateSwatches();
        refresh();
    }
}

void LiveGraph::updateLegend()
{
    const auto latest = history_.latestTime();
    const auto when = hovered_.value_or(latest);
    auto timeText = hovered_ ? formatClockTime(*window(), QDateTime::fromMSecsSinceEpoch(*hovered_)) : QString();
    for (std::size_t i = 0; i < series_.size(); ++i) {
        const auto &points = history_.points(keys_.value(qsizetype(i)));
        const auto point = std::ranges::lower_bound(points, when, {}, &LiveHistory::Point::time);
        const auto value = point != points.end() && point->time == when ? point->value : legion::Value{};
        legends_[i]->setText(tr("%1  ·  %2").arg(series_[i].name, displayMetric(value, series_[i].unit)));
        if (dial_ && i == 0) {
            if (hovered_)
                timeText += tr("  ·  %1").arg(displayMetric(value, series_[i].unit));
            const auto current = !points.empty() && points.back().time == latest ? points.back().value : legion::Value{};
            dial_->setReading(current ? displayMetric(current, series_[i].unit) : QStringLiteral("—"),
                              current ? legion::Value{*current / 100} : legion::Value{});
        }
    }
    time_->setText(timeText);
}

void LiveGraph::setMinimumCeiling(double value)
{
    plot_->setMinimumCeiling(value);
    refresh();
}

void LiveGraph::setTimeRangeIndex(int index)
{
    range_->setCurrentIndex(index);
}

void configureLiveTimeRanges(QComboBox &range)
{
    for (const int seconds : {30, 60, 300})
        range.addItem(formatSeconds(seconds), seconds * 1000);
    range.setCurrentIndex(1);
}
