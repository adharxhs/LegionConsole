#pragma once

#include "live_graph.h"

#include <QLabel>
#include <QProgressBar>
#include <QVBoxLayout>

#include <algorithm>

class ReadingBar final : public QWidget {
public:
    explicit ReadingBar(const QString &name, const QString &unit, bool stackedLabels = false)
        : unit_(unit)
    {
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(4);
        value_ = new QLabel;
        value_->setObjectName("reading");
        value_->setAccessibleName(name);
        value_->setTextFormat(Qt::PlainText);
        if (stackedLabels) {
            auto *title = new QLabel(name);
            title->setObjectName("secondary");
            layout->addWidget(title);
            value_->setWordWrap(true);
            layout->addWidget(value_);
        } else {
            auto *row = new QHBoxLayout;
            auto *title = new QLabel(name);
            title->setObjectName("secondary");
            row->addWidget(title);
            row->addWidget(value_, 1, Qt::AlignRight);
            layout->addLayout(row);
        }
        bar_ = new QProgressBar;
        bar_->setAccessibleName(name);
        bar_->setRange(0, 1000);
        bar_->setTextVisible(false);
        bar_->setFixedHeight(6);
        layout->addWidget(bar_);
    }

    void setValue(std::optional<legion::Capacity> value, const QString &empty = tr("Unavailable"))
    {
        if (!value || value->total <= 0) {
            value_->setText(empty);
            bar_->setValue(0);
            return;
        }
        value_->setText(displayCapacity(value, unit_));
        bar_->setValue(qRound(1000 * std::clamp(value->used / value->total, 0.0, 1.0)));
    }

private:
    QString unit_;
    QLabel *value_;
    QProgressBar *bar_;
};
