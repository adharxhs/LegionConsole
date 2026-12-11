#pragma once

#include "system_monitor.h"
#include "indicators.h"

#include <QStringList>
#include <QWidget>
#include <deque>
#include <map>

class QComboBox;
class MeterDial;
class QLabel;
class QGridLayout;
class QScrollArea;

class LiveHistory {
public:
    struct Point { qint64 time; legion::Value value; };
    using Readings = std::map<QString, legion::Value>;
    using Points = std::deque<Point>;
    explicit LiveHistory(qint64 maximumGap = 4000) : maximumGap_(maximumGap) {}
    qint64 maximumGap() const { return maximumGap_; }
    void record(qint64 time, const Readings &readings);
    void restore(const std::map<QString, Points> &stored);
    void replaceSeries(QString key, Points points, qint64 latest);
    const Points &points(const QString &key) const;
    qint64 latestTime() const { return latest_; }

private:
    std::map<QString, Points> data_;
    qint64 latest_ = 0;
    qint64 maximumGap_;
};

QString displayMetric(legion::Value value, const QString &unit);
QString displayCapacity(std::optional<legion::Capacity> capacity, const QString &unit);
legion::Value availableValue(legion::Reading reading);
legion::Value percentOf(std::optional<legion::Capacity> capacity);

class LivePlot;

void configureLiveTimeRanges(QComboBox &range);

class LiveGraph final : public QWidget {
public:
    struct Series { QString name, unit; };
    LiveGraph(const LiveHistory &history, const QString &title, std::vector<Series> series,
              double minimumCeiling = 0, bool compact = false, bool externalRange = false);
    QWidget *meterWidget() const;
    void setKeys(QStringList keys);
    void setSeries(std::vector<Series> series, QStringList keys);
    void refresh();
    void setMinimumCeiling(double value);
    void setTimeRangeIndex(int index);
    void setTimeSpan(qint64 milliseconds);
    void useLatestRecordedValue() { useLatestRecordedValue_ = true; }

protected:
    void showEvent(QShowEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    void rebuildLegend();
    void arrangeLegend();
    void updateLegend();
    void updateSwatches();
    const LiveHistory &history_;
    std::vector<Series> series_;
    QStringList keys_;
    std::optional<qint64> hovered_;
    QComboBox *range_;
    QLabel *time_;
    MeterDial *dial_ = nullptr;
    QScrollArea *legendScroll_ = nullptr;
    QGridLayout *legendLayout_ = nullptr;
    int legendColumns_ = 0;
    bool useLatestRecordedValue_ = false;
    std::vector<QLabel *> legends_;
    std::vector<QLabel *> swatches_;
    LivePlot *plot_ = nullptr;
    friend class LivePlot;
};
