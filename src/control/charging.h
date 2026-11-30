#pragma once

#include <QString>
#include <optional>

namespace legion {

class Charging {
public:
    explicit Charging(QString root = {});
    std::optional<bool> conservationMode() const;
    QString capability() const;
    QString setConservationMode(bool enabled) const;

private:
    QString root_;
};

}
