#include "codex_limits.hpp"
#include <QDateTime>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

namespace {
constexpr int week = 7 * 24 * 60;

QString period(int minutes, bool primary) {
    if (minutes == week)
        return "Неделя";
    if (minutes <= 0)
        return primary ? "Основной лимит" : "Дополнительный лимит";
    if (minutes % 1440 == 0)
        return QString("%1 дн.").arg(minutes / 1440);
    if (minutes % 60 == 0)
        return QString("%1 ч").arg(minutes / 60);
    return QString("%1 мин").arg(minutes);
}

void addBucket(QVBoxLayout *list, const QString &id, const QJsonObject &bucket) {
    const auto name = bucket["limitName"].toString().trimmed();
    const auto group = name.isEmpty() ? id : name;
    const auto primary = bucket["primary"].toObject();
    const auto secondary = bucket["secondary"].toObject();
    const auto add = [&](const QJsonObject &window, bool first) {
        const auto used = window["usedPercent"].toInt(-1);
        if (used < 0 || used > 100)
            return;
        const auto minutes = window["windowDurationMins"].toInt();
        auto title = period(minutes, first);
        if (!group.isEmpty() && group.compare("codex", Qt::CaseInsensitive) != 0)
            title.prepend(group + " · ");
        auto *row = new QVBoxLayout;
        row->setSpacing(5);
        auto *heading = new QHBoxLayout;
        auto *label = new QLabel(title);
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        auto font = label->font();
        font.setBold(true);
        label->setFont(font);
        heading->addWidget(label, 1);
        heading->addWidget(new QLabel(QString("Использовано %1% · осталось %2%").arg(used).arg(100 - used)));
        row->addLayout(heading);
        auto *bar = new QProgressBar;
        bar->setAccessibleName(title + " · использовано");
        bar->setTextVisible(false);
        bar->setFixedHeight(8);
        bar->setValue(used);
        row->addWidget(bar);
        const auto seconds = window["resetsAt"].toInteger();
        const auto reset = QDateTime::fromSecsSinceEpoch(seconds).toLocalTime();
        auto *when = new QLabel(seconds > 0 && reset.isValid()
            ? "Сброс " + reset.toString("dd.MM.yyyy в HH:mm") + " по местному времени"
            : "Время сброса неизвестно");
        when->setObjectName("limitReset");
        row->addWidget(when);
        list->addLayout(row);
    };
    if (secondary["windowDurationMins"].toInt() == week) {
        add(secondary, false);
        add(primary, true);
    } else {
        add(primary, true);
        add(secondary, false);
    }
}

void populate(QVBoxLayout *list, const QJsonObject &reply) {
    auto buckets = reply["rateLimitsByLimitId"].toObject();
    const auto single = reply["rateLimits"].toObject();
    // Older servers return only rateLimits. Newer ones also include it in the map.
    const auto id = single["limitId"].toString();
    const auto key = id.isEmpty() ? QString("codex") : id;
    if (!single.isEmpty() && buckets.value(key).toObject().isEmpty())
        buckets.insert(key, single);
    addBucket(list, "codex", buckets.take("codex").toObject());
    for (auto it = buckets.constBegin(); it != buckets.constEnd(); ++it)
        addBucket(list, it.key(), it.value().toObject());
}
} // namespace

CodexLimits::CodexLimits(QWidget *parent) : QDialog(parent) {
    setObjectName("codexLimits");
    setWindowTitle("Лимиты Codex");
    setAttribute(Qt::WA_DeleteOnClose);
    setMinimumWidth(410);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(18, 16, 18, 16);
    layout->setSpacing(16);
    usage = new QScrollArea;
    usage->setFrameShape(QFrame::NoFrame);
    usage->setWidgetResizable(true);
    usage->hide();
    layout->addWidget(usage);
    auto *footer = new QHBoxLayout;
    status = new QLabel;
    status->setObjectName("codexLimitsStatus");
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    footer->addWidget(status, 1);
    reload = new QPushButton("Обновить");
    footer->addWidget(reload);
    layout->addLayout(footer);
    timeout.setSingleShot(true);
    nextUpdate.setInterval(5 * 60 * 1000);
    connect(reload, &QPushButton::clicked, this, &CodexLimits::refresh);
    connect(&nextUpdate, &QTimer::timeout, this, &CodexLimits::refresh);
    connect(&timeout, &QTimer::timeout, this, [this] {
        emit timedOut();
        usage->hide();
        reload->setEnabled(true);
        status->setText("Codex не ответил вовремя. Повторите запрос.");
        adjustSize();
    });
}

void CodexLimits::refresh() {
    if (loading() || !isVisible())
        return;
    nextUpdate.start();
    timeout.start(20000);
    reload->setEnabled(false);
    status->setText("Запрашиваю лимиты Codex…");
    emit refreshRequested();
}

void CodexLimits::display(const QJsonObject &reply, const QString &error) {
    timeout.stop();
    reload->setEnabled(true);
    auto *content = new QWidget;
    auto *list = new QVBoxLayout(content);
    list->setContentsMargins(0, 0, 0, 0);
    list->setSpacing(18);
    populate(list, reply);
    usage->setWidget(content);
    usage->setVisible(list->count() > 0);
    if (list->count()) {
        usage->setFixedHeight(qMin(420, list->sizeHint().height()));
        status->setText("Обновлено в " + QTime::currentTime().toString("HH:mm:ss"));
    } else if (error.isEmpty() || error.contains("auth", Qt::CaseInsensitive) || error.contains("ChatGPT")) {
        status->setText("Лимиты недоступны. Проверьте вход через ChatGPT на вкладке Codex.");
    } else {
        status->setText("Не удалось получить лимиты Codex. Проверьте подключение и повторите запрос.");
    }
    adjustSize();
}
