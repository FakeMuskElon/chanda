#include "codex_pins.hpp"

#include <QCryptographicHash>
#include <QDateTime>
#include <QInputDialog>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QSettings>
#include <QTextBoundaryFinder>
#include <QToolButton>
#include <QUuid>
#include <QVBoxLayout>

namespace {
QSettings settings() { return QSettings(QSettings::IniFormat, QSettings::UserScope, "Listva", "Listva C++"); }
QString digest(const QString &value) {
    return QString::fromLatin1(QCryptographicHash::hash(value.toUtf8(), QCryptographicHash::Sha256).toHex());
}

QString excerpt(const QString &message) {
    const auto line = message.simplified();
    QTextBoundaryFinder letters(QTextBoundaryFinder::Grapheme, line);
    qsizetype end = 0;
    for (int i = 0; i < 50; ++i) {
        end = letters.toNextBoundary();
        if (end < 0 || end == line.size())
            return line;
    }
    return line.left(end).trimmed() + QStringLiteral("…");
}
constexpr int keyRole = Qt::UserRole;
constexpr int pinRole = Qt::UserRole + 1;
}

CodexPins::CodexPins(const QString &thread, const QJsonObject &local, QWidget *parent) : QWidget(parent) {
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(2, 0, 2, 0);
    hint = new QLabel("Щёлкните правой кнопкой по ответу Codex и выберите «Закрепить ответ».", this);
    hint->setWordWrap(true);
    layout->addWidget(hint);
    list = new QListWidget(this);
    list->setObjectName("codexPinList");
    list->setAccessibleName("Закреплённые ответы");
    list->setWordWrap(true);
    layout->addWidget(list, 1);
    auto *actions = new QHBoxLayout;
    rename = new QToolButton(this);
    rename->setText("Переименовать");
    remove = new QToolButton(this);
    remove->setText("Открепить");
    actions->addWidget(rename);
    actions->addWidget(remove);
    actions->addStretch();
    layout->addLayout(actions);
    connect(rename, &QToolButton::clicked, this, &CodexPins::renamePin);
    connect(remove, &QToolButton::clicked, this, &CodexPins::removePin);
    connect(list, &QListWidget::currentRowChanged, this, &CodexPins::updateActions);
    const auto jump = [this](QListWidgetItem *item) { emit jumpRequested(item->data(pinRole).toJsonObject()); };
    connect(list, &QListWidget::itemClicked, this, jump);
    connect(list, &QListWidget::itemActivated, this, jump);
    list->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(list, &QListWidget::customContextMenuRequested, this, [this](const QPoint &point) {
        auto *item = list->itemAt(point);
        if (!item)
            return;
        list->setCurrentItem(item);
        QMenu menu(this);
        menu.addAction("Переименовать", this, &CodexPins::renamePin);
        menu.addAction("Открепить", this, &CodexPins::removePin);
        menu.exec(list->viewport()->mapToGlobal(point));
    });
    for (auto it = local.begin(); it != local.end(); ++it)
        append(it.key(), it.value().toObject());
    setThread(thread);
    updateActions();
}

void CodexPins::setThread(const QString &thread) {
    if (thread.isEmpty())
        return;
    const auto next = "codex/pins/" + digest(thread) + '/';
    if (next == group)
        return;
    const auto local = localState();
    group = next;
    auto prefs = settings();
    prefs.beginGroup(group.chopped(1));
    for (auto it = local.begin(); it != local.end(); ++it)
        prefs.setValue(it.key(), QJsonDocument(it.value().toObject()).toJson(QJsonDocument::Compact));
    list->clear();
    auto keys = prefs.childKeys();
    keys.sort();
    for (const auto &key : keys)
        append(key, QJsonDocument::fromJson(prefs.value(key).toByteArray()).object());
    updateActions();
}

QJsonObject CodexPins::localState() const {
    QJsonObject result;
    if (group.isEmpty())
        for (int i = 0; i < list->count(); ++i) {
            const auto *item = list->item(i);
            result.insert(item->data(keyRole).toString(), item->data(pinRole).toJsonObject());
        }
    return result;
}

void CodexPins::save(const QString &key, const QJsonObject &pin) {
    if (group.isEmpty())
        return;
    auto prefs = settings();
    if (pin.isEmpty())
        prefs.remove(group + key);
    else
        prefs.setValue(group + key, QJsonDocument(pin).toJson(QJsonDocument::Compact));
    prefs.sync();
}

void CodexPins::append(const QString &key, const QJsonObject &pin) {
    if (pin["title"].toString().isEmpty())
        return;
    auto *item = new QListWidgetItem(pin["title"].toString(), list);
    item->setData(keyRole, key);
    item->setData(pinRole, pin);
    item->setToolTip(item->text());
}

int CodexPins::locate(const QJsonArray &messages, const QJsonObject &pin) {
    const auto id = pin["itemId"].toString();
    if (!id.isEmpty()) {
        int found = -1;
        for (int i = 0; i < messages.size(); ++i) {
            const auto record = messages.at(i).toObject();
            if (record["role"] == "Кодекс" && record["itemId"] == id) {
                if (found >= 0) {
                    found = -1;
                    break;
                }
                found = i;
            }
        }
        if (found >= 0)
            return found;
    }
    // Older saved transcripts and reconstructed server history can lack stable item IDs.
    int occurrence = 0;
    const auto hash = pin["digest"].toString();
    for (int i = 0; i < messages.size(); ++i) {
        const auto record = messages.at(i).toObject();
        if (record["role"] != "Кодекс")
            continue;
        if (digest(record["text"].toString()) == hash && occurrence++ == pin["occurrence"].toInt())
            return i;
    }
    return -1;
}

void CodexPins::pin(const QJsonArray &messages, int index) {
    if (index < 0 || index >= messages.size())
        return;
    const auto record = messages.at(index).toObject();
    const auto message = record["text"].toString();
    if (record["role"] != "Кодекс" || message.trimmed().isEmpty())
        return;
    const auto id = record["itemId"].toString();
    const auto hash = digest(message);
    int occurrence = 0;
    for (int i = 0; i < index; ++i) {
        const auto earlier = messages.at(i).toObject();
        if (earlier["role"] == "Кодекс" && earlier["text"] == message)
            ++occurrence;
    }
    for (int i = 0; i < list->count(); ++i) {
        auto *item = list->item(i);
        const auto pin = item->data(pinRole).toJsonObject();
        if ((pin["digest"] == hash || (!id.isEmpty() && pin["itemId"] == id)) && locate(messages, pin) == index) {
            list->setCurrentItem(item);
            return;
        }
    }
    const QJsonObject pin{{"title", excerpt(message)}, {"itemId", id}, {"digest", hash}, {"occurrence", occurrence}};
    const auto key = QString::number(QDateTime::currentMSecsSinceEpoch()) + "-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
    append(key, pin);
    save(key, pin);
    list->setCurrentRow(list->count() - 1);
    updateActions();
}

void CodexPins::renamePin() {
    auto *item = list->currentItem();
    if (!item)
        return;
    bool ok;
    const auto title = QInputDialog::getText(this, "Название закрепления", "Название", QLineEdit::Normal, item->text(), &ok).trimmed();
    if (!ok || title.isEmpty())
        return;
    auto pin = item->data(pinRole).toJsonObject();
    pin["title"] = title;
    item->setData(pinRole, pin);
    item->setText(title);
    item->setToolTip(title);
    save(item->data(keyRole).toString(), pin);
}

void CodexPins::removePin() {
    if (auto *item = list->currentItem()) {
        save(item->data(keyRole).toString(), {});
        delete item;
        updateActions();
    }
}

void CodexPins::updateActions() {
    hint->setVisible(list->count() == 0);
    rename->setEnabled(list->currentItem());
    remove->setEnabled(list->currentItem());
}
