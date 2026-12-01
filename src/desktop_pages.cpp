#include "desktop_pages.h"
#include "desktop_controls.h"

#include <QFutureWatcher>
#include <QGuiApplication>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QShowEvent>
#include <QSpinBox>
#include <QSlider>
#include <QVBoxLayout>
#include <QtConcurrentRun>
#include <algorithm>

namespace {

using legion::DesktopAction;
using legion::DesktopControl;
using legion::DesktopOutcome;
using legion::DesktopResult;
using legion::DesktopLevel;

class LevelControl final : public QWidget {
public:
    LevelControl(const QString &title, DesktopControl device, bool simulated, const QString &unavailable)
        : device_(device), simulated_(simulated), unavailable_(unavailable)
    {
        const bool audio = device == DesktopControl::Output || device == DesktopControl::Microphone;
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        auto *heading = new QLabel(title);
        heading->setObjectName("panelTitle");
        layout->addWidget(heading);
        confirmed_ = new QLabel(tr("Waiting for data"));
        confirmed_->setAccessibleName(title);
        layout->addWidget(confirmed_);
        auto *row = new QHBoxLayout;
        value_ = new QSpinBox;
        value_->setAccessibleName(tr("%1 level").arg(title));
        if (audio || device == DesktopControl::ScreenBrightness)
            value_->setSuffix("%");
        slider_ = new QSlider(Qt::Horizontal);
        slider_->setAccessibleName(tr("%1 slider").arg(title));
        connect(value_, &QSpinBox::valueChanged, slider_, &QSlider::setValue);
        connect(slider_, &QSlider::valueChanged, value_, &QSpinBox::setValue);
        apply_ = new QPushButton(tr("Apply"));
        apply_->setProperty("primaryAction", true);
        apply_->setAccessibleName(tr("Apply %1 level").arg(title));
        mute_ = new QPushButton(tr("Mute"));
        mute_->setAccessibleName(tr("Toggle %1 mute").arg(title));
        mute_->setVisible(audio);
        refresh_ = new QPushButton(tr("Refresh"));
        refresh_->setAccessibleName(tr("Refresh %1").arg(title));
        row->addWidget(slider_, 1);
        row->addWidget(value_);
        row->addWidget(apply_);
        row->addWidget(mute_);
        row->addWidget(refresh_);
        layout->addLayout(row);
        status_ = new QLabel;
        status_->setWordWrap(true);
        layout->addWidget(status_);
        updateControls();

        connect(refresh_, &QPushButton::clicked, this, [this] { run(DesktopAction::Read); });
        connect(apply_, &QPushButton::clicked, this, [this] { run(DesktopAction::SetLevel, value_->value()); });
        connect(mute_, &QPushButton::clicked, this, [this] {
            if (last_ && last_->muted)
                run(DesktopAction::SetMuted, !*last_->muted);
        });
        connect(&watcher_, &QFutureWatcherBase::finished, this, [this] {
            finish(watcher_.result());
        });
    }

    ~LevelControl() override
    {
        watcher_.waitForFinished();
    }

protected:
    void showEvent(QShowEvent *event) override
    {
        QWidget::showEvent(event);
        run(DesktopAction::Read);
    }

private:
    void updateControls()
    {
        value_->setEnabled(last_.has_value() && !busy_);
        slider_->setEnabled(last_.has_value() && !busy_);
        apply_->setEnabled(last_.has_value() && !busy_);
        mute_->setEnabled(last_ && last_->muted.has_value() && !busy_);
        refresh_->setEnabled(!busy_);
    }

    void run(DesktopAction action, int value = 0)
    {
        if (busy_)
            return;
        busy_ = true;
        updateControls();
        if (simulated_) {
            if (!simulatedLevel_) {
                if (device_ == DesktopControl::KeyboardBrightness)
                    simulatedLevel_ = DesktopLevel{1, 0, 2, {}};
                else if (device_ == DesktopControl::ScreenBrightness)
                    simulatedLevel_ = DesktopLevel{55, 5, 100, {}};
                else
                    simulatedLevel_ = DesktopLevel{65, 0, 100, false};
            }
            if (action == DesktopAction::SetLevel)
                simulatedLevel_->value = value;
            if (action == DesktopAction::SetMuted)
                simulatedLevel_->muted = bool(value);
            finish({simulatedLevel_, action == DesktopAction::Read ? DesktopOutcome::Read : DesktopOutcome::Confirmed});
            return;
        }

        const auto device = device_;
        watcher_.setFuture(QtConcurrent::run([device, action, value] {
            return legion::desktopControl(device, action, value);
        }));
    }

    void finish(const DesktopResult &result)
    {
        busy_ = false;
        last_ = result.level;
        if (last_) {
            slider_->setRange(last_->minimum, last_->maximum);
            value_->setRange(last_->minimum, last_->maximum);
            value_->setValue(std::clamp(last_->value, last_->minimum, last_->maximum));
            if (last_->muted) {
                confirmed_->setText(tr("Current: %1% · %2")
                    .arg(last_->value).arg(*last_->muted ? tr("Muted") : tr("Unmuted")));
            } else if (device_ == DesktopControl::ScreenBrightness) {
                confirmed_->setText(tr("Current: %1%").arg(last_->value));
            } else {
                confirmed_->setText(tr("Current: %1 of %2").arg(last_->value).arg(last_->maximum));
            }
            if (last_->muted)
                mute_->setText(*last_->muted ? tr("Unmute") : tr("Mute"));
        } else {
            confirmed_->setText(tr("Unavailable"));
        }
        switch (result.outcome) {
        case DesktopOutcome::Unavailable: status_->setText(unavailable_); break;
        case DesktopOutcome::Read: status_->setText(simulated_ ? tr("Simulation") : QString()); break;
        case DesktopOutcome::Confirmed: status_->setText(simulated_ ? tr("Simulated change confirmed") : tr("Change confirmed")); break;
        case DesktopOutcome::Rejected: status_->setText(tr("The desktop service rejected the change")); break;
        case DesktopOutcome::Unconfirmed: status_->setText(tr("The change could not be confirmed")); break;
        }
        updateControls();
    }

    DesktopControl device_;
    bool simulated_;
    QString unavailable_;
    QLabel *confirmed_;
    QLabel *status_;
    QSpinBox *value_;
    QSlider *slider_;
    QPushButton *apply_;
    QPushButton *mute_;
    QPushButton *refresh_;
    bool busy_ = false;
    std::optional<DesktopLevel> simulatedLevel_;
    std::optional<DesktopLevel> last_;
    QFutureWatcher<DesktopResult> watcher_;
};

class Displays final : public QWidget {
public:
    explicit Displays(bool simulated) : simulated_(simulated)
    {
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        auto *title = new QLabel(tr("Display modes"));
        title->setObjectName("panelTitle");
        layout->addWidget(title);
        info_ = new QPlainTextEdit;
        info_->setReadOnly(true);
        info_->setAccessibleName(tr("Display modes"));
        info_->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
        layout->addWidget(info_, 1);
        refresh_ = new QPushButton(tr("Refresh display modes"));
        layout->addWidget(refresh_, 0, Qt::AlignLeft);
        connect(refresh_, &QPushButton::clicked, this, &Displays::refresh);
        connect(&watcher_, &QFutureWatcherBase::finished, this, [this] {
            const auto modes = watcher_.result();
            if (!modes.isEmpty()) {
                info_->setPlainText(modes.join("\n\n"));
            } else {
                QStringList screens;
                for (const auto *screen : QGuiApplication::screens()) {
                    const auto size = screen->size();
                    screens.append(tr("%1 · %2 × %3 logical pixels · %4 Hz")
                        .arg(screen->name()).arg(size.width()).arg(size.height()).arg(screen->refreshRate(), 0, 'f', 2));
                }
                info_->setPlainText(tr("Mode list unavailable. Active displays:") + "\n\n" + screens.join('\n'));
            }
            refresh_->setEnabled(true);
        });
    }

    ~Displays() override
    {
        watcher_.waitForFinished();
    }

protected:
    void showEvent(QShowEvent *event) override
    {
        QWidget::showEvent(event);
        refresh();
    }

private:
    void refresh()
    {
        if (!refresh_->isEnabled())
            return;
        if (simulated_) {
            info_->setPlainText(tr("Simulated laptop display\n1920 × 1080 · 60 Hz\n1920 × 1080 · 144 Hz (current)"));
            return;
        }
        refresh_->setEnabled(false);
        watcher_.setFuture(QtConcurrent::run(legion::displayModes));
    }

    bool simulated_;
    QPlainTextEdit *info_;
    QPushButton *refresh_;
    QFutureWatcher<QStringList> watcher_;
};

QVBoxLayout *pageLayout(QWidget *page)
{
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(24, 20, 24, 24);
    layout->setSpacing(18);
    return layout;
}

}

QWidget *makeAudioPage(bool simulated)
{
    auto *page = new QWidget;
    auto *layout = pageLayout(page);
    layout->addWidget(new LevelControl(QObject::tr("Default output"), DesktopControl::Output, simulated,
                                     QObject::tr("WirePlumber or the default output is unavailable.")));
    layout->addWidget(new LevelControl(QObject::tr("Default microphone"), DesktopControl::Microphone, simulated,
                                     QObject::tr("WirePlumber or the default microphone is unavailable.")));
    layout->addStretch();
    return page;
}

QWidget *makeDisplayPage(bool simulated)
{
    auto *page = new QWidget;
    auto *layout = pageLayout(page);
    layout->addWidget(new LevelControl(QObject::tr("Screen brightness"), DesktopControl::ScreenBrightness, simulated,
                                     QObject::tr("KDE PowerDevil did not report a safe brightness range.")));
    layout->addWidget(new Displays(simulated), 1);
    return page;
}

QWidget *makeLightingPage(bool simulated)
{
    auto *page = new QWidget;
    auto *layout = pageLayout(page);
    layout->addWidget(new LevelControl(QObject::tr("Keyboard backlight"), DesktopControl::KeyboardBrightness, simulated,
                                     QObject::tr("UPower did not expose adjustable keyboard brightness.")));
    layout->addStretch();
    return page;
}

GraphicsPage::GraphicsPage(QWidget *parent) : QWidget(parent)
{
    auto *layout = pageLayout(this);
    report_ = new QPlainTextEdit;
    report_->setReadOnly(true);
    report_->setAccessibleName(tr("Discovered graphics devices"));
    layout->addWidget(report_);
}

void GraphicsPage::updateReadings(const legion::Indicators &indicators)
{
    if (!isVisible())
        return;
    const auto amount = [](std::optional<legion::Capacity> capacity, const QString &unit) {
        return capacity ? QStringLiteral("%1 / %2 %3").arg(capacity->used, 0, 'g', 4)
            .arg(capacity->total, 0, 'g', 4).arg(unit) : QObject::tr("Unavailable");
    };
    QStringList devices;
    for (const auto &gpu : indicators.gpus) {
        const auto usage = gpu.usage.status == legion::Status::Available
            ? QString::number(gpu.usage.value, 'g', 4) + '%'
            : gpu.usage.status == legion::Status::Unsupported ? tr("Unsupported")
            : gpu.usage.status == legion::Status::Stale ? tr("Stale") : tr("Unavailable");
        devices.append(tr("%1\nUsage: %2\nClock: %3\nVRAM: %4")
            .arg(QString::fromStdString(gpu.address), usage, amount(gpu.clockMHz, "MHz"), amount(gpu.vram, "GiB")));
    }
    const auto display = devices.isEmpty() ? tr("No graphics devices discovered") : devices.join("\n\n");
    if (report_->toPlainText() != display)
        report_->setPlainText(display);
}
