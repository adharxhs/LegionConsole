#include "desktop_pages.h"
#include "desktop_controls.h"

#include <QFormLayout>
#include <QFrame>
#include <QFutureWatcher>
#include <QMap>
#include <QGuiApplication>
#include <QLabel>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QShowEvent>
#include <QSpinBox>
#include <QSlider>
#include <QStyleOptionSlider>
#include <QVBoxLayout>
#include <QtConcurrentRun>
#include <algorithm>

namespace {

using legion::DesktopAction;
using legion::DesktopControl;
using legion::DesktopOutcome;
using legion::DesktopResult;
using legion::DesktopLevel;

class LevelSlider final : public QSlider {
public:
    LevelSlider() : QSlider(Qt::Horizontal)
    {
        setSingleStep(1);
        setPageStep(10);
    }

protected:
    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton) {
            QStyleOptionSlider option;
            initStyleOption(&option);
            const auto groove = style()->subControlRect(QStyle::CC_Slider, &option, QStyle::SC_SliderGroove, this);
            const auto handle = style()->subControlRect(QStyle::CC_Slider, &option, QStyle::SC_SliderHandle, this);
            if (!handle.contains(event->position().toPoint())) {
                const int span = groove.width() - handle.width();
                if (span > 0) {
                    const int offset = qRound(event->position().x()) - groove.x() - handle.width() / 2;
                    setValue(QStyle::sliderValueFromPosition(minimum(), maximum(), std::clamp(offset, 0, span),
                                                             span, option.upsideDown));
                }
            }
        }
        QSlider::mousePressEvent(event);
    }
};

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
        if (device == DesktopControl::KeyboardBrightness) {
            modes_ = new QHBoxLayout;
            modes_->setSpacing(6);
            row->addLayout(modes_);
            row->addStretch();
        } else {
            value_ = new QSpinBox;
            value_->setAccessibleName(tr("%1 level").arg(title));
            value_->setSuffix("%");
            value_->setAlignment(Qt::AlignRight);
            slider_ = new LevelSlider;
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
            low_ = new QLabel;
            low_->setObjectName("secondary");
            high_ = new QLabel;
            high_->setObjectName("secondary");
            high_->setAlignment(Qt::AlignRight);
            auto *limits = new QHBoxLayout;
            limits->addWidget(low_);
            limits->addStretch();
            limits->addWidget(high_);
            auto *track = new QVBoxLayout;
            track->setSpacing(0);
            track->addWidget(slider_);
            track->addLayout(limits);
            row->addLayout(track, 1);
            row->addWidget(value_);
            row->addWidget(apply_);
            row->addWidget(mute_);
            row->addWidget(refresh_);
            row->setAlignment(Qt::AlignTop);
            connect(value_, &QSpinBox::valueChanged, this, [this] { updateControls(); });
            connect(refresh_, &QPushButton::clicked, this, [this] { run(DesktopAction::Read); });
            connect(apply_, &QPushButton::clicked, this, [this] { run(DesktopAction::SetLevel, value_->value()); });
            connect(mute_, &QPushButton::clicked, this, [this] {
                if (last_ && last_->muted)
                    run(DesktopAction::SetMuted, !*last_->muted);
            });
        }
        layout->addLayout(row);
        status_ = new QLabel;
        status_->setWordWrap(true);
        layout->addWidget(status_);
        updateControls();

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
        const bool ready = last_.has_value() && !busy_;
        if (modes_) {
            for (auto it = modeButtons_.cbegin(); it != modeButtons_.cend(); ++it) {
                it.value()->setEnabled(ready);
                it.value()->setChecked(last_ && last_->value == it.key());
            }
        } else {
            value_->setEnabled(ready);
            slider_->setEnabled(ready);
            apply_->setEnabled(ready && value_->value() != last_->value);
            mute_->setEnabled(ready && last_->muted.has_value());
            refresh_->setEnabled(!busy_);
        }
    }

    QString modeName(int level, int maximum) const
    {
        if (level == 0)
            return tr("Off");
        if (maximum == 1)
            return tr("On");
        if (maximum <= 3) {
            if (level == maximum)
                return tr("High");
            return level == 1 ? tr("Low") : tr("Medium");
        }
        if (level == maximum)
            return tr("High");
        return tr("Level %1").arg(level);
    }

    void showModes(const DesktopLevel &level)
    {
        if (modeMaximum_ == level.maximum)
            return;
        modeMaximum_ = level.maximum;
        qDeleteAll(modeButtons_);
        modeButtons_.clear();
        const int steps = std::min(level.maximum, 4);
        for (int index = 0; index <= steps; ++index) {
            const int value = qRound(double(index) * level.maximum / steps);
            auto *button = new QPushButton(modeName(value, level.maximum));
            button->setProperty("modeControl", true);
            button->setCheckable(true);
            button->setAccessibleName(tr("Keyboard backlight: %1").arg(button->text()));
            modes_->addWidget(button);
            modeButtons_.insert(value, button);
            connect(button, &QPushButton::clicked, this, [this, value] {
                run(DesktopAction::SetLevel, value);
            });
        }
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
        if (last_ && modes_) {
            showModes(*last_);
            confirmed_->setText(tr("Current: %1").arg(modeName(last_->value, last_->maximum)));
        } else if (last_) {
            slider_->setRange(last_->minimum, last_->maximum);
            low_->setText(tr("%1%").arg(last_->minimum));
            high_->setText(tr("%1%").arg(last_->maximum));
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
            if (slider_) {
                low_->clear();
                high_->clear();
            }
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
    QSpinBox *value_ = nullptr;
    QSlider *slider_ = nullptr;
    QLabel *low_ = nullptr;
    QLabel *high_ = nullptr;
    QPushButton *apply_ = nullptr;
    QPushButton *mute_ = nullptr;
    QPushButton *refresh_ = nullptr;
    QHBoxLayout *modes_ = nullptr;
    QMap<int, QPushButton *> modeButtons_;
    int modeMaximum_ = 0;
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
    auto *controls = new QFrame;
    controls->setObjectName("panel");
    auto *levels = new QVBoxLayout(controls);
    levels->setContentsMargins(16, 14, 16, 14);
    levels->setSpacing(14);
    levels->addWidget(new LevelControl(QObject::tr("Screen brightness"), DesktopControl::ScreenBrightness, simulated,
                                     QObject::tr("KDE PowerDevil did not report a safe brightness range.")));
    levels->addWidget(new LevelControl(QObject::tr("Keyboard backlight"), DesktopControl::KeyboardBrightness, simulated,
                                     QObject::tr("UPower did not expose adjustable keyboard brightness.")));
    layout->addWidget(controls);
    layout->addWidget(new Displays(simulated), 1);
    return page;
}

GraphicsPage::GraphicsPage(QWidget *parent) : QWidget(parent)
{
    layout_ = pageLayout(this);
    empty_ = new QLabel(tr("Waiting for graphics discovery"));
    layout_->addWidget(empty_);
    layout_->addStretch();
}

void GraphicsPage::updateReadings(const legion::Indicators &indicators)
{
    if (!isVisible())
        return;
    const auto amount = [](std::optional<legion::Capacity> capacity, const QString &unit) {
        return capacity ? QStringLiteral("%1 / %2 %3").arg(capacity->used, 0, 'g', 4)
            .arg(capacity->total, 0, 'g', 4).arg(unit) : QObject::tr("Unavailable");
    };
    const auto measured = [](legion::Reading reading, const QString &unit) {
        using enum legion::Status;
        if (reading.status == Available)
            return QString::number(reading.value, 'g', 4) + unit;
        if (reading.status == Stale)
            return QObject::tr("Stale");
        return reading.status == Unsupported ? QObject::tr("Unsupported") : QObject::tr("Unavailable");
    };
    empty_->setVisible(indicators.gpus.empty());
    empty_->setText(tr("No graphics devices discovered"));
    while (cards_.size() > indicators.gpus.size()) {
        delete cards_.back().widget;
        cards_.pop_back();
    }
    for (std::size_t i = 0; i < indicators.gpus.size(); ++i) {
        const auto &gpu = indicators.gpus[i];
        if (i == cards_.size()) {
            auto *frame = new QFrame;
            frame->setObjectName("panel");
            auto *cardLayout = new QVBoxLayout(frame);
            cardLayout->setContentsMargins(16, 14, 16, 14);
            auto *title = new QLabel;
            title->setObjectName("panelTitle");
            title->setTextFormat(Qt::PlainText);
            title->setWordWrap(true);
            cardLayout->addWidget(title);

            auto *form = new QFormLayout;
            form->setVerticalSpacing(7);
            const std::array labels{tr("PCI address"), tr("Runtime state"), tr("GPU usage"),
                                    tr("Graphics clock"), tr("VRAM"), tr("Temperature"), tr("Power")};
            Card card{frame, title, {}};
            for (std::size_t n = 0; n < labels.size(); ++n) {
                card.values[n] = new QLabel;
                card.values[n]->setTextFormat(Qt::PlainText);
                card.values[n]->setTextInteractionFlags(Qt::TextSelectableByMouse);
                card.values[n]->setAccessibleName(labels[n]);
                form->addRow(labels[n], card.values[n]);
            }
            cardLayout->addLayout(form);
            layout_->insertWidget(layout_->count() - 1, frame);
            cards_.push_back(card);
        }

        auto &card = cards_[i];
        const auto address = QString::fromStdString(gpu.address);
        card.title->setText(gpu.name.empty() ? address : QString::fromStdString(gpu.name));
        const std::array values{
            address,
            gpu.runtime.empty() ? tr("Unavailable") : QString::fromStdString(gpu.runtime),
            measured(gpu.usage, "%"), amount(gpu.clockMHz, "MHz"), amount(gpu.vram, "GiB"),
            measured(gpu.temperature, tr(" °C")), measured(gpu.watts, tr(" W"))
        };
        for (std::size_t n = 0; n < values.size(); ++n)
            if (card.values[n]->text() != values[n])
                card.values[n]->setText(values[n]);
    }
}
