#include "charging.h"
#include "charging_bus.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusContext>
#include <QDBusMessage>
#include <QProcess>
#include <QTimer>

class HardwareService final : public QObject, protected QDBusContext {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "io.github.adharxhs.LegionConsole.Hardware1")

public slots:
    Q_SCRIPTABLE QString ConservationCapability() const
    {
        return charging_.capability();
    }

    Q_SCRIPTABLE QString SetConservationMode(bool enabled)
    {
        if (!calledFromDBus() || !message().service().startsWith(':'))
            return QStringLiteral("denied");
        const auto capability = charging_.capability();
        if (capability != "available")
            return capability;
        if (authorizing_)
            return QStringLiteral("busy");

        const auto request = message();
        const auto bus = connection();
        setDelayedReply(true);
        authorizing_ = true;

        auto *authorization = new QProcess(this);
        authorization->setProgram(QStringLiteral("/usr/bin/pkcheck"));
        auto arguments = QStringList{QStringLiteral("--action-id"),
            QStringLiteral("io.github.adharxhs.LegionConsole.set-conservation"),
            QStringLiteral("--system-bus-name"), request.service()};
        if (request.isInteractiveAuthorizationAllowed())
            arguments.append(QStringLiteral("--allow-user-interaction"));
        authorization->setArguments(arguments);
        authorization->setStandardOutputFile(QProcess::nullDevice());
        authorization->setStandardErrorFile(QProcess::nullDevice());

        auto *timeout = new QTimer(authorization);
        timeout->setSingleShot(true);
        connect(timeout, &QTimer::timeout, authorization, &QProcess::kill);
        const auto reply = [this, authorization, timeout, request, bus](const QString &status) {
            timeout->stop();
            authorizing_ = false;
            authorization->deleteLater();
            bus.send(request.createReply(QVariantList{status}));
        };
        connect(authorization, &QProcess::errorOccurred, authorization, [reply](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart)
                reply(QStringLiteral("authorization-unavailable"));
        });
        connect(authorization, &QProcess::finished, authorization,
                [this, timeout, request, bus, enabled, reply](int code, QProcess::ExitStatus exit) {
            if (!timeout->isActive()) {
                reply(QStringLiteral("authorization-timeout"));
            } else if (exit != QProcess::NormalExit) {
                reply(QStringLiteral("authorization-unavailable"));
            } else if (code == 0) {
                const auto connected = bus.interface()->isServiceRegistered(request.service());
                reply(connected.isValid() && connected.value()
                          ? charging_.setConservationMode(enabled) : QStringLiteral("denied"));
            } else if (code == 1 || code == 2 || code == 3) {
                reply(QStringLiteral("denied"));
            } else {
                reply(QStringLiteral("authorization-unavailable"));
            }
        });
        timeout->start(90000);
        authorization->start();
        return {};
    }

private:
    legion::Charging charging_;
    bool authorizing_ = false;
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    auto bus = QDBusConnection::systemBus();
    HardwareService service;
    if (!bus.isConnected() || !bus.registerObject(legion::chargingBus::path, &service,
                                                  QDBusConnection::ExportScriptableSlots)
        || !bus.registerService(legion::chargingBus::name)) {
        qCritical("Could not register the Legion Console hardware service");
        return 1;
    }
    return app.exec();
}

#include "service.moc"
