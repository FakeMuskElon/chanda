#include "performance_widget.hpp"
#include "performance_metrics.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QProgressBar>
#include <QStorageInfo>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <iterator>

namespace {
enum Page { Cpu, Gpu, Memory, Lan, Wifi, Disk };
constexpr const char *pages[]{"CPU", "GPU", "ОЗУ", "LAN", "Wi-Fi", "Диск"};
constexpr int pageCount = std::size(pages);

QString rate(double bytesPerSecond) {
    constexpr double kilo = 1000;
    const QLocale locale;
    if (bytesPerSecond < kilo)
        return locale.toString(qRound(bytesPerSecond)) + " Б/с";
    if (bytesPerSecond < kilo * kilo)
        return locale.toString(bytesPerSecond / kilo, 'f', 1) + " кБ/с";
    return locale.toString(bytesPerSecond / (kilo * kilo), 'f', 1) + " МБ/с";
}

QString capacity(quint64 bytes) {
    return QLocale().toString(bytes / (1024.0 * 1024 * 1024), 'f', 1);
}

int usage(const PerformanceMemory &memory) {
    return qRound(100.0 * memory.used / memory.total);
}
} // namespace

PerformanceWidget::PerformanceWidget(int initialPage, QWidget *parent)
    : QFrame(parent), page(qBound(0, initialPage, pageCount - 1)), title(new QLabel(this)),
      primaryLabel(new QLabel(this)), secondaryLabel(new QLabel(this)), bar(new QProgressBar(this)),
      timer(new QTimer(this)) {
    setObjectName("performanceWidget");
    setAccessibleName("Производительность");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 5, 6, 5);
    layout->setSpacing(3);

    auto *header = new QHBoxLayout;
    header->setSpacing(3);
    auto *previous = new QToolButton(this);
    previous->setObjectName("performancePrevious");
    previous->setArrowType(Qt::LeftArrow);
    previous->setAccessibleName("Предыдущий показатель");
    previous->setToolTip(previous->accessibleName());
    auto *next = new QToolButton(this);
    next->setObjectName("performanceNext");
    next->setArrowType(Qt::RightArrow);
    next->setAccessibleName("Следующий показатель");
    next->setToolTip(next->accessibleName());
    title->setObjectName("performancePage");
    title->setAlignment(Qt::AlignCenter);
    title->setText(QString::fromUtf8(pages[page]));
    header->addWidget(previous);
    header->addWidget(title, 1);
    header->addWidget(next);
    layout->addLayout(header);

    primaryLabel->setObjectName("performanceReading");
    secondaryLabel->setObjectName("performanceDetail");
    for (auto *label : {primaryLabel, secondaryLabel}) {
        label->setTextFormat(Qt::PlainText);
        label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        label->setMinimumHeight(label->fontMetrics().height());
        layout->addWidget(label);
    }
    bar->setTextVisible(false);
    bar->setAccessibleName("Загрузка");
    bar->setFixedHeight(3);
    layout->addWidget(bar);

    connect(previous, &QToolButton::clicked, this, [this] { step(-1); });
    connect(next, &QToolButton::clicked, this, [this] { step(1); });
    connect(timer, &QTimer::timeout, this, &PerformanceWidget::refresh);
    timer->setInterval(1200);
}

PerformanceWidget::~PerformanceWidget() = default;

void PerformanceWidget::showEvent(QShowEvent *event) {
    QFrame::showEvent(event);
    metrics = std::make_unique<PerformanceMetrics>();
    refresh();
    timer->start();
}

void PerformanceWidget::hideEvent(QHideEvent *event) {
    timer->stop();
    metrics.reset();
    QFrame::hideEvent(event);
}

void PerformanceWidget::step(int direction) {
    page = (page + direction + pageCount) % pageCount;
    title->setText(QString::fromUtf8(pages[page]));
    if (isVisible()) {
        timer->stop();
        metrics = std::make_unique<PerformanceMetrics>();
        refresh();
        timer->start();
    }
    emit pageChanged(page);
}

void PerformanceWidget::showReading(const QString &primary, const QString &secondary, int percent,
                                    const QString &detail) {
    primaryLabel->setText(primary);
    primaryLabel->setToolTip(primary);
    secondaryLabel->setText(secondary);
    secondaryLabel->setToolTip(detail.isEmpty() ? secondary : detail);
    bar->setValue(qMax(0, percent));
    bar->setVisible(percent >= 0);
}

void PerformanceWidget::refresh() {
    if (!metrics)
        return;
    const QString unavailable = "Нет данных";
    const auto load = [&](std::optional<int> percent) {
        if (percent)
            return QString("Загрузка %1%").arg(*percent);
        return timer->isActive() ? unavailable : QString("Сбор данных…");
    };
    switch (page) {
    case Cpu: {
        const auto percent = metrics->cpuLoad();
        const auto temperature = metrics->temperature();
        QString degrees = "Темп. недоступна";
        QString source = "Система не передаёт показания температурного датчика";
        if (temperature) {
            degrees = (temperature->cpuZone ? QString("ЦП %1 °C") : QString("Термозона %1 °C"))
                          .arg(qRound(temperature->celsius));
            source = temperature->cpuZone ? "Температура зоны процессора" : "Температура общей термозоны компьютера";
        }
        showReading(load(percent), degrees, percent.value_or(-1), source);
        break;
    }
    case Gpu: {
        const auto percent = metrics->gpuLoad();
        showReading(load(percent), "Пиковый движок", percent.value_or(-1),
                    "Загрузка самого занятого движка среди графических адаптеров");
        break;
    }
    case Memory:
        if (const auto memory = metrics->memory())
            showReading(QString("Занято %1%").arg(usage(*memory)),
                        QString("%1 / %2 ГиБ").arg(capacity(memory->used), capacity(memory->total)), usage(*memory));
        else
            showReading(unavailable);
        break;
    case Lan:
    case Wifi: {
        const auto network = metrics->network(page == Wifi);
        switch (network.state) {
        case PerformanceNetwork::State::Unavailable: showReading(unavailable); break;
        case PerformanceNetwork::State::Disconnected: showReading("Нет подключения"); break;
        case PerformanceNetwork::State::Measuring: showReading("Сбор данных…"); break;
        case PerformanceNetwork::State::Connected:
            showReading("↓ " + rate(network.incoming), "↑ " + rate(network.outgoing), -1,
                        "Отправка данных по активным адаптерам");
            primaryLabel->setToolTip("Приём данных по активным адаптерам");
            break;
        }
        break;
    }
    case Disk: {
        const auto disk = QStorageInfo::root();
        if (disk.isReady() && disk.bytesTotal() > 0 && disk.bytesFree() >= 0 && disk.bytesFree() <= disk.bytesTotal()) {
            const PerformanceMemory space{quint64(disk.bytesTotal() - disk.bytesFree()), quint64(disk.bytesTotal())};
            showReading(QString("Занято %1%").arg(usage(space)),
                        QString("%1 / %2 ГиБ").arg(capacity(space.used), capacity(space.total)), usage(space), disk.rootPath());
        } else {
            showReading(unavailable);
        }
        break;
    }
    }
}
