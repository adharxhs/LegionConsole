#include "fan_page.h"
#include "control/charging_bus.h"
#include "ui_format.h"

#include <QComboBox>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QFormLayout>
#include <QFrame>
#include <QLabel>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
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
        const int maxValue = rpmCeiling_ > 0 ? rpmCeiling_ : 100;
        for (int tick = 0; tick <= 4; ++tick) {
            const auto y = area.bottom() - area.height() * tick / 4;
            painter.setPen(palette.color(QPalette::Mid));
            painter.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
            painter.setPen(palette.color(QPalette::Text));
            painter.drawText(QRectF(0, y - 10, area.left() - 8, 20), Qt::AlignRight | Qt::AlignVCenter,
                             QString::number(qRound(maxValue * tick / 4.0)));
        }
        const int labelEvery = std::max(1, int(std::ceil(41 / std::max(1.0, stepWidth()))));
        for (int i = 0; i < int(points_.size()); ++i) {
            if (i % labelEvery != 0 && i != selected_)
                continue;
            if (i != selected_ && selected_ >= 0 && std::abs(xFor(i) - xFor(selected_)) < 39)
                continue;
            if (points_[i].upper[0])
                painter.drawText(QRectF(xFor(i) - 21, area.bottom() + 6, 42, 20), Qt::AlignCenter,
                                 tr("%1°").arg(*points_[i].upper[0]));
        }

        const std::array fanColors{palette.highlight().color(), QColor("#83daca")};
        for (int fan = 0; fan < int(fanColors.size()); ++fan) {
            const auto color = fanColors[fan];
            const QPen line(color, 2, fan == 0 ? Qt::SolidLine : Qt::DashLine);
            std::optional<QPointF> prior;
            for (int i = 0; i < int(points_.size()); ++i) {
                const auto current = position(i, fan);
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
        const int point = std::clamp(qRound((event->position().x() - xFor(0)) / std::max(1.0, stepWidth())),
                                     0, int(points_.size()) - 1);
        int selectedFan = -1;
        double nearest = 13;
        for (const int fan : {fan_, 1 - fan_}) {
            if (const auto location = position(point, fan)) {
                const double distance = QLineF(*location, event->position()).length();
                if (distance < nearest) {
                    selectedFan = fan;
                    nearest = distance;
                }
            }
        }
        if (selectedFan >= 0) {
            dragged_ = false;
            dragStart_ = event->position().y();
            dragging_ = selectPoint(point, selectedFan);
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
    QRectF plotArea() const { return QRectF(rect()).adjusted(54, 14, -22, -29); }
    double stepWidth() const { return plotArea().width() / std::max(1, int(points_.size()) - 1); }
    double xFor(int point) const
    {
        return points_.size() == 1 ? plotArea().center().x() : plotArea().left() + stepWidth() * point;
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
    auto *curveCard = new QFrame;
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
    pointDetails->setObjectName("panel");
    auto *pointLayout = new QVBoxLayout(pointDetails);
    pointLayout->setContentsMargins(16, 14, 16, 14);
    auto *pointTitle = new QLabel(tr("Curve point"));
    pointTitle->setObjectName("panelTitle");
    pointLayout->addWidget(pointTitle);
    auto *form = new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    form->setVerticalSpacing(9);
    pointLayout->addLayout(form);
    points_ = new QComboBox;
    points_->setObjectName("fanCurvePoint");
    points_->setAccessibleName(tr("Temperature step"));
    form->addRow(tr("Temperature step"), points_);
    const std::array labels{tr("Fan 1 target"), tr("Fan 2 target"), tr("CPU thresholds"),
                            tr("GPU thresholds"), tr("Controller thresholds")};
    for (std::size_t i = 0; i < labels.size(); ++i) {
        details_[i] = new QLabel;
        details_[i]->setAccessibleName(labels[i]);
        details_[i]->setWordWrap(true);
        form->addRow(labels[i], details_[i]);
    }

    fans_ = new QComboBox;
    fans_->setObjectName("fanCurveFan");
    fans_->setAccessibleName(tr("Fan to edit"));
    fans_->addItems({tr("Fan 1"), tr("Fan 2")});
    form->addRow(tr("Fan to edit"), fans_);
    target_ = new QSpinBox;
    target_->setObjectName("fanTargetRpm");
    target_->setAccessibleName(tr("New fan target"));
    target_->setSuffix(tr(" RPM"));
    target_->setSingleStep(100);
    target_->setKeyboardTracking(false);
    form->addRow(tr("New fan target"), target_);
    review_ = new QPushButton(tr("Review speed change"));
    review_->setObjectName("reviewFanTarget");
    review_->setEnabled(false);
    pointLayout->addWidget(review_, 0, Qt::AlignLeft);
    feedback_ = new QLabel;
    feedback_->setWordWrap(true);
    pointLayout->addWidget(feedback_);
    layout->addWidget(pointDetails);
    pointDetails->hide();

    connect(points_, &QComboBox::currentIndexChanged, this, &FanPage::showPoint);
    connect(fans_, &QComboBox::currentIndexChanged, this, &FanPage::showPoint);
    connect(target_, &QSpinBox::valueChanged, this, &FanPage::updateDraft);
    connect(review_, &QPushButton::clicked, this, &FanPage::confirmTarget);
    preview_->selectPoint = [this](int point, int fan) {
        points_->setCurrentIndex(point);
        fans_->setCurrentIndex(fan);
        return target_->isEnabled();
    };
    preview_->setTarget = [this](int rpm) { target_->setValue(rpm); };
    preview_->finishDrag = [this] { confirmTarget(); };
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
    if (!simulated_ && !watcher_.isRunning() && !writing_)
        loadCurve();
}

void FanPage::updateContext(const QString &profile, const QString &fanCondition)
{
    if (simulated_ || (profile_ == profile && fanCondition_ == fanCondition))
        return;
    profile_ = profile;
    fanCondition_ = fanCondition;
    ceilings_ = {};
    if (watcher_.isRunning() || writing_)
        reload_ = true;
    else
        loadCurve();
}

void FanPage::loadCurve()
{
    capability_.clear();
    status_->setText(tr("Reading fan curve…"));
    showPoint();
    const bool simulated = simulated_;
    watcher_.setFuture(QtConcurrent::run([simulated] {
        if (!simulated) {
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
    capability_ = reading.capability;
    ceilings_ = legion::fanCurveCeilings(curve_);
    const int top = ceilings_[0] && ceilings_[1] ? std::max(*ceilings_[0], *ceilings_[1])
                                                 : ceilings_[0].value_or(0);
    const auto scale = top > 0 ? tr("RPM") : tr("PWM duty (%)");
    const auto source = simulated_ ? tr("Simulated curve") : tr("Active hardware curve");
    const auto hint = capability_ == "available"
        ? tr("Drag a point vertically or enter a target below. First and last targets are fixed.")
        : fanMessage(capability_);
    QString status = curve_.empty() ? tr("The driver did not report an active fan curve.")
        : tr("%1 · %2 by CPU temperature step · Fan 1 solid · Fan 2 dashed").arg(source, scale);
    if (!curve_.empty())
        status += '\n' + hint;
    status_->setText(status);
    preview_->setPoints(curve_, top);
    preview_->setVisible(!curve_.empty());
    points_->parentWidget()->setVisible(!curve_.empty());
    const QSignalBlocker block(points_);
    const int prior = points_->currentIndex();
    points_->clear();
    for (std::size_t i = 0; i < curve_.size(); ++i)
        points_->addItem(tr("Step %1 · %2 °C").arg(i + 1).arg(*curve_[i].upper[0]));
    if (!curve_.empty())
        points_->setCurrentIndex(std::clamp(prior, 0, int(curve_.size()) - 1));
    showPoint();
}

void FanPage::showPoint()
{
    const int index = points_->currentIndex();
    const int selectedFan = fans_->currentIndex();
    const bool editable = capability_ == "available" && !writing_;
    const auto range = legion::fanTargetRange(curve_, index, selectedFan);
    const bool active = editable && range && range->first < range->second;
    fans_->setEnabled(editable);
    points_->setEnabled(!writing_);
    target_->setEnabled(active);
    if (index < 0 || std::size_t(index) >= curve_.size())
        return;
    const auto &point = curve_[index];
    const auto rpm = point.rpm[selectedFan];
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
            : point.pwm[fan] ? tr("%1% duty").arg(formatNumber(*point.pwm[fan] * 100.0 / 255))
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
    const bool changed = target_->isEnabled() && rpm != curve_[point].rpm[fan];
    review_->setEnabled(changed && rpm % 100 == 0);
    preview_->setSelection(point, fan, changed ? std::optional(rpm) : std::nullopt);
    review_->setToolTip(changed && rpm % 100 != 0 ? tr("Enter a multiple of 100 RPM.") : QString());
}

void FanPage::confirmTarget()
{
    if (!review_->isEnabled())
        return;
    const int point = points_->currentIndex();
    const int fan = fans_->currentIndex();
    const int rpm = target_->value();
    const auto before = curve_[point];
    if (!before.pwm[fan] || !before.upper[0] || !before.rpm[fan])
        return;
    const auto question = tr("Change Fan %1 at step %2 (%3 °C) from %4 to %5 RPM?")
        .arg(fan + 1).arg(point + 1).arg(*before.upper[0]).arg(*before.rpm[fan]).arg(rpm);
    if (QMessageBox::question(this, tr("Confirm fan target"), question,
                              QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
        return;
    if (!review_->isEnabled() || points_->currentIndex() != point || fans_->currentIndex() != fan
        || target_->value() != rpm || curve_[point].pwm[fan] != before.pwm[fan]
        || curve_[point].upper[0] != before.upper[0])
        return;

    if (simulated_) {
        auto updated = curve_;
        updated[point].rpm[fan] = rpm;
        updated[point].pwm[fan] = rpm * 255 / 10000;
        showCurve({std::move(updated), capability_});
        feedback_->setText(tr("Simulated fan target updated."));
        return;
    }

    writing_ = true;
    showPoint();
    feedback_->setText(tr("Waiting for authorization and driver readback…"));
    auto message = fanCall(QStringLiteral("SetFanTarget"));
    message.setArguments({point, fan, *before.pwm[fan], *before.upper[0], rpm});
    message.setInteractiveAuthorizationAllowed(true);
    auto *call = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(message, 95000), this);
    connect(call, &QDBusPendingCallWatcher::finished, this, [this, call] {
        const QDBusPendingReply<QString> reply = *call;
        call->deleteLater();
        writing_ = false;
        reload_ = false;
        feedback_->setText(fanMessage(reply.isError() ? QStringLiteral("unknown-outcome") : reply.value()));
        loadCurve();
    });
}
