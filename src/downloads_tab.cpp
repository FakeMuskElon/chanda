#include "downloads_tab.hpp"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLocale>
#include <QMimeData>
#include <QUrl>
#include <QPushButton>
#include <QSettings>
#include <QTreeWidget>
#include <QUuid>
#include <QVBoxLayout>

namespace {
enum Role { Path = Qt::UserRole, Saved, TransferId };
class DownloadList final : public QTreeWidget {
public:
    using QTreeWidget::QTreeWidget;
protected:
    Qt::DropActions supportedDropActions() const override { return Qt::CopyAction; }
    QStringList mimeTypes() const override { return {"text/uri-list"}; }
    QMimeData *mimeData(const QList<QTreeWidgetItem *> &items) const override {
        QList<QUrl> urls;
        for (const auto *item : items) {
            const auto path = item->data(0, Path).toString();
            if (item->data(0, Saved).toBool() && QFileInfo(path).isFile())
                urls.append(QUrl::fromLocalFile(path));
        }
        if (urls.isEmpty())
            return nullptr;
        auto *mime = new QMimeData;
        mime->setUrls(urls);
        return mime;
    }
};
}

DownloadsTab::DownloadsTab(QSettings &prefs, QWidget *parent) : WebDownloads(parent), settings(prefs) {
    setObjectName("downloadsTab");
    auto *layout = new QVBoxLayout(this);
    list = new DownloadList(this);
    list->setDragDropMode(QAbstractItemView::DragOnly);
    list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    list->setRootIsDecorated(false);
    list->setHeaderLabels({"Файл", "Папка сохранения", "Состояние"});
    list->header()->setStretchLastSection(false);
    list->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    list->setColumnWidth(0, 210);
    list->setColumnWidth(2, 185);
    layout->addWidget(list);
    auto *actions = new QHBoxLayout;
    reveal = new QPushButton("Показать в папке", this);
    reveal->setObjectName("revealDownload");
    cancel = new QPushButton("Отменить загрузку", this);
    actions->addWidget(reveal);
    actions->addWidget(cancel);
    actions->addStretch();
    layout->addLayout(actions);
    connect(reveal, &QPushButton::clicked, this, [this] {
        if (auto *item = list->currentItem(); item && item->data(0, Saved).toBool())
            emit revealRequested(item->data(0, Path).toString());
    });
    connect(cancel, &QPushButton::clicked, this, [this] {
        if (const auto *row = list->currentItem()) {
            const auto transfer = active.value(row->data(0, TransferId).toULongLong());
            if (transfer.cancel)
                transfer.cancel();
        }
    });
    connect(list, &QTreeWidget::itemActivated, reveal, &QPushButton::click);
    connect(list, &QTreeWidget::currentItemChanged, this, &DownloadsTab::updateActions);
    settings.beginGroup("web/downloadHistory");
    auto keys = settings.childKeys();
    keys.sort();
    for (const auto &key : keys)
        insert(settings.value(key).toString(), "Сохранено", true);
    settings.endGroup();
    updateActions();
}

QTreeWidgetItem *DownloadsTab::insert(const QString &path, const QString &state, bool saved) {
    const QFileInfo target(path);
    auto *row = new QTreeWidgetItem({target.fileName(), QDir::toNativeSeparators(target.absolutePath()), state});
    row->setData(0, Path, path);
    row->setData(0, Saved, saved);
    row->setToolTip(0, QDir::toNativeSeparators(path));
    row->setToolTip(1, row->text(1));
    list->insertTopLevelItem(0, row);
    return row;
}

quint64 DownloadsTab::started(const QString &path, std::function<void()> cancelTransfer) {
    const auto id = ++nextId;
    auto *row = insert(path, "Скачивание…", false);
    row->setData(0, TransferId, id);
    active.insert(id, {row, std::move(cancelTransfer)});
    if (!list->currentItem())
        list->setCurrentItem(row);
    emit notice("Скачивание началось. Ход загрузки доступен в разделе «Загрузки».");
    return id;
}

void DownloadsTab::progress(quint64 id, qint64 received, qint64 total) {
    const auto transfer = active.constFind(id);
    if (transfer == active.cend())
        return;
    const QLocale locale;
    auto size = locale.formattedDataSize(received);
    if (total > 0)
        size += " из " + locale.formattedDataSize(total);
    transfer->row->setText(2, size);
}

void DownloadsTab::finished(quint64 id, bool saved, const QString &error) {
    auto *row = active.take(id).row;
    if (!row)
        return;
    const auto path = row->data(0, Path).toString();
    row->setData(0, Saved, saved);
    if (saved) {
        const auto key = QString::number(QDateTime::currentMSecsSinceEpoch()) + "-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
        settings.setValue("web/downloadHistory/" + key, path);
        settings.sync();
        row->setText(2, "Сохранено");
        emit notice("Сохранено в " + QDir::toNativeSeparators(path));
    } else {
        row->setText(2, error.isEmpty() ? QString("Отменено") : error);
        row->setToolTip(2, row->text(2));
        if (!error.isEmpty())
            emit notice("Не удалось скачать " + row->text(0) + ". " + error);
    }
    updateActions();
}

void DownloadsTab::updateActions() {
    const auto *row = list->currentItem();
    reveal->setEnabled(row && row->data(0, Saved).toBool());
    cancel->setEnabled(row && active.contains(row->data(0, TransferId).toULongLong()));
}
