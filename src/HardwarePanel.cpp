#include "HardwarePanel.h"

#include <QPainter>
#include <QPainterPath>
#include <algorithm>

namespace {
const QColor kInk("#3F322B");
const QColor kMuted("#8A7A6E");
const QColor kTrack("#F1E9E1");
const QColor kCpu("#9B7BE0");  // 보라: CPU
const QColor kMem("#5B9BEB");  // 파랑: 메모리

QString gb(uint64_t mb) { return QString::number(mb / 1024.0, 'f', 1) + "GB"; }
}  // namespace

HardwarePanel::HardwarePanel(QWidget* parent) : QWidget(parent) {
    setAccessibleName("CPU · 메모리 사용량");
    monitor_.start(1000);
    connect(&timer_, &QTimer::timeout, this, [this] {
        snap_ = monitor_.snapshot();
        setToolTip(snap_.valid ? QString("CPU %1% (코어 %2개)\n메모리 %3 / %4 사용 (%5%)")
                                     .arg(snap_.cpuPercent, 0, 'f', 1)
                                     .arg(snap_.cores)
                                     .arg(gb(snap_.mem.usedMb()), gb(snap_.mem.totalMb))
                                     .arg(snap_.mem.percent())
                               : QString());
        update();
    });
    timer_.start(500);  // 측정은 1초마다, 화면은 그보다 자주 가져와 늦지 않게
}

HardwarePanel::~HardwarePanel() { monitor_.stop(); }  // 측정 스레드를 끝내고 기다린다

void HardwarePanel::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QRectF card = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    p.setPen(QColor("#E4D9CE"));
    p.setBrush(Qt::white);
    p.drawRoundedRect(card, 14, 14);

    const double pad = 16;
    double x = card.left() + pad, w = card.width() - 2 * pad, y = card.top() + 14;
    QFont f = font();
    f.setBold(true);
    p.setFont(f);
    p.setPen(kInk);
    p.drawText(QRectF(x, y, w, 22), Qt::AlignLeft | Qt::AlignVCenter, "하드웨어");
    f.setBold(false);
    p.setFont(f);
    y += 30;

    if (!snap_.valid) {
        p.setPen(kMuted);
        p.drawText(QRectF(x, y, w, 24), Qt::AlignLeft | Qt::AlignVCenter, "재는 중…");
        return;
    }

    // 막대: [이름  ███████░░░  값]
    auto bar = [&](const QString& name, double pct, const QString& value, const QColor& c) {
        p.setPen(kMuted);
        p.drawText(QRectF(x, y, 60, 20), Qt::AlignLeft | Qt::AlignVCenter, name);
        p.setPen(kInk);
        p.drawText(QRectF(x, y, w, 20), Qt::AlignRight | Qt::AlignVCenter, value);
        QRectF track(x, y + 24, w, 8);
        p.setPen(Qt::NoPen);
        p.setBrush(kTrack);
        p.drawRoundedRect(track, 4, 4);
        p.setBrush(c);
        p.drawRoundedRect(QRectF(track.left(), track.top(), track.width() * std::clamp(pct, 0.0, 100.0) / 100.0, 8), 4, 4);
        y += 42;
    };
    bar("CPU", snap_.cpuPercent, QString("%1%").arg(snap_.cpuPercent, 0, 'f', 0), kCpu);
    bar("메모리", snap_.mem.percent(),
        QString("%1 / %2  (%3%)").arg(gb(snap_.mem.usedMb()), gb(snap_.mem.totalMb)).arg(snap_.mem.percent()), kMem);

    // 최근 1분 그래프 (CPU 면 + 메모리 선)
    QRectF g(x, y + 2, w, std::max(30.0, card.bottom() - y - 30));
    p.setPen(QPen(QColor("#EFE6DD"), 1));
    p.setBrush(Qt::NoBrush);
    for (int i = 0; i <= 2; ++i) p.drawLine(QPointF(g.left(), g.top() + g.height() * i / 2), QPointF(g.right(), g.top() + g.height() * i / 2));
    auto pointsOf = [&](const std::deque<int>& h) {
        QPolygonF pts;
        if (h.empty()) return pts;
        const double step = g.width() / (HardwareMonitor::kHistory - 1);
        double px = g.right() - step * (int(h.size()) - 1);  // 최근 값이 오른쪽 끝
        for (int v : h) {
            pts << QPointF(px, g.bottom() - g.height() * std::clamp(v, 0, 100) / 100.0);
            px += step;
        }
        return pts;
    };
    QPolygonF cpu = pointsOf(snap_.cpuHistory);
    if (cpu.size() >= 2) {
        QPainterPath area;
        area.moveTo(cpu.first().x(), g.bottom());
        for (auto& pt : cpu) area.lineTo(pt);
        area.lineTo(cpu.last().x(), g.bottom());
        QColor fill = kCpu;
        fill.setAlpha(45);
        p.setPen(Qt::NoPen);
        p.setBrush(fill);
        p.drawPath(area);
        p.setPen(QPen(kCpu, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPolyline(cpu);
    }
    QPolygonF mem = pointsOf(snap_.memHistory);
    if (mem.size() >= 2) {
        p.setPen(QPen(kMem, 2, Qt::DashLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPolyline(mem);
    }
    // 범례
    QFont small = font();  // 스타일시트가 px로 크기를 정하면 pointSize가 -1
    if (small.pixelSize() > 0) small.setPixelSize(std::max(10, int(small.pixelSize() * 0.85)));
    else small.setPointSizeF(small.pointSizeF() * 0.85);
    p.setFont(small);
    double ly = g.bottom() + 6;
    auto legend = [&](double lx, const QColor& c, const QString& t, bool dash) {
        p.setPen(QPen(c, 2, dash ? Qt::DashLine : Qt::SolidLine));
        p.drawLine(QPointF(lx, ly + 8), QPointF(lx + 14, ly + 8));
        p.setPen(kMuted);
        p.drawText(QRectF(lx + 18, ly, 80, 16), Qt::AlignLeft | Qt::AlignVCenter, t);
    };
    legend(x, kCpu, "CPU", false);
    legend(x + 70, kMem, "메모리", true);
    p.setPen(kMuted);
    p.drawText(QRectF(x, ly, w, 16), Qt::AlignRight | Qt::AlignVCenter, "최근 1분");
}
