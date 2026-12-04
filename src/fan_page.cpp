#include "fan_page.h"
#include "ui_format.h"

#include <QComboBox>
#include <QFormLayout>
#include <QFrame>
#include <QLabel>
#include <QPainter>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QtConcurrentRun>
#include <algorithm>
#include <utility>

class FanPreview final : public QWidget {
public:
    explicit FanPreview(QWidget *parent = nullptr) : QWidget(parent)
    {
        setMinimumHeight(220);
        setAccessibleName(tr("Active fan curve by upper CPU temperature"));
    }

    void setPoints(std::vector<legion::FanCurvePoint> points, int rpmCeiling)
    {
        points_ = std::move(points);
        rpmCeiling_ = rpmCeiling;
        update();
    }

    void setSelectedPoint(int index)
    {
        selected_ = index;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const auto area = QRectF(rect()).adjusted(68, 14, -24, -27);
        int low = 127;
        int high = 0;
        for (const auto &point : points_) {
            if (point.upper[0]) {
                low = std::min(low, *point.upper[0]);
                high = std::max(high, *point.upper[0]);
            }
        }
        low = std::max(0, low - 5);
        high = std::max(high + 5, low + 1);
        const auto &palette = window()->palette();
        const double topSpeed = rpmCeiling_ > 0 ? rpmCeiling_ : 100;
        for (int tick = 0; tick <= 4; ++tick) {
            const auto y = area.bottom() - area.height() * tick / 4;
            painter.setPen(palette.color(QPalette::Mid));
            painter.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
            painter.setPen(palette.color(QPalette::Text));
            painter.drawText(QPointF(0, y + 4), QStringLiteral("%1%2")
                .arg(qRound(topSpeed * tick / 4)).arg(rpmCeiling_ > 0 ? tr(" RPM") : "%"));
        }
        painter.drawText(QPointF(area.left(), area.bottom() + 19), tr("%1 °C").arg(low));
        painter.drawText(QRectF(0, area.bottom(), width(), 25), Qt::AlignRight | Qt::AlignVCenter, tr("%1 °C").arg(high));
        const bool dark = palette.color(QPalette::Window).lightness() < 128;
        const std::array colors{QColor(dark ? "#60a5fa" : "#416786"), QColor(dark ? "#2dd4bf" : "#367267")};
        for (std::size_t fan = 0; fan < colors.size(); ++fan) {
            painter.setPen(QPen(colors[fan], 2));
            std::optional<QPointF> prior;
            for (std::size_t i = 0; i < points_.size(); ++i) {
                const auto &point = points_[i];
                const auto value = rpmCeiling_ > 0 ? point.rpm[fan] : point.pwm[fan];
                if (!value || !point.upper[0]) {
                    prior.reset();
                    continue;
                }
                const double scaled = rpmCeiling_ > 0 ? *value / topSpeed : *value / 255.0;
                const QPointF current(area.left() + area.width() * (*point.upper[0] - low) / (high - low),
                                      area.bottom() - area.height() * scaled);
                if (prior)
                    painter.drawLine(*prior, current);
                const int radius = int(i) == selected_ ? 5 : 2;
                painter.drawEllipse(current, radius, radius);
                prior = current;
            }
        }
    }

private:
    std::vector<legion::FanCurvePoint> points_;
    int rpmCeiling_ = 0;
    int selected_ = 0;
};

FanPage::FanPage(bool simulated, QWidget *parent) : QWidget(parent), simulated_(simulated)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 20, 24, 24);
    layout->setSpacing(14);
    auto *curveCard = new QFrame;
    curveCard->setObjectName("panel");
    auto *curveLayout = new QVBoxLayout(curveCard);
    curveLayout->setContentsMargins(16, 14, 16, 14);
    auto *title = new QLabel(tr("Fan curve"));
    title->setObjectName("panelTitle");
    curveLayout->addWidget(title);
    status_ = new QLabel(tr("Reading fan curve…"));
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
    auto *pointTitle = new QLabel(tr("Curve point details"));
    pointTitle->setObjectName("panelTitle");
    pointLayout->addWidget(pointTitle);
    auto *form = new QFormLayout;
    form->setVerticalSpacing(9);
    pointLayout->addLayout(form);
    points_ = new QComboBox;
    points_->setAccessibleName(tr("Curve point"));
    form->addRow(tr("Curve point"), points_);
    const std::array labels{tr("Fan 1 target"), tr("Fan 2 target"), tr("CPU thresholds"),
                            tr("GPU thresholds"), tr("Controller thresholds")};
    for (std::size_t i = 0; i < labels.size(); ++i) {
        details_[i] = new QLabel;
        details_[i]->setAccessibleName(labels[i]);
        form->addRow(labels[i], details_[i]);
    }
    layout->addWidget(pointDetails);
    pointDetails->hide();

    connect(points_, &QComboBox::currentIndexChanged, this, &FanPage::showPoint);
    connect(&watcher_, &QFutureWatcherBase::finished, this, [this] {
        if (reload_) {
            reload_ = false;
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

void FanPage::updateProfile(const QString &profile)
{
    const auto old = std::exchange(profile_, profile);
    if (simulated_ || old.isEmpty() || old == profile || profile == tr("Unavailable"))
        return;
    ceilings_ = {};
    if (watcher_.isRunning())
        reload_ = true;
    else
        loadCurve();
}

void FanPage::loadCurve()
{
    status_->setText(tr("Reading fan curve…"));
    preview_->hide();
    points_->parentWidget()->hide();
    const bool simulated = simulated_;
    watcher_.setFuture(QtConcurrent::run([simulated] {
        if (!simulated)
            return legion::readFanCurve();

        std::vector<legion::FanCurvePoint> points;
        for (int i = 0; i < 7; ++i) {
            const int temp = 35 + i * 10;
            points.push_back({{i * 17, i * 19}, {temp, temp - 3, {}}, {temp - 4, temp - 7, {}}, {i * 700, i * 750}});
        }
        return points;
    }));
}

void FanPage::showCurve(const std::vector<legion::FanCurvePoint> &points)
{
    curve_ = points;
    ceilings_ = legion::fanCurveCeilings(points);
    const int top = std::max(ceilings_[0].value_or(0), ceilings_[1].value_or(0));
    const auto scale = top > 0 ? tr("Active curve ceiling: %1 RPM").arg(top)
                               : tr("PWM duty · RPM calibration unavailable");
    const auto source = simulated_ ? tr("Simulated curve") : tr("Active hardware curve");
    status_->setText(points.empty() ? tr("The driver did not report a complete active fan curve.")
                                    : tr("%1 · %2 · Fan 1 blue · Fan 2 teal").arg(source, scale));
    preview_->setPoints(points, top);
    preview_->setVisible(!points.empty());
    points_->parentWidget()->setVisible(!points.empty());
    const QSignalBlocker block(points_);
    points_->clear();
    for (std::size_t i = 0; i < points.size(); ++i)
        points_->addItem(tr("Point %1").arg(i + 1));
    showPoint(points.empty() ? -1 : 0);
}

void FanPage::showPoint(int index)
{
    if (index < 0 || std::size_t(index) >= curve_.size())
        return;
    const auto &point = curve_[index];
    preview_->setSelectedPoint(index);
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
}
