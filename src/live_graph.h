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

class LiveHistory {
public:
    struct Point { qint64 time; legion::Value value; };
    using Readings = std::map<QString, legion::Value>;
    using Points = std::deque<Point>;
    void record(qint64 time, const Readings &readings);
    const Points &points(const QString &key) const;
    qint64 latestTime() const { return latest_; }

private:
    std::map<QString, Points> data_;
    qint64 latest_ = 0;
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
    QWidget *meterWidget() const { return meter_; }
    void setKeys(QStringList keys);
    void refresh();
    void setMinimumCeiling(double value);
    void setTimeRangeIndex(int index);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    void updateLegend();
    void updateSwatches();
    const LiveHistory &history_;
    std::vector<Series> series_;
    QStringList keys_;
    std::optional<qint64> hovered_;
    QComboBox *range_;
    QLabel *time_;
    QWidget *meter_ = nullptr;
    QLabel *headline_ = nullptr;
    MeterDial *dial_ = nullptr;
    std::vector<QLabel *> legends_;
    LivePlot *plot_ = nullptr;
    friend class LivePlot;
};
