#include "fan_page.h"
#include "graph_style.h"
#include "control/charging_bus.h"
#include "ui_format.h"

#include <QComboBox>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QFormLayout>
#include <QSettings>
#include <QThread>
#include <QFrame>
#include <QLabel>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSlider>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>

namespace {



QDBusMessage fanCall(const QString &method)
{
    return QDBusMessage::createMethodCall(legion::chargingBus::name, legion::chargingBus::path,
                                          legion::chargingBus::interface, method);
}

QString fanMessage(const QString &status)
{
    const auto tr = [](const char *message) { return QCoreApplication::translate("FanPage", message); };
    if (status == "partial-application")
        return tr("Only part of the curve was written. The editor has reloaded the driver readings.");
    if (status == "confirmed")
        return tr("Fan target confirmed.");
    if (status == "custom-required")
        return tr("Switch to Custom mode to edit fan targets.");
    if (status == "ac-required")
        return tr("Connect the AC adapter to edit fan targets.");
    if (status == "unverified-device")
        return tr("Fan curve editing is unavailable for this model and BIOS.");
    if (status == "fan-override")
        return tr("Turn off full-speed or locked fan control before editing the curve.");
    if (status == "service-unavailable")
        return tr("The Legion Console hardware service is unavailable.");
    if (status == "curve-changed" || status == "invalid-target")
        return tr("The curve changed or the target is outside its current limits. Check the refreshed curve.");
    if (status == "write-rejected")
        return tr("The driver rejected the fan target.");
    if (status == "unknown-outcome")
        return tr("The fan target could not be confirmed. Check the refreshed curve.");
    if (status == "denied")
        return tr("Authorization was denied or cancelled.");
    if (status == "busy")
        return tr("Another hardware change is in progress.");
    if (status == "recovery-unavailable")
        return tr("The original curve cannot be restored through the verified shared control.");
    if (status == "partial-recovery-available")
        return tr("Only part of the fan curve was applied. You can restore the previous targets.");
    if (status == "authorization-timeout")
        return tr("Authorization timed out.");
    if (status == "authorization-unavailable")
        return tr("Polkit authorization is unavailable.");
    return tr("The driver does not expose compatible fan controls.");
}

}

class FanPreview final : public QWidget {
public:
    explicit FanPreview(QWidget *parent = nullptr) : QWidget(parent)
    {
        setMinimumHeight(238);
        setAccessibleName(tr("Fan speed by CPU temperature step"));
        setObjectName("fanCurvePlot");
    }

    void setPoints(const std::vector<legion::FanCurvePoint> &points, int rpmCeiling)
    {
        points_ = points;
        rpmCeiling_ = rpmCeiling;
        dragging_ = false;
        update();
    }

    void previewCurve(const std::vector<legion::FanCurvePoint> &curve)
    {
        points_ = curve;
        update();
    }

    void setSelection(int point, int fan, std::optional<int> draft)
    {
        selected_ = point;
        fan_ = fan;
        draft_ = draft;
        update();
    }

    std::function<bool(int, int)> selectPoint;
    std::function<void(int)> setTarget;
    std::function<void()> finishDrag;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const auto area = plotArea();
        const auto &palette = window()->palette();
        if (area.width() <= 0 || area.height() <= 0)
            return;
        const int maxValue = rpmCeiling_ > 0 ? rpmCeiling_ : 100;
        const int lineHeight = painter.fontMetrics().height();
        for (int tick = 0; tick <= 4; ++tick) {
            const auto y = area.bottom() - area.height() * tick / 4;
            painter.setPen(palette.color(QPalette::Mid));
            painter.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
            painter.setPen(palette.color(QPalette::Text));
            painter.drawText(QRectF(0, y - lineHeight / 2.0, area.left() - 8, lineHeight),
                             Qt::AlignRight | Qt::AlignVCenter, speedLabel(qRound(maxValue * tick / 4.0)));
        }
        QList<QPair<double, QString>> temperatures;
        for (int i = 0; i < int(points_.size()); ++i) {
            const auto value = points_[i].upper[0];
            if (!value || (i > 0 && value == points_[i - 1].upper[0]))
                continue;
            const auto x = xFor(i);
            painter.setPen(palette.color(QPalette::Mid));
            painter.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
            temperatures.append({x, tr("%1 °C").arg(*value)});
        }
        painter.setPen(palette.color(QPalette::Text));
        drawHorizontalTickLabels(painter, area, width(), temperatures);

        const std::array fanColors{palette.highlight().color(), palette.link().color()};
        for (int fan = 0; fan < int(fanColors.size()); ++fan) {
            const auto color = fanColors[fan];
            const QPen line(color, 2, fan == 0 ? Qt::SolidLine : Qt::DashLine);
            std::optional<QPointF> prior;
            for (int i = 0; i < int(points_.size()); ++i) {
                auto current = position(i, fan);
                if (current && draft_ && i == selected_ && fan == fan_ && rpmCeiling_ > 0)
                    current->setY(yFor(double(*draft_) / rpmCeiling_));
                if (!current) {
                    prior.reset();
                    continue;
                }
                painter.setPen(line);
                if (prior)
                    painter.drawLine(*prior, *current);
                const bool selected = i == selected_ && fan == fan_;
                painter.setPen(QPen(color, selected ? 2 : 1.5));
                painter.setBrush(selected ? color : palette.color(QPalette::Base));
                const int radius = selected ? 5 : 3;
                if (fan == 0)
                    painter.drawEllipse(*current, radius, radius);
                else
                    painter.drawRect(QRectF(current->x() - radius, current->y() - radius, 2 * radius, 2 * radius));
                prior = current;
            }
        }
        if (draft_ && rpmCeiling_ > 0) {
            const auto original = position(selected_, fan_);
            if (original) {
                const QPointF draft(original->x(), yFor(double(*draft_) / rpmCeiling_));
                painter.setPen(QPen(fanColors[fan_], 2, Qt::DotLine));
                painter.drawLine(*original, draft);
                painter.setPen(QPen(fanColors[fan_], 2));
                painter.setBrush(palette.color(QPalette::Base));
                painter.drawEllipse(draft, 6, 6);
            }
        }
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton || points_.empty())
            return;
        int selectedPoint = -1;
        int selectedFan = -1;
        double nearest = 13;
        for (int point = 0; point < int(points_.size()); ++point) {
            for (const int fan : {fan_, 1 - fan_}) {
                if (const auto location = position(point, fan)) {
                    const double distance = QLineF(*location, event->position()).length();
                    if (distance < nearest) {
                        selectedPoint = point;
                        selectedFan = fan;
                        nearest = distance;
                    }
                }
            }
        }
        if (selectedFan >= 0) {
            dragged_ = false;
            dragStart_ = event->position().y();
            dragging_ = selectPoint(selectedPoint, selectedFan);
        }
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (!dragging_ || rpmCeiling_ <= 0)
            return;
        if (!dragged_ && std::abs(event->position().y() - dragStart_) < 2)
            return;
        dragged_ = true;
        const auto area = plotArea();
        const double fraction = std::clamp((area.bottom() - event->position().y()) / area.height(), 0.0, 1.0);
        setTarget(qRound(fraction * rpmCeiling_ / 100.0) * 100);
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && std::exchange(dragging_, false) && dragged_)
            finishDrag();
    }

private:
    QString speedLabel(int value) const
    {
        return rpmCeiling_ > 0 ? tr("%1 RPM").arg(value) : tr("%1%").arg(value);
    }

    QRectF plotArea() const
    {
        const auto metrics = fontMetrics();
        return QRectF(rect()).adjusted(metrics.horizontalAdvance(speedLabel(rpmCeiling_ > 0 ? rpmCeiling_ : 100)) + 12,
            metrics.height() / 2.0 + 4, -metrics.horizontalAdvance(tr("127 °C")) / 2.0 - 4, -metrics.height() - 10);
    }

    double xFor(int point) const
    {
        const auto area = plotArea();
        const int first = points_.front().upper[0].value_or(0);
        const int last = points_.back().upper[0].value_or(first);
        const int temperature = points_[point].upper[0].value_or(first);
        return last > first ? area.left() + area.width() * (temperature - first) / (last - first)
                            : area.center().x();
    }
    double yFor(double fraction) const { return plotArea().bottom() - plotArea().height() * fraction; }

    std::optional<QPointF> position(int point, int fan) const
    {
        if (point < 0 || point >= int(points_.size()))
            return std::nullopt;
        const auto value = rpmCeiling_ > 0 ? points_[point].rpm[fan] : points_[point].pwm[fan];
        if (!value)
            return std::nullopt;
        return QPointF(xFor(point), yFor(*value / (rpmCeiling_ > 0 ? double(rpmCeiling_) : 255.0)));
    }

    std::vector<legion::FanCurvePoint> points_;
    int rpmCeiling_ = 0;
    int selected_ = 0;
    int fan_ = 0;
    std::optional<int> draft_;
    bool dragging_ = false;
    bool dragged_ = false;
    double dragStart_ = 0;
};

FanPage::FanPage(bool simulated, QWidget *parent) : QWidget(parent), simulated_(simulated)
{
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    outer->addWidget(scroll);
    auto *content = new QWidget;
    scroll->setWidget(content);
    auto *layout = new QVBoxLayout(content);
    layout->setContentsMargins(24, 20, 24, 24);
    layout->setSpacing(14);
    auto *monitor = new QFrame;
    monitor->setObjectName("panel");
    auto *monitorLayout = new QVBoxLayout(monitor);
    monitorLayout->setContentsMargins(16, 14, 16, 14);
    auto *modeRow = new QHBoxLayout;
    modeStatus_ = new QLabel;
    modeStatus_->setObjectName("panelTitle");
    modeStatus_->setWordWrap(true);
    switchCustom_ = new QPushButton(tr("Switch to Custom to edit"));
    switchCustom_->setObjectName("switchFanCustomMode");
    switchCustom_->setEnabled(false);
    modeRow->addWidget(modeStatus_, 1);
    modeRow->addWidget(switchCustom_);
    monitorLayout->addLayout(modeRow);
    speedHistory_ = new LiveGraph(history_, tr("Fan speed history"), {{tr("Fan 1"), "RPM"}, {tr("Fan 2"), "RPM"}});
    speedHistory_->setObjectName("fanSpeedHistory");
    monitorLayout->addWidget(speedHistory_, 1);
    layout->addWidget(monitor, 1);

    auto *curveCard = new QFrame;
    curveCard_ = curveCard;
    curveCard->setObjectName("panel");
    auto *curveLayout = new QVBoxLayout(curveCard);
    curveLayout->setContentsMargins(16, 14, 16, 14);
    auto *title = new QLabel(tr("Fan curve"));
    title->setObjectName("panelTitle");
    curveLayout->addWidget(title);
    status_ = new QLabel;
    status_->setObjectName("secondary");
    status_->setWordWrap(true);
    curveLayout->addWidget(status_);
    preview_ = new FanPreview;
    curveLayout->addWidget(preview_, 1);
    preview_->hide();
    layout->addWidget(curveCard, 1);

    auto *pointDetails = new QFrame;
    pointDetails_ = pointDetails;
    pointDetails->setObjectName("panel");
    auto *pointLayout = new QVBoxLayout(pointDetails);
    pointLayout->setContentsMargins(16, 14, 16, 14);
    auto *pointTitle = new QLabel(tr("Fan speed by temperature"));
    pointTitle->setObjectName("panelTitle");
    pointLayout->addWidget(pointTitle);
    fans_ = new QComboBox;
    fans_->setObjectName("fanCurveFan");
    fans_->setAccessibleName(tr("Fan to edit"));
    fans_->addItems({tr("Fan 1"), tr("Fan 2")});
    pointLayout->addWidget(fans_, 0, Qt::AlignLeft);
    fans_->setVisible(simulated_);
    auto *bank = new QScrollArea;
    bank->setWidgetResizable(true);
    bank->setFrameShape(QFrame::NoFrame);
    bank->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    bank->setMinimumHeight(182);
    auto *lanes = new QWidget;
    faderLayout_ = new QHBoxLayout(lanes);
    bank->setWidget(lanes);
    pointLayout->addWidget(bank, 1);

    auto *form = new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    pointLayout->addLayout(form);
    points_ = new QComboBox;
    points_->setObjectName("fanCurvePoint");
    points_->setAccessibleName(tr("Temperature step"));
    form->addRow(tr("Selected step"), points_);
    firstTemperature_ = new QSpinBox;
    firstTemperature_->setSuffix(tr(" °C"));
    firstTemperature_->setAccessibleName(tr("First shared ramp temperature"));
    firstTemperature_->setKeyboardTracking(false);
    form->addRow(tr("First shared ramp"), firstTemperature_);
    form->setRowVisible(firstTemperature_, !simulated_);
    connect(firstTemperature_, &QSpinBox::valueChanged, this, [this] {
        spacedDraft_ = true;
        updateDraft();
    });
    auto *thresholds = new QWidget;
    auto *thresholdLayout = new QFormLayout(thresholds);
    const std::array labels{tr("Fan 1 target"), tr("Fan 2 target"), tr("CPU thresholds"),
                            tr("GPU thresholds"), tr("Controller thresholds")};
    for (std::size_t i = 0; i < labels.size(); ++i) {
        details_[i] = new QLabel;
        details_[i]->setAccessibleName(labels[i]);
        thresholdLayout->addRow(labels[i], details_[i]);
    }
    target_ = new QSpinBox;
    target_->setObjectName("fanTargetRpm");
    target_->setAccessibleName(tr("New fan target"));
    target_->setSuffix(tr(" RPM"));
    target_->setSingleStep(100);
    target_->setKeyboardTracking(false);
    form->addRow(tr("New fan target"), target_);
    review_ = new QPushButton(tr("Save curve"));
    review_->setObjectName("reviewFanTarget");
    review_->setEnabled(false);
    auto *actions = new QHBoxLayout;
    actions->addWidget(review_);
    discard_ = new QPushButton(tr("Discard edits"));
    actions->addWidget(discard_);
    restore_ = new QPushButton(tr("Restore previous targets…"));
    restore_->hide();
    actions->addWidget(restore_);
    connect(restore_, &QPushButton::clicked, this, &FanPage::restorePreviousCurve);
    actions->addStretch();
    pointLayout->addLayout(actions);
    connect(discard_, &QPushButton::clicked, this, [this] {
        showCurve({curve_, capability_});
    });
    auto *more = new QPushButton(tr("Step details"));
    more->setCheckable(true);
    pointLayout->addWidget(more, 0, Qt::AlignLeft);
    pointLayout->addWidget(thresholds);
    thresholds->hide();
    connect(more, &QPushButton::toggled, thresholds, &QWidget::setVisible);
    feedback_ = new QLabel;
    feedback_->setWordWrap(true);
    pointLayout->addWidget(feedback_);
    layout->addWidget(pointDetails, 1);
    syncModeView();

    connect(points_, &QComboBox::currentIndexChanged, this, &FanPage::showPoint);
    connect(fans_, &QComboBox::currentIndexChanged, this, &FanPage::showPoint);
    connect(target_, &QSpinBox::valueChanged, this, &FanPage::updateDraft);
    connect(review_, &QPushButton::clicked, this, &FanPage::confirmTarget);
    preview_->selectPoint = [this](int point, int fan) {
        if (profile_ != "custom")
            return false;
        points_->setCurrentIndex(point);
        fans_->setCurrentIndex(simulated_ ? fan : 0);
        return target_->isEnabled();
    };
    preview_->setTarget = [this](int rpm) { target_->setValue(rpm); };
    preview_->finishDrag = [] {};
    connect(&watcher_, &QFutureWatcherBase::finished, this, [this] {
        if (std::exchange(reload_, false)) {
            loadCurve();
            return;
        }
        showCurve(watcher_.result());
    });
    loadCurve();
}

FanPage::~FanPage()
{
    watcher_.waitForFinished();
}

const std::array<std::optional<int>, 2> &FanPage::curveCeilings() const
{
    return ceilings_;
}

void FanPage::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    if (!simulated_ && curve_.empty() && !watcher_.isRunning() && !writing_)
        loadCurve();
}

void FanPage::setSettings(QSettings &settings)
{
    settings_ = &settings;
}

void FanPage::updateContext(const QString &profile, const QString &fanCondition)
{
    if (profile_ == profile && fanCondition_ == fanCondition)
        return;
    if (profile_ != profile) {
        reapplyPending_ = !profile_.isEmpty() && profile == "custom";
        if (profile != "custom")
            restore_->hide();
    }
    profile_ = profile;
    fanCondition_ = fanCondition;
    syncModeView();
    if (simulated_)
        return;
    ceilings_ = {};
    if (watcher_.isRunning() || writing_)
        reload_ = true;
    else
        loadCurve();
}

void FanPage::syncModeView()
{
    const bool custom = profile_ == "custom";
    const auto mode = custom ? tr("Custom")
        : profile_ == "performance" ? tr("Performance")
        : profile_ == "balanced" ? tr("Balanced")
        : profile_ == "low-power" ? tr("Quiet")
        : profile_ == "max-power" ? tr("Extreme") : tr("Unknown");
    modeStatus_->setText(tr("%1 mode · fan readings").arg(mode));
    curveCard_->setVisible(custom);
    pointDetails_->setVisible(custom && !curve_.empty());
    switchCustom_->setVisible(!custom);
    speedHistory_->setKeys({profile_ + "/fan1", profile_ + "/fan2"});
}

void FanPage::setCustomAvailable(bool available, bool switching)
{
    switchCustom_->setEnabled(available && !switching);
    switchCustom_->setText(switching ? tr("Switching mode…") : tr("Switch to Custom to edit"));
    switchCustom_->setToolTip(available ? QString() : tr("Custom mode requires a supported laptop on AC power."));
}

void FanPage::showProfileResult(const QString &message)
{
    if (!message.isEmpty())
        modeStatus_->setText(message);
}

void FanPage::recordReadings(qint64 timestamp, const legion::Snapshot &snapshot)
{
    history_.record(timestamp, {{profile_ + "/fan1", availableValue(snapshot[legion::FanSpeed])},
                               {profile_ + "/fan2", availableValue(snapshot[legion::SecondFanSpeed])}});
    if (isVisible())
        speedHistory_->refresh();
}

void FanPage::loadCurve()
{
    capability_.clear();
    status_->setText(tr("Reading fan curve…"));
    showPoint();
    const bool simulated = simulated_;
    const bool enteringCustom = reapplyPending_;
    watcher_.setFuture(QtConcurrent::run([simulated, enteringCustom] {
        if (!simulated) {
            if (enteringCustom)
                QThread::msleep(1800); // The controller loads its default table after switching profiles.
            auto points = legion::readFanCurve();
            auto capability = QString::fromLatin1(legion::fanCurveCapability());
            if (capability == "available") {
                const QDBusPendingReply<QString> reply = QDBusConnection::systemBus().call(
                    fanCall(QStringLiteral("FanCurveCapability")), QDBus::Block, 900);
                capability = reply.isError() ? QStringLiteral("service-unavailable") : reply.value();
            }
            return Reading{std::move(points), capability};
        }

        std::vector<legion::FanCurvePoint> points;
        for (int i = 0; i < 7; ++i) {
            const int temp = 35 + i * 10;
            const int fan2 = 700 * i + (i > 0 ? (i / 2) * 100 : 0);
            points.push_back({{i * 17, fan2 * 255 / 10000}, {temp, temp - 3, {}}, {temp - 4, temp - 7, {}},
                              {i * 700, fan2}});
        }
        return Reading{std::move(points), QStringLiteral("available")};
    }));
}

void FanPage::showCurve(Reading reading)
{
    curve_ = std::move(reading.points);
    draftCurve_ = curve_;
    capability_ = reading.capability;
    {
        const QSignalBlocker block(firstTemperature_);
        const int current = curve_.empty() ? 0 : curve_.front().upper[0].value_or(0);
        constexpr int startTemperature = 45;
        const int preferred = settings_ ? settings_->value("fans/customTemperature", startTemperature).toInt()
                                        : startTemperature;
        const int proposed = legion::sharedFanTemperatures(curve_, preferred).empty() ? current : preferred;
        spacedDraft_ = !simulated_ && capability_ == "available" &&
            !legion::sharedFanTemperatures(curve_, proposed).empty();
        const int maximum = curve_.size() < 2 ? 0 : curve_.back().upper[0].value_or(0) - 1;
        firstTemperature_->setEnabled(spacedDraft_);
        firstTemperature_->setRange(std::min(current, startTemperature), std::max(current, maximum));
        firstTemperature_->setValue(spacedDraft_ ? proposed : current);
    }
    ceilings_ = legion::fanCurveCeilings(curve_);
    const int top = spacedDraft_ ? legion::loqStockFanCeilings[0]
        : std::max(ceilings_[0].value_or(0), ceilings_[1].value_or(0));
    const auto scale = top > 0 ? tr("RPM") : tr("PWM duty (%)");
    const auto source = simulated_ ? tr("Simulated curve") : tr("Hardware curve");
    const auto hint = capability_ == "available"
        ? (simulated_ ? tr("Drag the curve or adjust a slider. Save when both fans are ready.")
                      : tr("One shared curve controls both fans. Changing an RPM target can move neighboring steps to keep the curve ordered."))
        : fanMessage(capability_);
    QString status = curve_.empty() ? tr("The driver did not report an active fan curve.")
        : tr("%1 · %2 by CPU temperature step · Fan 1 solid · Fan 2 dashed").arg(source, scale);
    if (!curve_.empty())
        status += '\n' + hint;
    status_->setText(status);
    preview_->setPoints(curve_, top);
    preview_->setVisible(!curve_.empty());
    syncModeView();
    const QSignalBlocker block(points_);
    const int prior = points_->currentIndex();
    points_->clear();
    for (std::size_t i = 0; i < curve_.size(); ++i)
        points_->addItem(tr("Step %1 · %2 °C").arg(i + 1).arg(*curve_[i].upper[0]));
    if (!curve_.empty())
        points_->setCurrentIndex(std::clamp(prior, 0, int(curve_.size()) - 1));
    rebuildFaders();
    showPoint();
    if (!failedRequest_.empty()) {
        QStringList differences;
        if (failedRequest_.size() == curve_.size()) {
            for (std::size_t i = 0; i < curve_.size(); ++i) {
                const auto &requested = failedRequest_[i];
                const auto &actual = curve_[i];
                if (requested.upper[0] == actual.upper[0] && requested.upper[1] == actual.upper[1] &&
                    requested.rpm == actual.rpm)
                    continue;
                const auto summary = [&](const legion::FanCurvePoint &step) {
                    const auto reading = [](std::optional<int> value) {
                        return value ? QString::number(*value) : QStringLiteral("—");
                    };
                    return tr("%1/%2 °C, %3/%4 RPM").arg(reading(step.upper[0]), reading(step.upper[1]),
                                                       reading(step.rpm[0]), reading(step.rpm[1]));
                };
                differences << tr("Step %1 · requested %2 · read back %3")
                    .arg(i + 1).arg(summary(requested), summary(actual));
            }
        } else {
            differences << tr("The current fan table could not be compared with the request.");
        }
        if (!differences.isEmpty())
            feedback_->setText(feedback_->text() + '\n' + differences.join('\n'));
        failedRequest_.clear();
    }
    restore_->setEnabled(capability_ == "available" && !writing_);
    reapplySavedCurve();
}

void FanPage::rebuildFaders()
{
    while (auto *item = faderLayout_->takeAt(0)) {
        item->widget()->hide();
        item->widget()->deleteLater();
        delete item;
    }
    faders_.clear();
    targets_.clear();
    temperatureLabels_.clear();
    for (int i = 0; i < int(curve_.size()); ++i) {
        auto *column = new QWidget;
        auto *layout = new QVBoxLayout(column);
        layout->setContentsMargins(2, 0, 2, 0);
        auto *value = new QLabel;
        value->setAlignment(Qt::AlignCenter);
        layout->addWidget(value);
        auto *slider = new QSlider(Qt::Vertical);
        slider->setMinimumHeight(94);
        slider->setAccessibleName(tr("Target at %1 °C, step %2 (hundreds of RPM)").arg(*curve_[i].upper[0]).arg(i+1));
        layout->addWidget(slider, 1, Qt::AlignHCenter);
        auto *temperature = new QLabel(tr("%1 °C").arg(*curve_[i].upper[0]));
        temperature->setAlignment(Qt::AlignCenter);
        temperatureLabels_.push_back(temperature);
        layout->addWidget(temperature);
        faderLayout_->addWidget(column, 1);
        faders_.push_back(slider);
        targets_.push_back(value);
        connect(slider, &QSlider::valueChanged, this, [this, i](int value) {
            points_->setCurrentIndex(i);
            target_->setValue(value * 100);
            syncFaders();
        });

    }
}

std::optional<std::pair<int, int>> FanPage::targetRange(int point, int fan) const
{
    if (!spacedDraft_)
        return legion::fanTargetRange(draftCurve_, point, fan);
    if (point < 0 || std::size_t(point) >= draftCurve_.size() ||
        draftCurve_[point].upper[0] == draftCurve_.back().upper[0] ||
        !draftCurve_.front().rpm[0] || !draftCurve_[point].rpm[0])
        return {};
    return std::pair{0, legion::loqStockFanCeilings[0]};
}

void FanPage::syncFaders()
{
    const int fan = fans_->currentIndex();
    for (int i = 0; i < int(faders_.size()); ++i) {
        const auto range = targetRange(i, fan);
        const auto rpm = draftCurve_[i].rpm[fan];
        const auto display = i == points_->currentIndex() && rpm ? target_->value() : rpm.value_or(0);
        const QSignalBlocker block(faders_[i]);
        const int ceiling = spacedDraft_ ? legion::loqStockFanCeilings[0] : ceilings_[fan].value_or(0);
        faders_[i]->setRange(0, ceiling / 100);
        faders_[i]->setValue(display / 100);
        faders_[i]->setEnabled(profile_ == "custom" && capability_ == "available" && !writing_ &&
                              range && range->first < range->second);
        targets_[i]->setText(rpm ? tr("%1 RPM").arg(display) : tr("—"));
        faders_[i]->setToolTip(range ? tr("%1–%2 RPM").arg(range->first).arg(range->second) : tr("Fixed target"));
    }
}

void FanPage::showPoint()
{
    const int index = points_->currentIndex();
    const int selectedFan = fans_->currentIndex();
    const bool editable = profile_ == "custom" && capability_ == "available" && !writing_;
    const auto range = targetRange(index, selectedFan);
    const bool active = editable && range && range->first < range->second;
    fans_->setEnabled(editable);
    points_->setEnabled(!writing_);
    target_->setEnabled(active);
    if (index < 0 || std::size_t(index) >= curve_.size())
        return;
    const auto &point = curve_[index];
    const auto rpm = draftCurve_[index].rpm[selectedFan];
    {
        const QSignalBlocker block(target_);
        if (range)
            target_->setRange(range->first, range->second);
        else
            target_->setRange(rpm.value_or(0), rpm.value_or(0));
        target_->setSpecialValueText(rpm ? QString() : tr("Unavailable"));
        target_->setValue(rpm.value_or(0));
    }
    target_->setToolTip(active ? tr("Allowed range %1–%2 RPM in 100 RPM steps").arg(range->first).arg(range->second)
                              : tr("This target is fixed under the current curve and power conditions."));
    for (std::size_t fan = 0; fan < point.pwm.size(); ++fan) {
        details_[fan]->setText(point.rpm[fan] ? tr("%1 RPM").arg(*point.rpm[fan])
            : point.pwm[fan] ? tr("%1 duty").arg(formatPercent(*point.pwm[fan] * 100.0 / 255))
                             : tr("Unavailable"));
    }
    for (std::size_t sensor = 0; sensor < point.upper.size(); ++sensor) {
        const auto temperature = [&](std::optional<int> value) {
            return value ? tr("%1 °C").arg(*value) : tr("Unavailable");
        };
        details_[sensor + 2]->setText(tr("Rise %1 · Fall %2")
            .arg(temperature(point.upper[sensor]), temperature(point.lower[sensor])));
    }
    updateDraft();
}

void FanPage::updateDraft()
{
    const int point = points_->currentIndex();
    const int fan = fans_->currentIndex();
    if (point < 0 || point >= int(curve_.size()))
        return;
    const int rpm = target_->value();
    const bool valid = rpm % 100 == 0;
    const auto temperatures = spacedDraft_
        ? legion::sharedFanTemperatures(curve_, firstTemperature_->value()) : std::vector<int>{};
    for (std::size_t i = 0; i < draftCurve_.size(); ++i)
        draftCurve_[i].upper[0] = temperatures.empty() ? curve_[i].upper[0] : std::optional{temperatures[i]};

    if (!temperatures.empty()) {
        legion::setSharedDraftRpm(draftCurve_, target_->isEnabled() && valid ? point : -1, rpm);
    } else if (!spacedDraft_ && target_->isEnabled() && valid) {
        draftCurve_[point].rpm[fan] = rpm;
    }

    int visible = int(curve_.size());
    if (spacedDraft_) {
        const auto maximum = draftCurve_.back().upper[0];
        const auto firstMaximum = std::ranges::find_if(draftCurve_, [maximum](const auto &step) {
            return step.upper[0] == maximum;
        });
        visible = int(std::distance(draftCurve_.begin(), firstMaximum)) + 1;
    }
    const int selected = std::min(point, visible - 1);
    {
        const QSignalBlocker block(points_);
        while (points_->count() > visible)
            points_->removeItem(points_->count() - 1);
        while (points_->count() < visible)
            points_->addItem(QString());
        points_->setCurrentIndex(selected);
        for (int i = 0; i < int(draftCurve_.size()); ++i) {
            faders_[i]->parentWidget()->setVisible(i < visible);
            const int temperature = *draftCurve_[i].upper[0];
            temperatureLabels_[i]->setText(tr("%1 °C").arg(temperature));
            if (i < visible)
                points_->setItemText(i, tr("Step %1 · %2 °C").arg(i + 1).arg(temperature));
        }
    }
    if (selected != point) {
        showPoint();
        return;
    }
    if (spacedDraft_) {
        const auto range = targetRange(selected, fan);
        target_->setEnabled(capability_ == "available" && !writing_ && range && range->first < range->second);
        const QSignalBlocker block(target_);
        if (const auto speed = draftCurve_[selected].rpm[fan]) {
            if (range)
                target_->setRange(range->first, range->second);
            else
                target_->setRange(*speed, *speed);
            if (valid || !range)
                target_->setValue(*speed);
        }
    }
    syncFaders();
    bool changed = false;
    for (std::size_t i = 0; i < curve_.size(); ++i)
        changed |= curve_[i].upper[0] != draftCurve_[i].upper[0] || curve_[i].rpm[0] != draftCurve_[i].rpm[0]
            || (!spacedDraft_ && curve_[i].rpm[1] != draftCurve_[i].rpm[1]);
    const bool unsaved = !simulated_ && settings_ && !settings_->contains("fans/customTemperature");
    review_->setEnabled((changed || unsaved) && valid && (!spacedDraft_ || !temperatures.empty()) &&
                        capability_ == "available" && !writing_);
    discard_->setEnabled(changed && !writing_);
    preview_->previewCurve({draftCurve_.begin(), draftCurve_.begin() + visible});
    preview_->setSelection(point, fan, std::nullopt);
}

void FanPage::confirmTarget()
{
    if (!review_->isEnabled())
        return;
    if (!simulated_) {
        QList<int> speeds;
        for (std::size_t i = 1; i + 1 < draftCurve_.size(); ++i)
            speeds << draftCurve_[i].rpm[0].value_or(-1);
        if (QMessageBox::question(this, tr("Save shared fan curve"),
                tr("Apply this curve to both fans and reapply it whenever Custom mode becomes active?"),
                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) == QMessageBox::Yes
                && review_->isEnabled())
            applySharedCurve(firstTemperature_->value(), speeds, true, spacedDraft_,
                             spacedDraft_ ? draftCurve_.front().rpm[0] : std::nullopt);
        return;
    }
    QList<int> fields;
    QStringList changes;
    for (int i = 0; i < int(curve_.size()); ++i) {
        for (int fan = 0; fan < 2; ++fan) {
            const auto &before = curve_[i];
            const auto rpm = draftCurve_[i].rpm[fan];
            if (!rpm || rpm == before.rpm[fan] || !before.pwm[fan] || !before.upper[0])
                continue;
            fields << i << fan << *before.pwm[fan] << *before.upper[0] << *rpm;
            changes << tr("Fan %1 · step %2 · %3 °C: %4 → %5 RPM")
                .arg(fan + 1).arg(i + 1).arg(*before.upper[0]).arg(*before.rpm[fan]).arg(*rpm);
        }
    }
    if (fields.isEmpty() || QMessageBox::question(this, tr("Save custom fan curve"),
        changes.join('\n'), QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes
        || !review_->isEnabled())
        return;
    auto updated = draftCurve_;
    for (qsizetype i = 0; i < fields.size(); i += 5)
        updated[fields[i]].pwm[fields[i+1]] = fields[i+4] * 255 / 10000;
    showCurve({std::move(updated), capability_});
    feedback_->setText(tr("Simulated curve saved."));
}

void FanPage::reapplySavedCurve()
{
    if (simulated_ || !reapplyPending_ || !settings_ || capability_ != "available" || writing_)
        return;
    reapplyPending_ = false;
    if (!settings_->contains("fans/customTemperature"))
        return;
    if (settings_->contains("fans/customTerminalCelsius") &&
        (curve_.empty() || curve_.back().upper[0] != settings_->value("fans/customTerminalCelsius").toInt())) {
        feedback_->setText(tr("The saved curve does not match the current firmware temperature ceiling."));
        return;
    }
    QList<int> speeds;
    for (const auto &value : settings_->value("fans/customSpeeds").toList())
        speeds << value.toInt();
    const auto firstRpm = settings_->contains("fans/customFirstRpm")
        ? std::optional{settings_->value("fans/customFirstRpm").toInt()} : std::nullopt;
    applySharedCurve(settings_->value("fans/customTemperature").toInt(), speeds, false,
                     settings_->value("fans/customSpacedSteps", false).toBool(), firstRpm);
}

void FanPage::restorePreviousCurve()
{
    if (writing_ || capability_ != "available" || !restore_->isVisible() ||
        QMessageBox::question(this, tr("Restore previous fan targets"),
            tr("Restore the RPM targets that were active before the failed write?"),
            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes ||
        writing_ || capability_ != "available" || !restore_->isVisible())
        return;
    writing_ = true;
    restore_->hide();
    showPoint();
    auto *call = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(
        fanCall(QStringLiteral("RestorePreviousFanCurve")), 30000), this);
    connect(call, &QDBusPendingCallWatcher::finished, this, [this, call] {
        const QDBusPendingReply<QString> reply = *call;
        call->deleteLater();
        writing_ = false;
        const auto result = reply.isError() ? QStringLiteral("unknown-outcome") : reply.value();
        feedback_->setText(result == "confirmed" ? tr("Previous fan targets restored and verified.") : fanMessage(result));
        loadCurve();
    });
}

void FanPage::applySharedCurve(int temperature, const QList<int> &speeds, bool save, bool spaced,
                               std::optional<int> firstRpm)
{
    if (curve_.size() < 3 || !curve_.front().upper[0] || (firstRpm && !curve_.front().pwm[0]) ||
        speeds.size() != qsizetype(curve_.size() - 2)) {
        feedback_->setText(tr("The saved curve does not match the current hardware table."));
        return;
    }
    QList<int> fields;
    QVariantList savedSpeeds;
    for (qsizetype i = 0; i < speeds.size(); ++i) {
        const auto &point = curve_[i+1];
        if (!point.pwm[0] || !point.upper[0])
            return;
        fields << *point.pwm[0] << *point.upper[0] << speeds[i];
        savedSpeeds << speeds[i];
    }
    auto requested = curve_;
    const auto temperatures = spaced ? legion::sharedFanTemperatures(curve_, temperature) : std::vector<int>{};
    for (std::size_t i = 0; i < requested.size(); ++i) {
        auto &step = requested[i];
        if (!temperatures.empty() && i + 1 < requested.size())
            step.upper[0] = step.upper[1] = temperatures[i];
        else if (!spaced && i == 0)
            step.upper[0] = step.upper[1] = temperature;
        auto rpm = step.rpm[0];
        if (i == 0 && firstRpm)
            rpm = firstRpm;
        else if (i > 0 && i + 1 < requested.size())
            rpm = speeds[qsizetype(i - 1)];
        if (!temperatures.empty() && temperatures[i] == temperatures.back())
            rpm = legion::loqStockFanCeilings[0];
        step.rpm.fill(rpm);
    }
    const auto terminal = curve_.back().upper[0];
    restore_->hide();
    writing_ = true;
    firstTemperature_->setEnabled(false);
    showPoint();
    feedback_->setText(save ? tr("Applying shared curve…") : tr("Reapplying saved Custom curve…"));
    auto message = fanCall(firstRpm ? QStringLiteral("SetSharedFanCurveWithFirstTarget")
        : spaced ? QStringLiteral("SetSharedFanCurveSpaced") : QStringLiteral("SetSharedFanCurve"));
    QVariantList arguments{*curve_.front().upper[0], temperature};
    if (firstRpm)
        arguments << *curve_.front().pwm[0] << *firstRpm;
    arguments << QVariant::fromValue(fields);
    message.setArguments(arguments);
    auto *call = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(message, 30000), this);
    connect(call, &QDBusPendingCallWatcher::finished, this, [this, call, save, spaced, temperature, savedSpeeds, firstRpm, terminal, requested = std::move(requested)] {
        const QDBusPendingReply<QString> reply = *call;
        call->deleteLater();
        writing_ = false;
        reload_ = false;
        const auto result = reply.isError() ? QStringLiteral("unknown-outcome") : reply.value();
        if (result == "partial-application" || result == "partial-recovery-available" || result == "unknown-outcome")
            failedRequest_ = std::move(requested);
        restore_->setVisible(result == "partial-recovery-available" && profile_ == "custom");
        if (result == "confirmed" && save && settings_) {
            settings_->setValue("fans/customTemperature", temperature);
            settings_->setValue("fans/customSpeeds", savedSpeeds);
            settings_->setValue("fans/customSpacedSteps", spaced);
            if (terminal)
                settings_->setValue("fans/customTerminalCelsius", *terminal);
            else
                settings_->remove("fans/customTerminalCelsius");
            if (firstRpm)
                settings_->setValue("fans/customFirstRpm", *firstRpm);
            else
                settings_->remove("fans/customFirstRpm");
            settings_->sync();
            feedback_->setText(settings_->status() == QSettings::NoError
                ? tr("Shared curve applied and saved.") : tr("Shared curve applied. Saving to disk failed."));
        } else {
            feedback_->setText(result == "confirmed" ? tr("Saved Custom curve verified.") : fanMessage(result));
        }
        loadCurve();
    });
}
