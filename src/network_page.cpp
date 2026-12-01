#include "network_page.h"
#include "desktop_controls.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusReply>
#include <QDBusVariant>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QLabel>
#include <QPushButton>
#include <QShowEvent>
#include <QtConcurrentRun>
#include <array>

namespace {

struct NetworkState {
    bool wifi;
    bool hardwareEnabled;
    unsigned connectivity;
    QString type;
};

struct NetworkResult {
    std::optional<NetworkState> state;
    legion::DesktopOutcome outcome = legion::DesktopOutcome::Unavailable;
};

constexpr auto name = "org.freedesktop.NetworkManager";
constexpr auto object = "/org/freedesktop/NetworkManager";
constexpr auto properties = "org.freedesktop.DBus.Properties";

std::optional<NetworkState> readNetwork(const QDBusConnection &bus)
{
    auto read = QDBusMessage::createMethodCall(name, object, properties, "GetAll");
    read.setArguments({QString::fromLatin1(name)});
    const QDBusReply<QVariantMap> reply = bus.call(read, QDBus::Block, 850);
    if (!reply.isValid())
        return std::nullopt;
    const auto data = reply.value();
    const auto enabled = data.value("WirelessEnabled");
    const auto hardware = data.value("WirelessHardwareEnabled");
    if (enabled.metaType().id() != QMetaType::Bool || hardware.metaType().id() != QMetaType::Bool)
        return std::nullopt;
    return NetworkState{enabled.toBool(), hardware.toBool(), data.value("Connectivity").toUInt(),
                        data.value("PrimaryConnectionType").toString()};
}

NetworkResult network(std::optional<bool> wifi)
{
    using enum legion::DesktopOutcome;
    const auto bus = QDBusConnection::systemBus();
    const auto previous = readNetwork(bus);
    if (!previous)
        return {};
    if (!wifi)
        return {previous, Read};
    if (*wifi && !previous->hardwareEnabled)
        return {previous, Rejected};
    if (previous->wifi == *wifi)
        return {previous, Confirmed};

    auto change = QDBusMessage::createMethodCall(name, object, properties, "Set");
    change.setInteractiveAuthorizationAllowed(true);
    change.setArguments({QString::fromLatin1(name), QStringLiteral("WirelessEnabled"),
                         QVariant::fromValue(QDBusVariant(QVariant(*wifi)))});
    const QDBusReply<void> reply = bus.call(change, QDBus::Block, 30000);
    const auto observed = readNetwork(bus);
    if (!observed)
        return {{}, Unconfirmed};
    if (observed->wifi == *wifi)
        return {observed, Confirmed};
    return {observed, reply.isValid() || reply.error().type() == QDBusError::NoReply ? Unconfirmed : Rejected};
}

class NetworkPage final : public QWidget {
public:
    explicit NetworkPage(bool simulated) : simulated_(simulated)
    {
        auto *layout = new QFormLayout(this);
        layout->setContentsMargins(24, 20, 24, 24);
        layout->setVerticalSpacing(12);
        connection_ = new QLabel(tr("Waiting for data"));
        connection_->setTextFormat(Qt::PlainText);
        internet_ = new QLabel(tr("Waiting for data"));
        wifi_ = new QLabel(tr("Waiting for data"));
        layout->addRow(tr("Primary connection"), connection_);
        layout->addRow(tr("Connectivity"), internet_);
        layout->addRow(tr("Wi-Fi radio"), wifi_);

        toggle_ = new QPushButton(tr("Change Wi-Fi radio"));
        toggle_->setEnabled(false);
        refresh_ = new QPushButton(tr("Refresh"));
        auto *row = new QHBoxLayout;
        row->addWidget(toggle_);
        row->addWidget(refresh_);
        row->addStretch();
        layout->addRow(row);

        status_ = new QLabel;
        status_->setWordWrap(true);
        layout->addRow(status_);
        connect(toggle_, &QPushButton::clicked, this, [this] {
            if (last_)
                run(!last_->wifi);
        });
        connect(refresh_, &QPushButton::clicked, this, [this] { run(std::nullopt); });
        connect(&watcher_, &QFutureWatcherBase::finished, this, [this] { finish(watcher_.result()); });
    }

    ~NetworkPage() override { watcher_.waitForFinished(); }

protected:
    void showEvent(QShowEvent *event) override
    {
        QWidget::showEvent(event);
        run(std::nullopt);
    }

private:
    void run(std::optional<bool> wifi)
    {
        if (!refresh_->isEnabled())
            return;
        refresh_->setEnabled(false);
        toggle_->setEnabled(false);
        if (simulated_) {
            if (wifi)
                mockWifi_ = *wifi;
            finish({NetworkState{mockWifi_, true, mockWifi_ ? 4u : 1u, mockWifi_ ? "802-11-wireless" : ""},
                    wifi ? legion::DesktopOutcome::Confirmed : legion::DesktopOutcome::Read});
            return;
        }
        watcher_.setFuture(QtConcurrent::run([wifi] { return network(wifi); }));
    }

    void finish(const NetworkResult &result)
    {
        last_ = result.state;
        refresh_->setEnabled(true);
        toggle_->setEnabled(last_ && (last_->wifi || last_->hardwareEnabled));
        toggle_->setText(!last_ ? tr("Change Wi-Fi radio")
            : last_->wifi ? tr("Turn Wi-Fi off") : tr("Turn Wi-Fi on"));
        if (last_) {
            const auto &type = last_->type;
            connection_->setText(type.isEmpty() ? tr("None") : type == "802-11-wireless" ? tr("Wi-Fi")
                : type == "802-3-ethernet" ? tr("Ethernet") : type);
            const std::array connectivity{tr("Unknown"), tr("Offline"), tr("Captive portal"),
                                          tr("Limited"), tr("Internet available")};
            internet_->setText(last_->connectivity < connectivity.size()
                ? connectivity[last_->connectivity] : connectivity.front());
            wifi_->setText(!last_->hardwareEnabled ? tr("Blocked by hardware")
                : last_->wifi ? tr("On") : tr("Off"));
        } else {
            connection_->setText(tr("Unavailable"));
            internet_->setText(tr("Unavailable"));
            wifi_->setText(tr("Unavailable"));
        }
        using enum legion::DesktopOutcome;
        switch (result.outcome) {
        case Unavailable: status_->setText(tr("NetworkManager did not report Wi-Fi capability.")); break;
        case Read: status_->setText(simulated_ ? tr("Simulation") : QString()); break;
        case Confirmed: status_->setText(simulated_ ? tr("Simulated change confirmed") : tr("Wi-Fi radio change confirmed")); break;
        case Rejected: status_->setText(tr("NetworkManager rejected the change")); break;
        case Unconfirmed: status_->setText(tr("The Wi-Fi radio state could not be confirmed")); break;
        }
    }

    bool simulated_;
    bool mockWifi_ = true;
    QLabel *connection_;
    QLabel *internet_;
    QLabel *wifi_;
    QLabel *status_;
    QPushButton *toggle_;
    QPushButton *refresh_;
    std::optional<NetworkState> last_;
    QFutureWatcher<NetworkResult> watcher_;
};

}

QWidget *makeNetworkPage(bool simulated)
{
    return new NetworkPage(simulated);
}
