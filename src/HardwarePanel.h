#pragma once
// 하드웨어 패널: HardwareMonitor(따로 도는 측정 스레드)가 모은 CPU · 메모리 사용률을 1초마다 가져와 그린다.
// 막대 2개 + 최근 1분 그래프. QPainter로 직접 그린다.
#include <QTimer>
#include <QWidget>

#include "HardwareMonitor.h"

class HardwarePanel : public QWidget {
    Q_OBJECT
public:
    explicit HardwarePanel(QWidget* parent = nullptr);
    ~HardwarePanel() override;
    QSize sizeHint() const override { return {300, 230}; }
    QSize minimumSizeHint() const override { return {240, 200}; }

protected:
    void paintEvent(QPaintEvent*) override;

private:
    HardwareMonitor monitor_;
    HardwareSnapshot snap_;
    QTimer timer_;
};
