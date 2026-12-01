#pragma once

#include "indicators.h"

#include <QWidget>

class QPlainTextEdit;

class GraphicsPage final : public QWidget {
public:
    explicit GraphicsPage(QWidget *parent = nullptr);
    void updateReadings(const legion::Indicators &indicators);

private:
    QPlainTextEdit *report_;
};

QWidget *makeAudioPage(bool simulated);
QWidget *makeDisplayPage(bool simulated);
QWidget *makeLightingPage(bool simulated);
