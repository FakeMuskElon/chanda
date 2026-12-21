#include "browser.hpp"
#include "editor_surface.hpp"
#include "appearance.hpp"
#include "window.hpp"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCollator>
#include <QDesktopServices>
#include <QDir>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QPointer>
#include <QScrollArea>
#include <QScrollBar>
#include <limits>
#include <QSet>
#include <QShortcut>
#include <QSortFilterProxyModel>
#include <QSplitter>
#include <QStyle>
#include <QTableView>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QtConcurrentRun>

#ifdef Q_OS_WIN
#include <windows.h>
#include <shellapi.h>
#endif

namespace {
QString sizeText(qint64 bytes) {
    return QLocale(QLocale::Russian).formattedDataSize(bytes, 1, QLocale::DataSizeIecFormat);
}

QJsonObject makeLocation(const Files::Location &location) {
    return {{"path", location.path}, {"inside", location.archiveFolder}, {"archive", location.archive}};
}

Files::Location getLocation(const QJsonObject &data) {
    return {data["path"].toString(), data["inside"].toString(), data["archive"].toBool()};
}

QToolButton *navButton(const QString &text, const QString &hint, QWidget *owner) {
    auto *button = new QToolButton(owner);
    button->setText(text);
    button->setToolTip(hint);
    button->setAccessibleName(hint);
    return button;
}

QString displayName(const Files::Location &location) {
    const QString name = QFileInfo(location.archive && !location.archiveFolder.isEmpty()
        ? location.archiveFolder : location.path).fileName();
    return name.isEmpty() ? QDir::toNativeSeparators(location.path) : name;
}

QStringList localPaths(const QMimeData *data) {
    QStringList result;
    for (const auto &url : data->urls())
        if (url.isLocalFile())
            result.append(QDir::cleanPath(url.toLocalFile()));
    return result;
}

const char cutMime[] = "application/x-listva-cut";
} // namespace

class EntryModel final : public QAbstractTableModel {
public:
    using QAbstractTableModel::QAbstractTableModel;
    QList<Files::Entry> rows;
    QIcon file, folder, archive;
    bool withLocation = false;
    bool localFiles = true;

    Qt::ItemFlags flags(const QModelIndex &index) const override {
        auto flags = QAbstractTableModel::flags(index);
        if (localFiles && index.isValid())
            flags |= Qt::ItemIsDragEnabled;
        return flags;
    }
    QStringList mimeTypes() const override { return {"text/uri-list"}; }
    QMimeData *mimeData(const QModelIndexList &indexes) const override {
        if (!localFiles)
            return nullptr;
        QList<QUrl> urls;
        QSet<int> seen;
        for (const auto &index : indexes) {
            if (index.isValid() && !seen.contains(index.row())) {
                seen.insert(index.row());
                urls.append(QUrl::fromLocalFile(rows.at(index.row()).path));
            }
        }
        auto *mime = new QMimeData;
        mime->setUrls(urls);
        return mime;
    }

    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : rows.size(); }
    int columnCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : 4; }
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        if (orientation == Qt::Horizontal && role == Qt::DisplayRole)
            return QStringList{"Имя", "Размер", "Изменён", "Расположение"}.value(section);
        return {};
    }
    QVariant data(const QModelIndex &index, int role) const override {
        if (!index.isValid() || index.row() >= rows.size())
            return {};
        const auto &entry = rows.at(index.row());
        if (role == Qt::DecorationRole && index.column() == 0)
            return entry.directory ? folder : (QFileInfo(entry.name).suffix().compare("zip", Qt::CaseInsensitive) == 0
                                              ? archive : file);
        if (role == Qt::ToolTipRole)
            return entry.path;
        if (role == Qt::TextAlignmentRole && index.column() == 1)
            return int(Qt::AlignRight | Qt::AlignVCenter);
        if (role != Qt::DisplayRole)
            return {};
        switch (index.column()) {
        case 0: return entry.name;
        case 1: return entry.directory ? QString{} : sizeText(entry.size);
        case 2: return entry.modified.isValid() ? entry.modified.toLocalTime().toString("dd.MM.yyyy  HH:mm") : QString{};
        default: {
            const QString path = QFileInfo(entry.relative).path();
            return path == "." ? QString{} : path;
        }
        }
    }

    void reset(QList<Files::Entry> next) {
        beginResetModel();
        rows = std::move(next);
        endResetModel();
    }
};

class EntrySort final : public QSortFilterProxyModel {
    QCollator collator{QLocale(QLocale::Russian)};
public:
    explicit EntrySort(QObject *parent) : QSortFilterProxyModel(parent) {
        collator.setCaseSensitivity(Qt::CaseInsensitive);
        collator.setNumericMode(true);
    }
    bool lessThan(const QModelIndex &left, const QModelIndex &right) const override {
        const auto *model = static_cast<EntryModel *>(sourceModel());
        const auto &a = model->rows.at(left.row()), &b = model->rows.at(right.row());
        if (a.directory != b.directory)
            return sortOrder() == Qt::AscendingOrder ? a.directory : b.directory;
        if (left.column() == 1 && a.size != b.size)
            return a.size < b.size;
        if (left.column() == 2 && a.modified != b.modified)
            return a.modified < b.modified;
        if (left.column() == 3 && a.relative != b.relative)
            return collator.compare(a.relative, b.relative) < 0;
        const int cmp = collator.compare(a.name, b.name);
        return cmp ? cmp < 0 : a.path < b.path;
    }
};

class BrowserView final : public QTableView {
public:
    using QTableView::QTableView;
    std::function<void(const QStringList &, const QModelIndex &, bool)> dropFiles;
    bool dropEnabled = false;
protected:
    void dragEnterEvent(QDragEnterEvent *event) override {
        if (dropEnabled && !localPaths(event->mimeData()).isEmpty() && event->possibleActions().testFlag(Qt::CopyAction)) {
            event->setDropAction(Qt::CopyAction);
            event->accept();
        }
    }
    void dragMoveEvent(QDragMoveEvent *event) override {
        if (dropEnabled && !localPaths(event->mimeData()).isEmpty() && event->possibleActions().testFlag(Qt::CopyAction)) {
            event->setDropAction(Qt::CopyAction);
            event->accept();
        }
    }
    void dropEvent(QDropEvent *event) override {
        const auto paths = localPaths(event->mimeData());
        if (dropEnabled && !paths.isEmpty() && event->possibleActions().testFlag(Qt::CopyAction)) {
            event->setDropAction(Qt::CopyAction);
            event->accept();
            dropFiles(paths, indexAt(event->position().toPoint()), false);
        }
    }
};

Browser::Browser(Window *owner, const QString &path, const QJsonObject &saved, const QString &initialSelection) : QWidget(owner), window(owner) {
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(6);
    auto *nav = new QHBoxLayout;
    back = navButton("‹", "Назад (Alt+←)", this);
    forward = navButton("›", "Вперёд (Alt+→)", this);
    auto *upButton = navButton("↑", "Родительская папка (Alt+↑)", this);
    auto *refresh = navButton("↻", "Обновить (F5)", this);
    for (auto *button : {back, forward, upButton, refresh})
        nav->addWidget(button);
    address = new QLineEdit(this);
    address->setObjectName("address");
    address->setAccessibleName("Адрес папки");
    address->setClearButtonEnabled(true);
    nav->addWidget(address, 5);
    query = new QLineEdit(this);
    query->setObjectName("search");
    query->setAccessibleName("Поиск по имени");
    query->setPlaceholderText("Найти по имени");
    query->setClearButtonEnabled(true);
    nav->addWidget(query, 2);
    deep = new QCheckBox("В подпапках", this);
    nav->addWidget(deep);
    outer->addLayout(nav);
    toolbar = new QToolBar(this);
    toolbar->setObjectName("fileActions");
    toolbar->setMovable(false);
    toolbar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    toolbar->setIconSize(QSize(18, 18));
    outer->addWidget(toolbar);

    split = new QSplitter(Qt::Horizontal, this);
    split->setChildrenCollapsible(false);
    outer->addWidget(split, 1);
    view = new BrowserView(split);
    view->setObjectName("fileList");
    view->setSelectionBehavior(QAbstractItemView::SelectRows);
    view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    view->setAlternatingRowColors(true);
    view->setShowGrid(false);
    view->setAcceptDrops(true);
    view->viewport()->setAcceptDrops(true);
    view->setDragDropMode(QAbstractItemView::DragDrop);
    view->setDefaultDropAction(Qt::CopyAction);
    view->setContextMenuPolicy(Qt::CustomContextMenu);
    view->verticalHeader()->hide();
    view->verticalHeader()->setDefaultSectionSize(29);
    model = new EntryModel(view);
    model->archive = style()->standardIcon(QStyle::SP_DriveHDIcon);
    sort = new EntrySort(view);
    sort->setSourceModel(model);
    view->setModel(sort);
    view->setSortingEnabled(true);
    view->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    view->horizontalHeader()->setMinimumSectionSize(65);
    view->setColumnWidth(1, 105);
    view->setColumnWidth(2, 145);
    view->setColumnWidth(3, 135);
    view->sortByColumn(qBound(0, saved["sort"].toInt(), 3),
        saved["descending"].toBool() ? Qt::DescendingOrder : Qt::AscendingOrder);

    auto *side = new QWidget(split);
    side->setObjectName("fileSidebar");
    side->setMinimumWidth(225);
    auto *sideLayout = new QVBoxLayout(side);
    sideLayout->setContentsMargins(11, 6, 8, 6);
    previewPane = new QWidget(side);
    auto *previewLayout = new QVBoxLayout(previewPane);
    previewLayout->setContentsMargins(0, 0, 0, 0);
    details = new QLabel(previewPane);
    details->setObjectName("previewTitle");
    details->setTextInteractionFlags(Qt::TextSelectableByMouse);
    details->setTextFormat(Qt::PlainText);
    details->setWordWrap(true);
    summary = new QLabel(previewPane);
    summary->setObjectName("previewSummary");
    summary->setWordWrap(true);
    image = new QLabel(previewPane);
    image->setAlignment(Qt::AlignCenter);
    image->setMinimumSize(20, 20);
    previewText = new EditorSurface(previewPane);
    previewText->setObjectName("previewText");
    previewText->setReadOnly(true);
    previewText->setFrameShape(QFrame::NoFrame);
    previewLayout->addWidget(details);
    previewLayout->addWidget(summary);
    previewLayout->addWidget(image, 0);
    previewLayout->addWidget(previewText, 1);
    filterPane = new QWidget(side);
    auto *filterLayout = new QVBoxLayout(filterPane);
    filterLayout->setContentsMargins(0, 0, 0, 0);
    auto *filterTitle = new QLabel("Фильтры", filterPane);
    filterTitle->setObjectName("previewTitle");
    filterLayout->addWidget(filterTitle);
    for (const auto &name : Files::categories()) {
        auto *box = new QCheckBox(name, filterPane);
        types.insert(name, box);
        filterLayout->addWidget(box);
        connect(box, &QCheckBox::toggled, this, &Browser::filterChanged);
    }
    auto *range = new QFormLayout;
    dateFrom = new QLineEdit(filterPane);
    dateTo = new QLineEdit(filterPane);
    minSize = new QLineEdit(filterPane);
    maxSize = new QLineEdit(filterPane);
    dateFrom->setPlaceholderText("ДД.ММ.ГГГГ");
    dateTo->setPlaceholderText("ДД.ММ.ГГГГ");
    minSize->setPlaceholderText("500 Б");
    maxSize->setPlaceholderText("2 МиБ");
    range->addRow("Дата с", dateFrom);
    range->addRow("Дата по", dateTo);
    range->addRow("Размер от", minSize);
    range->addRow("Размер до", maxSize);
    filterLayout->addLayout(range);
    auto *dates = new QHBoxLayout;
    for (const auto &[days, label] : QList<QPair<int, QString>>{{1, "Сегодня"}, {7, "7 дней"}, {30, "30 дней"}}) {
        auto *button = new QPushButton(label, filterPane);
        dates->addWidget(button);
        connect(button, &QPushButton::clicked, this, [this, days] {
            auto current = filter();
            current.from = QDate::currentDate().addDays(1 - days).toString("dd.MM.yyyy");
            current.to = QDate::currentDate().toString("dd.MM.yyyy");
            setFilter(current);
        });
    }
    filterLayout->addLayout(dates);
    auto *reset = new QPushButton("Сбросить фильтры", filterPane);
    filterLayout->addWidget(reset, 0, Qt::AlignLeft);
    connect(reset, &QPushButton::clicked, this, [this] { setFilter({}); });
    filterLayout->addStretch();
    auto *scroll = new QScrollArea(side);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(filterPane);
    scroll->setObjectName("filterScroll");
    sideLayout->addWidget(previewPane);
    sideLayout->addWidget(scroll);
    caption = new QLabel(this);
    caption->setObjectName("listingStatus");
    caption->setTextFormat(Qt::PlainText);
    outer->addWidget(caption);
    split->setStretchFactor(0, 1);
    split->setStretchFactor(1, 0);
    split->setSizes({740, saved["sideWidth"].toInt(265)});
    sidePanel(qBound(0, saved["panel"].toInt(1), 2));

    delay = new QTimer(this);
    delay->setSingleShot(true);
    delay->setInterval(160);
    previewDelay = new QTimer(this);
    previewDelay->setSingleShot(true);
    previewDelay->setInterval(100);
    watcher = new QFileSystemWatcher(this);
    connect(watcher, &QFileSystemWatcher::directoryChanged, this, [this] { delay->start(); });
    connect(watcher, &QFileSystemWatcher::fileChanged, this, [this] { delay->start(); });
    connect(delay, &QTimer::timeout, this, &Browser::reload);
    connect(previewDelay, &QTimer::timeout, this, &Browser::updatePreview);
    for (auto *field : {dateFrom, dateTo, minSize, maxSize})
        connect(field, &QLineEdit::textChanged, this, &Browser::filterChanged);
    connect(back, &QToolButton::clicked, this, [this] { visitHistory(-1); });
    connect(forward, &QToolButton::clicked, this, [this] { visitHistory(1); });
    connect(upButton, &QToolButton::clicked, this, &Browser::up);
    connect(refresh, &QToolButton::clicked, this, &Browser::reload);
    connect(address, &QLineEdit::returnPressed, this, [this] {
        if (!window->openWebAddress(address->text(), this))
            go(address->text());
    });
    connect(query, &QLineEdit::textChanged, this, [this] {
        if (restoring)
            return;
        if (deep->isChecked())
            delay->start();
        else
            applyListing();
    });
    connect(deep, &QCheckBox::toggled, this, [this] { if (!restoring) reload(); });
    connect(view, &QTableView::doubleClicked, this, [this] { openEntry(); });
    connect(view, &QTableView::customContextMenuRequested, this, &Browser::contextMenu);
    connect(view->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] {
        ++previewId;
        previewDelay->start();
    });
    view->dropFiles = [this](const QStringList &paths, const QModelIndex &index, bool) {
        QString target = folder();
        if (index.isValid()) {
            const auto &entry = model->rows.at(sort->mapToSource(index).row());
            if (entry.directory)
                target = entry.path;
        }
        transfer(paths, target, false);
    };
    rebuildToolbar();
    shortcuts();
    restoring = true;
    hidden = saved["hidden"].toBool() || (!initialSelection.isEmpty() && QFileInfo(initialSelection).isHidden());
    query->setText(saved["query"].toString());
    deep->setChecked(saved["deep"].toBool());
    const auto f = saved["filter"].toObject();
    Files::Filter savedFilter;
    for (const auto type : f["types"].toArray())
        savedFilter.types.append(type.toString());
    savedFilter.from = f["from"].toString();
    savedFilter.to = f["to"].toString();
    savedFilter.min = f["min"].toString();
    savedFilter.max = f["max"].toString();
    setFilter(savedFilter);
    for (const auto savedPosition : saved["history"].toArray())
        history.append(getLocation(savedPosition.toObject()));
    position = qBound(-1, saved["position"].toInt(-1), int(history.size()) - 1);
    restoring = false;
    if (position >= 0) {
        for (const auto item : saved["selected"].toArray())
            restoreSelection.append(item.toString());
        scrollPosition = saved["scrollY"].toInt(-1);
        navigate(history.at(position), saved["selection"].toString(), false);
    }
    else if (!initialSelection.isEmpty())
        navigate({path, {}, false}, initialSelection);
    else
        go(path.isEmpty() ? QDir::homePath() : path);
    if (position < 0)
        go(QDir::homePath());
}

QString Browser::folder() const {
    return location.archive ? QFileInfo(location.path).absolutePath() : location.path;
}

QString Browser::title() const {
    return displayName(location);
}

QJsonObject Browser::state() const {
    QJsonArray places;
    for (const auto &item : history)
        places.append(makeLocation(item));
    const auto current = filter();
    QJsonArray activeTypes;
    for (const auto &type : current.types)
        activeTypes.append(type);
    const auto entries = selected();
    QJsonArray selectedPaths;
    for (const auto &entry : entries)
        selectedPaths.append(entry.path);
    return {{"kind", "files"}, {"selected", selectedPaths}, {"scrollY", view->verticalScrollBar()->value()}, {"history", places}, {"position", position},
        {"query", query->text()}, {"deep", deep->isChecked()}, {"hidden", hidden}, {"panel", panel},
        {"selection", entries.isEmpty() ? selection : entries.first().path},
        {"sort", view->horizontalHeader()->sortIndicatorSection()},
        {"descending", view->horizontalHeader()->sortIndicatorOrder() == Qt::DescendingOrder},
        {"sideWidth", split->sizes().value(1, 265)},
        {"filter", QJsonObject{{"types", activeTypes}, {"from", current.from}, {"to", current.to},
                               {"min", current.min}, {"max", current.max}}}};
}

void Browser::go(const QString &path) {
    const QString typed = QDir::fromNativeSeparators(path);
    const auto separator = typed.indexOf("::/");
    const QDir base(location.path.isEmpty() ? QDir::currentPath() : folder());
    if (separator >= 0 || (location.archive && !typed.isEmpty() && QDir::isRelativePath(typed))) {
        const QString zip = separator >= 0 ? base.absoluteFilePath(typed.left(separator)) : location.path;
        QString inside = separator >= 0 ? typed.mid(separator + 3) : location.archiveFolder + '/' + typed;
        while (inside.startsWith('/'))
            inside.remove(0, 1);
        inside = QDir::cleanPath('/' + inside).mid(1);
        if (!QFileInfo(zip).isFile()) {
            window->status("ZIP недоступен: " + zip);
            return;
        }
        navigate({QDir::cleanPath(zip), inside, true});
        return;
    }
    const QFileInfo target(base.absoluteFilePath(typed));
    const bool zip = target.isFile() && target.suffix().compare("zip", Qt::CaseInsensitive) == 0;
    if (!zip && target.isFile() && window->openMailFile(target.absoluteFilePath()))
        return;
    if (!zip && target.isFile() && window->openPdf(target.absoluteFilePath(), this))
        return;
    if (!zip && target.isFile() && window->openMedia(target.absoluteFilePath(), this))
        return;
    if (!zip && Files::opensAsText(target.absoluteFilePath())) {
        window->openTextFile(target.absoluteFilePath(), this);
        return;
    }
    if (!target.isDir() && !zip) {
        window->status("Папка, ZIP или текстовый файл недоступны: " + path);
        return;
    }
    navigate({QDir::cleanPath(target.absoluteFilePath()), {}, zip});
}

void Browser::navigate(const Files::Location &next, QString select, bool reset) {
    const Files::Location target = next;
    if (reset) {
        if (position >= 0 && location == target) {
            reload();
            return;
        }
        while (history.size() > position + 1)
            history.removeLast();
        history.append(target);
        if (history.size() > 80)
            history.removeFirst();
        position = history.size() - 1;
    }
    if (reset || location != target) {
        if (cancel)
            cancel->store(true);
        listing = {};
        model->reset({});
        ++previewId;
    }
    location = target;
    selection = select;
    if (reset) {
        restoring = true;
        query->clear();
        setFilter({});
        restoring = false;
    }
    address->setText(QDir::toNativeSeparators(target.path) +
                     (target.archive ? "::/" + target.archiveFolder : QString{}));
    back->setEnabled(position > 0);
    forward->setEnabled(position + 1 < history.size());
    view->dropEnabled = !target.archive;
    model->localFiles = !target.archive;
    const auto watched = watcher->directories() + watcher->files();
    if (!watched.isEmpty())
        watcher->removePaths(watched);
    watcher->addPath(folder());
    if (target.archive)
        watcher->addPath(target.path);
    emit titleChanged(title());
    reload();
}

void Browser::visitHistory(int offset) {
    const int next = position + offset;
    if (next < 0 || next >= history.size())
        return;
    position = next;
    restoring = true;
    query->clear();
    setFilter({});
    restoring = false;
    navigate(history.at(position), {}, false);
}

void Browser::up() {
    if (location.archive && !location.archiveFolder.isEmpty()) {
        const QString parent = QFileInfo(location.archiveFolder).path();
        navigate({location.path, parent == "." ? QString{} : parent, true}, location.archiveFolder);
        return;
    }
    if (location.archive) {
        navigate({folder(), {}, false}, location.path);
        return;
    }
    QDir current(location.path);
    if (!current.isRoot() && current.cdUp())
        navigate({current.absolutePath(), {}, false}, location.path);
}

void Browser::reload() {
    delay->stop();
    if (cancel)
        cancel->store(true);
    cancel = std::make_shared<std::atomic_bool>(false);
    auto *job = new QFutureWatcher<Files::Listing>(this);
    const auto token = cancel;
    const auto at = location;
    const bool recursive = deep->isChecked();
    const QString name = recursive ? query->text().trimmed() : QString{};
    const bool includeHidden = hidden;
    busy = true;
    caption->setText(recursive ? "Поиск в подпапках…" : "Чтение папки…");
    connect(job, &QFutureWatcher<Files::Listing>::finished, this, [this, job, token] {
        const auto result = job->result();
        job->deleteLater();
        if (token != cancel)
            return;
        busy = false;
        listing = result;
        if (location.archive && !watcher->files().contains(location.path) && QFileInfo::exists(location.path))
            watcher->addPath(location.path);
        if (!watcher->directories().contains(folder()) && QFileInfo(folder()).isDir())
            watcher->addPath(folder());
        applyListing();
    });
    const auto criteria = recursive ? filter() : Files::Filter{};
    job->setFuture(QtConcurrent::run([at, name, recursive, includeHidden, token, criteria] {
        return Files::list(at, name, recursive, includeHidden, token, criteria);
    }));
}

Files::Filter Browser::filter() const {
    Files::Filter result;
    for (auto it = types.cbegin(); it != types.cend(); ++it)
        if (it.value()->isChecked())
            result.types.append(it.key());
    result.from = dateFrom->text();
    result.to = dateTo->text();
    result.min = minSize->text();
    result.max = maxSize->text();
    return result;
}

void Browser::setFilter(const Files::Filter &value) {
    const bool previous = restoring;
    restoring = true;
    for (auto it = types.cbegin(); it != types.cend(); ++it)
        it.value()->setChecked(value.types.contains(it.key()));
    dateFrom->setText(value.from);
    dateTo->setText(value.to);
    minSize->setText(value.min);
    maxSize->setText(value.max);
    restoring = previous;
    filterChanged();
}

void Browser::filterChanged() {
    if (restoring)
        return;
    if (deep->isChecked())
        delay->start();
    else
        applyListing();
}

void Browser::applyListing() {
    if (restoring)
        return;
    const auto active = filter();
    QDate from, to;
    qint64 min, max;
    const bool valid = Files::parseFilter(active, from, to, min, max);
    QHash<QString, int> available, counts;
    QSet<QString> keep;
    for (const auto &entry : selected())
        keep.insert(entry.path);
    if (!selection.isEmpty())
        keep.insert(selection);
    for (const auto &path : std::as_const(restoreSelection))
        keep.insert(path);
    restoreSelection.clear();
    selection.clear();
    QList<Files::Entry> rows;
    const QString name = query->text().trimmed();
    qint64 bytes = 0;
    int fileCount = 0;
    if (valid) for (const auto &entry : listing.entries) {
        if (!entry.name.contains(name, Qt::CaseInsensitive))
            continue;
        if (active.active()) {
            const auto date = entry.modified.toLocalTime().date();
            if (entry.directory || entry.size < min || entry.size > max ||
                (from.isValid() && (!date.isValid() || date < from)) ||
                (to.isValid() && (!date.isValid() || date > to)))
                continue;
        }
        const QString kind = Files::category(entry);
        ++available[kind];
        if (!active.types.isEmpty() && !active.types.contains(kind))
            continue;
        ++counts[kind];
        if (!entry.directory) {
            bytes = qMin(std::numeric_limits<qint64>::max() - entry.size, bytes) + entry.size;
            ++fileCount;
        }
        rows.append(entry);
    }
    for (auto it = types.cbegin(); it != types.cend(); ++it)
        it.value()->setText(it.key() + "  ·  " + QString::number(
            deep->isChecked() && active.active() ? listing.available.value(it.key()) : available.value(it.key())));
    const int rowCount = rows.size();
    model->reset(std::move(rows));
    view->setColumnHidden(3, !deep->isChecked());
    for (int i = 0; i < model->rows.size() && !keep.isEmpty(); ++i) {
        if (!keep.remove(model->rows.at(i).path))
            continue;
        const auto index = sort->mapFromSource(model->index(i, 0));
        view->selectionModel()->select(index, QItemSelectionModel::Select | QItemSelectionModel::Rows);
        if (!view->currentIndex().isValid()) {
            view->selectionModel()->setCurrentIndex(index, QItemSelectionModel::NoUpdate);
            view->scrollTo(index);
        }
    }
    if (scrollPosition >= 0) {
        view->verticalScrollBar()->setValue(scrollPosition);
        scrollPosition = -1;
    }
    QStringList breakdown;
    if (counts.contains("Папки"))
        breakdown.append(QString("Папки  ·  %1").arg(counts.value("Папки")));
    for (const auto &type : Files::categories())
        if (counts.contains(type))
            breakdown.append(QString("%1  ·  %2").arg(type).arg(counts.value(type)));
    summary->setText(breakdown.join("\n"));
    QString message;
    if (!valid)
        message = "Проверьте диапазоны дат и размеров.";
    else if (!listing.error.isEmpty())
        message = listing.error;
    else if (busy)
        message = "Обновление…";
    else {
        message = QString("%1%2 объектов  ·  %3 файлов  ·  %4")
                    .arg(listing.limited ? "≥" : "").arg(rowCount).arg(fileCount).arg(sizeText(bytes));
        if (listing.limited)
            message += "  ·  Лимит поиска 5 000";
        if (listing.skipped)
            message += QString("  ·  Недоступных папок: %1").arg(listing.skipped);
    }
    caption->setText(message);
    updatePreview();
}

void Browser::sidePanel(int mode) {
    panel = mode;
    auto *side = previewPane->parentWidget();
    side->setVisible(mode != 0);
    previewPane->setVisible(mode == 1);
    side->findChild<QScrollArea *>("filterScroll")->setVisible(mode == 2);
    if (mode == 1)
        updatePreview();
}

QList<Files::Entry> Browser::selected() const {
    QList<Files::Entry> result;
    for (const auto &idx : view->selectionModel()->selectedRows()) {
        const auto from = sort->mapToSource(idx);
        if (from.isValid())
            result.append(model->rows.at(from.row()));
    }
    return result;
}

void Browser::updatePreview() {
    const quint64 id = ++previewId;
    if (panel != 1)
        return;
    const auto entries = selected();
    image->hide();
    previewText->clear();
    summary->setVisible(entries.size() != 1);
    details->setText(entries.isEmpty() ? "Состав папки" : QString("Выбрано: %1").arg(entries.size()));
    if (entries.size() != 1)
        return;
    const auto entry = entries.first();
    details->setText(entry.name + '\n' + Files::category(entry)
        + (entry.directory ? QString{} : "  ·  " + sizeText(entry.size))
        + (entry.modified.isValid() ? "\n" + entry.modified.toLocalTime().toString("dd.MM.yyyy HH:mm") : QString{}));
    if (entry.directory)
        return;
    const auto place = location;
    auto *job = new QFutureWatcher<Files::Preview>(this);
    connect(job, &QFutureWatcher<Files::Preview>::finished, this, [this, job, id, name = entry.name] {
        const auto result = job->result();
        job->deleteLater();
        if (id != previewId)
            return;
        if (!result.image.isNull()) {
            image->setPixmap(QPixmap::fromImage(result.image).scaled(qMax(180, image->width()), 290,
                                                                     Qt::KeepAspectRatio, Qt::SmoothTransformation));
            image->show();
        }
        previewText->setPlainText(result.text);
        previewText->configureSyntax(name, result.text, /*allowFolding=*/false);
    });
    job->setFuture(QtConcurrent::run([place, entry] { return Files::preview(place, entry); }));
}

void Browser::openEntry() {
    const auto entries = selected();
    if (entries.size() != 1)
        return;
    const auto &entry = entries.first();
    if (entry.directory) {
        navigate(location.archive ? Files::Location{location.path, entry.path, true}
                                  : Files::Location{entry.path, {}, false});
    } else if (location.archive) {
        sidePanel(1);
    } else if (QFileInfo(entry.path).suffix().compare("zip", Qt::CaseInsensitive) == 0) {
        navigate({entry.path, {}, true});
    } else if (window->openMailFile(entry.path)) {
        return;
    } else if (window->openPdf(entry.path, this)) {
        return;
    } else if (window->openMedia(entry.path, this)) {
        return;
    } else if (Files::opensAsText(entry.path)) {
        window->openTextFile(entry.path, this);
    } else {
        openExternal(entry);
    }
}

void Browser::openExternal(const Files::Entry &entry) {
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(entry.path)))
        window->status("Не удалось открыть: " + entry.name);
}
Browser::~Browser() {
    if (cancel)
        cancel->store(true);
}

void Browser::rebuildToolbar() {
    const auto oldActions = toolbar->actions();
    toolbar->clear();
    for (auto *action : oldActions)
        action->deleteLater();

    using Appearance::Icon;
    struct Command {
        Icon icon;
        std::function<void()> run;
    };
    const QHash<QString, Command> commands{
        {"Новый файл", {Icon::NewFile, [this] { create(false); }}},
        {"Новая папка", {Icon::NewFolder, [this] { create(true); }}},
        {"Копировать", {Icon::Copy, [this] { clipboard(false); }}},
        {"Вырезать", {Icon::Cut, [this] { clipboard(true); }}},
        {"Вставить", {Icon::Paste, [this] { paste(); }}},
        {"Свойства", {Icon::Properties, [this] { properties(); }}},
        {"Переименовать", {Icon::Rename, [this] { rename(); }}},
        {"Удалить", {Icon::Trash, [this] { trash(); }}},
        {"Копировать путь", {Icon::CopyPath, [this] { copyPaths(); }}},
        {"Фильтры", {Icon::Filter, [this] { sidePanel(panel == 2 ? 0 : 2); }}},
        {"Просмотр", {Icon::Preview, [this] { sidePanel(panel == 1 ? 0 : 1); }}},
        {"Командная строка", {Icon::Terminal, [this] { showTerminal(folder()); }}},
        {"Кодекс", {Icon::Codex, [this] { window->openCodex(folder()); }}}};
    const auto add = [this](const QString &name, Icon shape) {
        auto *action = toolbar->addAction(name);
        action->setToolTip(name);
        action->setData(int(shape));
        return action;
    };
    for (const auto &name : window->toolbar()) {
        const auto command = commands.constFind(name);
        if (command != commands.cend())
            connect(add(name, command->icon), &QAction::triggered, this, command->run);
    }

    auto *more = add("Ещё", Icon::More);
    auto *menu = new QMenu(toolbar);
    connect(more, &QObject::destroyed, menu, &QObject::deleteLater);
    menu->addAction("Свойства", this, &Browser::properties);
    menu->addAction("Переименовать…", this, &Browser::rename);
    menu->addAction("Извлечь…", this, &Browser::extract);
    menu->addAction("Копировать пути", this, &Browser::copyPaths);
    menu->addAction("Удалить в корзину", this, &Browser::trash);
    auto *showHidden = menu->addAction("Скрытые элементы");
    showHidden->setCheckable(true);
    connect(menu, &QMenu::aboutToShow, showHidden, [this, showHidden] { showHidden->setChecked(hidden); });
    connect(showHidden, &QAction::triggered, this, [this] { hidden = !hidden; reload(); });
    menu->addAction("Сбросить фильтры", this, [this] { setFilter({}); });
    more->setMenu(menu);
    if (auto *button = qobject_cast<QToolButton *>(toolbar->widgetForAction(more)))
        button->setPopupMode(QToolButton::InstantPopup);
    auto *space = new QWidget(toolbar);
    space->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    toolbar->addWidget(space);
    connect(add("Настроить", Icon::Configure), &QAction::triggered, window, &Window::configureToolbar);
    updateToolbarIcons();
}

void Browser::updateToolbarIcons() {
    model->folder = Appearance::entryIcon(true);
    model->file = Appearance::entryIcon(false);
    view->viewport()->update();
    for (auto *action : toolbar->actions())
        if (action->data().isValid())
            action->setIcon(Appearance::icon(static_cast<Appearance::Icon>(action->data().toInt())));
}

void Browser::contextMenu(const QPoint &point) {
    const auto index = view->indexAt(point);
    if (!index.isValid())
        view->clearSelection();
    else if (!view->selectionModel()->isRowSelected(index.row(), {}))
        view->selectionModel()->setCurrentIndex(index, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    const auto items = selected();
    QMenu menu(this);
    if (items.size() == 1) {
        const auto entry = items.first();
        const QFileInfo file(entry.path);
        const bool editable = !location.archive && !entry.directory && file.isFile() &&
                              file.suffix().compare("zip", Qt::CaseInsensitive) != 0;
        if (editable && Files::opensAsText(entry.path)) {
            menu.addAction("Редактировать", this, &Browser::openEntry);
            menu.addAction("Открыть в другом приложении", this, [this, entry] { openExternal(entry); });
        } else {
            menu.addAction("Открыть", this, &Browser::openEntry);
            if (editable)
                menu.addAction("Редактировать как текст", this, [this, entry] { window->openTextFile(entry.path, this); });
        }
        if (location.archive && !entry.directory)
            menu.addAction("Извлечь…", this, &Browser::extract);
        if (!location.archive && entry.link)
            menu.addAction("Перейти к объекту", this, &Browser::followLink);
        if (!location.archive && entry.directory)
            menu.addAction("Открыть в командной строке", this, [this, entry] { showTerminal(entry.path); });
    }
    if (!items.isEmpty())
        menu.addAction(items.size() == 1 ? "Копировать путь" : "Копировать пути", this, &Browser::copyPaths);
    if (!location.archive) {
        if (!items.isEmpty()) {
            menu.addSeparator();
            if (items.size() == 1 && !items.first().directory &&
                items.first().name.endsWith(".zip", Qt::CaseInsensitive)) {
                const QFileInfo archive(items.first().path);
                auto name = archive.completeBaseName();
                if (!Files::validName(name))
                    name = "Архив";
                auto target = archive.absoluteDir().filePath(name);
                if (QFileInfo::exists(target) || QFileInfo(target).isSymLink())
                    target = Files::collisionFree(target);
                auto *unpack = menu.addAction("Распаковать ZIP", this, [this, archive, target] {
                    runZip({archive.absoluteFilePath()}, target, true);
                });
                unpack->setStatusTip("Распаковать в " + QDir::toNativeSeparators(target));
            }
            menu.addAction("Архивировать в ZIP…", this, [this, items] { createZip(items); });
            menu.addSeparator();
        }
        QStringList media;
        for (const auto &entry : items)
            if (!entry.directory && window->canPlayMedia(entry.path))
                media.append(entry.path);
        if (!media.isEmpty())
            menu.addAction("Добавить в плей-лист", this, [this, media] {
                for (const auto &path : media)
                    window->openMedia(path, this);
            });
        if (items.isEmpty()) {
            menu.addAction("Новый файл…", this, [this] { create(false); });
            menu.addAction("Новая папка…", this, [this] { create(true); });
            menu.addAction("Обновить", this, &Browser::reload);
        } else {
            menu.addAction("Копировать", this, [this] { clipboard(false); });
            menu.addAction("Вырезать", this, [this] { clipboard(true); });
            if (items.size() == 1)
                menu.addAction("Переименовать…", this, &Browser::rename);
            menu.addAction("Удалить в корзину", this, &Browser::trash);
        }
        menu.addAction("Вставить", this, &Browser::paste);
    }
    menu.addAction("Свойства", this, &Browser::properties);
    menu.exec(view->viewport()->mapToGlobal(point));
}

void Browser::create(bool directory) {
    if (location.archive)
        return;
    bool ok;
    const auto name = QInputDialog::getText(this, directory ? "Новая папка" : "Новый файл",
        "Имя", QLineEdit::Normal, {}, &ok);
    if (!ok)
        return;
    if (!Files::validName(name)) {
        window->status("Имя недопустимо.");
        return;
    }
    const QString target = QDir(folder()).filePath(name);
    QFile file(target);
    if (directory ? !QDir(folder()).mkdir(name) : !file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        window->status(directory ? "Не удалось создать папку." : file.errorString());
        return;
    }
    file.close();
    selection = target;
    reload();
}

void Browser::rename() {
    const auto items = selected();
    if (location.archive || items.size() != 1)
        return;
    const auto entry = items.first();
    bool ok;
    const auto name = QInputDialog::getText(this, "Переименовать", "Новое имя",
                                           QLineEdit::Normal, entry.name, &ok);
    if (!ok || name == entry.name)
        return;
    if (!Files::validName(name)) {
        window->status("Имя недопустимо.");
        return;
    }
    const QString target = QFileInfo(entry.path).dir().filePath(name);
    if (!QDir().rename(entry.path, target)) {
        window->status("Не удалось переименовать. Проверьте имя и права доступа.");
        return;
    }
    selection = target;
    reload();
}

void Browser::trash() {
    const auto items = selected();
    if (location.archive || items.isEmpty() ||
        QMessageBox::question(this, "Корзина", QString("Переместить в корзину объектов: %1?").arg(items.size()),
                              QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
        return;
    QStringList failures;
    for (const auto &entry : items) {
        QFile file(entry.path);
        if (!file.moveToTrash())
            failures.append(entry.name + " · " + file.errorString());
    }
    if (!failures.isEmpty())
        window->status("Не перемещены в корзину: " + failures.join("; "));
    reload();
}

void Browser::properties() {
    const auto items = selected();
    if (items.size() > 1)
        return;
    const QString path = items.isEmpty() ? location.path : items.first().path;
#ifdef Q_OS_WIN
    if (!location.archive) {
        const auto native = QDir::toNativeSeparators(path).toStdWString();
        SHELLEXECUTEINFOW info{};
        info.cbSize = sizeof(info);
        info.fMask = SEE_MASK_INVOKEIDLIST;
        info.lpVerb = L"properties";
        info.lpFile = native.c_str();
        info.nShow = SW_SHOWNORMAL;
        if (ShellExecuteExW(&info))
            return;
    }
#endif
    const QFileInfo info(path);
    const qint64 size = items.isEmpty() ? info.size() : items.first().size;
    const auto time = items.isEmpty() ? info.lastModified() : items.first().modified;
    QMessageBox box(QMessageBox::Information, "Свойства",
        path + "\n\n" + QString("Размер: %1\nИзменён: %2").arg(sizeText(size), time.toLocalTime().toString()),
        QMessageBox::Ok, this);
    box.setTextFormat(Qt::PlainText);
    box.exec();
}

void Browser::followLink() {
    const auto items = selected();
    if (location.archive || items.size() != 1 || !items.first().link)
        return;
    const QFileInfo target(QFileInfo(items.first().path).symLinkTarget());
    if (!target.exists()) {
        window->status("Назначение ссылки недоступно.");
        return;
    }
    if (target.isHidden())
        hidden = true;
    if (target.isDir())
        navigate({target.absoluteFilePath(), {}, false});
    else if (location.path == target.absolutePath()) {
        selection = target.absoluteFilePath();
        reload();
    } else {
        navigate({target.absolutePath(), {}, false}, target.absoluteFilePath());
    }
}

void Browser::copyPaths() {
    QStringList paths;
    for (const auto &entry : selected())
        paths.append(location.archive ? QDir::toNativeSeparators(location.path) + "::/" + entry.path :
                                      QDir::toNativeSeparators(entry.path));
    if (!paths.isEmpty())
        QApplication::clipboard()->setText(paths.join('\n'));
}

void Browser::clipboard(bool move) {
    const auto items = selected();
    if (location.archive || items.isEmpty())
        return;
    QList<QUrl> urls;
    for (const auto &entry : items)
        urls.append(QUrl::fromLocalFile(entry.path));
    auto *mime = new QMimeData;
    mime->setUrls(urls);
    if (move) {
        mime->setData(cutMime, "1");
#ifdef Q_OS_WIN
        mime->setData("application/x-qt-windows-mime;value=\"Preferred DropEffect\"", QByteArray("\2\0\0\0", 4));
#elif defined(Q_OS_LINUX)
        QByteArray gnome("cut");
        for (const auto &url : urls)
            gnome += '\n' + url.toEncoded();
        mime->setData("x-special/gnome-copied-files", gnome);
        mime->setData("application/x-kde-cutselection", "1");
#endif
    }
    QApplication::clipboard()->setMimeData(mime);
    window->status(QString("%1 объектов в буфере обмена").arg(items.size()));
}

void Browser::paste() {
    if (location.archive)
        return;
    const auto *mime = QApplication::clipboard()->mimeData();
    if (!mime)
        return;
    auto paths = localPaths(mime);
    const auto gnome = mime->data("x-special/gnome-copied-files").split('\n');
    if (paths.isEmpty() && gnome.size() > 1) {
        for (const auto &line : gnome.mid(1)) {
            const auto url = QUrl::fromEncoded(line);
            if (url.isLocalFile())
                paths.append(url.toLocalFile());
        }
    }
    const bool nativeCut =
#ifdef Q_OS_WIN
        mime->data("application/x-qt-windows-mime;value=\"Preferred DropEffect\"").startsWith(char(2));
#else
        gnome.value(0) == "cut" || mime->data("application/x-kde-cutselection") == "1";
#endif
    const bool move = mime->hasFormat(cutMime) || nativeCut;
    if (paths.isEmpty()) {
        window->status("В буфере обмена нет файлов.");
        return;
    }
    transfer(paths, folder(), move, move);
}

void Browser::transfer(const QStringList &paths, const QString &target, bool move, bool localClipboard) {
    struct Task { QString from, to; bool replace; };
    static bool inProgress = false;
    if (inProgress) {
        window->status("Дождитесь окончания файловой операции.");
        return;
    }
    inProgress = true;
    QList<Task> tasks;
    QSet<QString> sources;
    for (const auto &entry : paths) {
        const QFileInfo input(entry);
        if (sources.contains(entry) || input.fileName().isEmpty())
            continue;
        sources.insert(entry);
        QString destination = QDir(target).filePath(input.fileName());
        const QFileInfo existing(destination);
        bool replace = false;
        if (existing.exists() || existing.isSymLink()) {
            if (entry == destination && move)
                continue;
            QMessageBox box(QMessageBox::Question, "Имя уже занято", input.fileName(),
                            QMessageBox::NoButton, this);
            box.setTextFormat(Qt::PlainText);
            auto *keep = box.addButton("Сохранить обе", QMessageBox::AcceptRole);
            auto *skip = box.addButton("Пропустить", QMessageBox::RejectRole);
            QPushButton *over = nullptr;
            if (entry != destination && input.isFile() && existing.isFile() &&
                !input.isSymLink() && !existing.isSymLink())
                over = box.addButton("Заменить", QMessageBox::DestructiveRole);
            auto *cancel = box.addButton(QMessageBox::Cancel);
            box.setDefaultButton(keep);
            box.exec();
            if (box.clickedButton() == cancel || !box.clickedButton()) {
                inProgress = false;
                return;
            }
            if (box.clickedButton() == skip)
                continue;
            replace = over && box.clickedButton() == over;
            if (!replace)
                destination = Files::collisionFree(destination);
        }
        tasks.append({entry, destination, replace});
    }
    if (tasks.isEmpty()) {
        inProgress = false;
        return;
    }
    const auto *clipboard = QApplication::clipboard()->mimeData();
    const QPointer<QMimeData> original(localClipboard ? const_cast<QMimeData *>(clipboard) : nullptr);
    window->status(move ? "Перенос объектов…" : "Копирование объектов…");
    auto *job = new QFutureWatcher<QStringList>(window);
    const QPointer<Browser> browser(this);
    connect(job, &QFutureWatcher<QStringList>::finished, window,
        [owner = window, job, browser, original, all = tasks.size() == sources.size()] {
            inProgress = false;
            const auto errors = job->result();
            job->deleteLater();
            if (errors.isEmpty() && all && original && QApplication::clipboard()->mimeData() == original)
                QApplication::clipboard()->clear();
            owner->status(errors.isEmpty() ? "Файловая операция завершена." : errors.join("\n"));
            if (browser)
                browser->reload();
        });
    job->setFuture(QtConcurrent::run([tasks, move] {
        QStringList errors;
        for (const auto &task : tasks) {
            const QString result = Files::transfer(task.from, task.to, move, task.replace);
            if (!result.isEmpty())
                errors.append(result);
        }
        return errors;
    }));
}

void Browser::createZip(const QList<Files::Entry> &items) {
    QStringList paths;
    for (const auto &entry : items)
        paths.append(entry.path);
    const QFileInfo first(paths.first());
    const auto parent = paths.size() == 1 ? first.absoluteDir() : QDir(folder());
    auto stem = items.first().directory ? first.fileName() : first.completeBaseName();
    if (paths.size() > 1 || stem.isEmpty())
        stem = "Архив";
    auto target = parent.filePath(stem + ".zip");
    if (QFileInfo::exists(target) || QFileInfo(target).isSymLink())
        target = Files::collisionFree(target);
    auto *dialog = new QInputDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName("createZipDialog");
    dialog->setWindowTitle("Архивировать в ZIP");
    dialog->setLabelText(QString("Имя архива · выбрано объектов: %1").arg(items.size()));
    dialog->setTextValue(QFileInfo(target).fileName());
    dialog->setOkButtonText("Создать");
    dialog->setCancelButtonText("Отмена");
    connect(dialog, &QDialog::accepted, this, [this, paths, parent, dialog] {
        auto name = dialog->textValue().trimmed();
        if (!Files::validName(name)) {
            window->status("Имя архива недопустимо.");
            return;
        }
        if (!name.endsWith(".zip", Qt::CaseInsensitive))
            name += ".zip";
        runZip(paths, parent.filePath(name), false);
    });
    dialog->open();
}

void Browser::runZip(const QStringList &paths, const QString &destination, bool unpack) {
    window->status(unpack ? "Распаковка ZIP…" : "Создание ZIP…");
    auto *job = new QFutureWatcher<QString>(window);
    connect(job, &QFutureWatcher<QString>::finished, window,
        [job, owner = window, browser = QPointer<Browser>(this), destination, unpack] {
            const auto error = job->result();
            job->deleteLater();
            if (!error.isEmpty()) {
                owner->status(error);
                return;
            }
            owner->status((unpack ? QString("ZIP распакован: ") : QString("Создан архив: ")) +
                          QDir::toNativeSeparators(destination));
            if (browser && !browser->location.archive &&
                QDir(browser->folder()) == QFileInfo(destination).absoluteDir()) {
                browser->view->clearSelection();
                browser->selection = destination;
                browser->reload();
            }
        });
    job->setFuture(QtConcurrent::run([paths, destination, unpack] {
        return unpack ? Files::unpackZip(paths.first(), destination) : Files::createZip(paths, destination);
    }));
}

void Browser::extract() {
    const auto items = selected();
    if (!location.archive || items.size() != 1 || items.first().directory)
        return;
    const auto entry = items.first();
    const QString destination = QFileDialog::getSaveFileName(this, "Извлечь файл", QDir(folder()).filePath(entry.name));
    if (destination.isEmpty())
        return;
    const auto place = location;
    auto *job = new QFutureWatcher<QString>(window);
    connect(job, &QFutureWatcher<QString>::finished, window, [owner = window, job] {
        const auto error = job->result();
        job->deleteLater();
        owner->status(error.isEmpty() ? "Файл извлечён." : error);
    });
    job->setFuture(QtConcurrent::run([place, entry, destination] { return Files::extract(place, entry, destination); }));
}

void Browser::showTerminal(const QString &path) {
    const auto error = Files::terminal(path);
    if (!error.isEmpty())
        window->status(error);
}

void Browser::shortcuts() {
    auto bind = [](QWidget *owner, const QKeySequence &keys, const std::function<void()> &handler) {
        auto *shortcut = new QShortcut(keys, owner);
        shortcut->setContext(Qt::WidgetWithChildrenShortcut);
        QObject::connect(shortcut, &QShortcut::activated, owner, handler);
    };
    bind(this, QKeySequence("Alt+Left"), [this] { visitHistory(-1); });
    bind(this, QKeySequence("Alt+Right"), [this] { visitHistory(1); });
    bind(this, QKeySequence("Alt+Up"), [this] { up(); });
    bind(this, QKeySequence("F5"), [this] { reload(); });
    bind(this, QKeySequence("Ctrl+L"), [this] { address->setFocus(); address->selectAll(); });
    bind(this, QKeySequence::Find, [this] { query->setFocus(); query->selectAll(); });
    bind(this, QKeySequence("Ctrl+Shift+F"), [this] { deep->setChecked(true); query->setFocus(); });
    bind(this, QKeySequence("Alt+F"), [this] { sidePanel(panel == 2 ? 0 : 2); });
    bind(this, QKeySequence("Alt+P"), [this] { sidePanel(panel == 1 ? 0 : 1); });
    bind(this, QKeySequence("Alt+Return"), [this] { properties(); });
    bind(this, QKeySequence("Ctrl+N"), [this] { create(false); });
    bind(this, QKeySequence("Ctrl+Shift+N"), [this] { create(true); });
    bind(this, QKeySequence("Ctrl+Alt+T"), [this] { showTerminal(folder()); });
    bind(this, QKeySequence("Ctrl+Alt+K"), [this] { window->openCodex(folder()); });
    bind(query, QKeySequence("Esc"), [this] { query->clear(); view->setFocus(); });
    const auto open = [this] { openEntry(); };
    bind(view, QKeySequence("Return"), open);
    bind(view, QKeySequence("Enter"), open);
    bind(view, QKeySequence::Copy, [this] { clipboard(false); });
    bind(view, QKeySequence::Cut, [this] { clipboard(true); });
    bind(view, QKeySequence::Paste, [this] { paste(); });
    bind(view, QKeySequence("Ctrl+Shift+C"), [this] { copyPaths(); });
    bind(view, QKeySequence("F2"), [this] { rename(); });
    bind(view, QKeySequence("Delete"), [this] { trash(); });
}
