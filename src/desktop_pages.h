#pragma once

#include "indicators.h"

#include <QWidget>

class QLabel;
class QVBoxLayout;

class GraphicsPage final : public QWidget {
public:
    explicit GraphicsPage(QWidget *parent = nullptr);
    void updateReadings(const legion::Indicators &indicators);

private:
    struct Card {
        QWidget *widget;
        QLabel *title;
        std::array<QLabel *, 7> values;
    };

    QVBoxLayout *layout_;
    QLabel *empty_;
    std::vector<Card> cards_;
};

QWidget *makeAudioPage(bool simulated);
QWidget *makeDisplayPage(bool simulated);
QWidget *makeLightingPage(bool simulated);
