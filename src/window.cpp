#include "window.hpp"
#include "appearance.hpp"
#include "assistant.hpp"
#include "browser.hpp"
#include "codex.hpp"
#include "editor.hpp"
#include "files.hpp"
#include "performance_widget.hpp"
#include "portable.hpp"
#ifdef CHANDA_WEB_BROWSER
#include "web_runtime.hpp"
#endif

#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QStandardPaths>
#include <functional>
#include <QListWidget>
#include <QPushButton>
#include <QShortcut>
#include <QSplitter>
#include <QStatusBar>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>

void importLegacySettings(QSettings &settings, const QDir &folder, const QStringList &defaults);

namespace {
const QStringList defaultToolbar{"Новый файл", "Новая папка", "Копировать", "Вырезать", "Вставить",
                                 "Фильтры", "Просмотр", "Свойства", "Командная строка", "Кодекс"};
const QStringList allToolbar = defaultToolbar + QStringList{"Переименовать", "Удалить", "Копировать путь"};
constexpr int pathRole = Qt::UserRole;

QString tabLabel(QString title) {
    return title.replace("&", "&&");
}

class NavigationRail final : public QWidget {
public:
    using QWidget::QWidget;

protected:
    void paintEvent(QPaintEvent *event) override {
        QWidget::paintEvent(event);
        if (!property("matrixRain").toBool())
            return;
        QPainter painter(this);
        painter.setClipRect(rect().adjusted(width() / 4, 45, -2, -46));
        const int pitch = 14;
        for (int x = width() - 13, column = 0; x > width() / 4; x -= pitch, ++column) {
            for (int y = 52 + column * 23, row = 0; y < height() - 44; y += 11, ++row) {
                const int brightness = (row + column * 7) % 17;
                if (brightness < 4)
                    continue;
                painter.setPen(QColor(48, 208, 103, 8 + brightness * 2));
                const auto mark = (row + column * 5) % 3;
                painter.drawLine(x, y, x + (mark == 0 ? 2 : 5), y);
                if (mark != 1)
                    painter.drawLine(x, y + 1, x, y + 5);
            }
        }
    }
};

void addLocation(QListWidget *list, const QString &name, const QString &path, QStyle::StandardPixmap icon) {
    auto *item = new QListWidgetItem(list->style()->standardIcon(icon), name, list);
    item->setData(pathRole, path);
    item->setToolTip(QDir::toNativeSeparators(path));
}

QLabel *heading(const QString &text, QWidget *owner) {
    auto *label = new QLabel(text, owner);
    label->setObjectName("sidebarHeading");
    return label;
}
} // namespace

Window::Window(const QString &initial)
    : settings(QSettings::IniFormat, QSettings::UserScope, "Listva", "Listva C++") {
#ifdef Q_OS_WIN
    if (Portable::dataDirectory().isEmpty()) {
        const auto data = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
        importLegacySettings(settings, QDir(QDir(data).filePath("Listva")), defaultToolbar);
    }
#endif
    const auto defaultTheme = settings.value("dark", true).toBool() ? "dark" : "light";
    themeId = Appearance::theme(settings.value("theme", defaultTheme).toString()).id;
    favoritePaths = settings.value("favorites").toStringList();
    resize(1240, 770);
    setMinimumSize(780, 500);
    setWindowTitle("чанда");
    auto *root = new QWidget(this);
    auto *frame = new QVBoxLayout(root);
    frame->setContentsMargins(11, 9, 11, 4);
    layout = new QSplitter(Qt::Horizontal, root);
    layout->setChildrenCollapsible(false);
    frame->addWidget(layout);
    setCentralWidget(root);

    auto *side = new NavigationRail(layout);
    side->setObjectName("navigation");
    side->setMinimumWidth(146);
    auto *stack = new QVBoxLayout(side);
    stack->setContentsMargins(5, 2, 9, 4);
    stack->setSpacing(6);
    auto *brand = new QHBoxLayout;
    auto *logo = new QLabel(side);
    logo->setPixmap(windowIcon().pixmap(26, 26));
    auto *name = new QLabel("чанда", side);
    name->setObjectName("brand");
    brand->addWidget(logo);
    brand->addWidget(name, 1);
    stack->addLayout(brand);
    stack->addSpacing(8);

    auto *places = new QListWidget(side);
    auto *drives = new QListWidget(side);
    favorites = new QListWidget(side);
    for (auto *list : {places, drives, favorites}) {
        list->setFrameShape(QFrame::NoFrame);
        list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        list->setSelectionMode(QAbstractItemView::NoSelection);
        connect(list, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
            const QString path = item->data(pathRole).toString();
            if (auto *browser = qobject_cast<Browser *>(tabs->currentWidget()))
                browser->go(path);
            else
                addBrowser(path);
        });
    }
    const QList<QPair<QString, QStandardPaths::StandardLocation>> quick{
        {"Домашняя папка", QStandardPaths::HomeLocation}, {"Рабочий стол", QStandardPaths::DesktopLocation},
        {"Загрузки", QStandardPaths::DownloadLocation}, {"Документы", QStandardPaths::DocumentsLocation}};
    for (const auto &[label, location] : quick) {
        const auto path = QStandardPaths::writableLocation(location);
        if (QFileInfo(path).isDir())
            addLocation(places, label, path, QStyle::SP_DirIcon);
    }
    places->setFixedHeight(qMax(28, places->count() * 29));
    favorites->setMinimumHeight(28);
    drives->setMinimumHeight(28);
    for (const auto &drive : QDir::drives())
        addLocation(drives, QDir::toNativeSeparators(drive.absoluteFilePath()), drive.absoluteFilePath(), QStyle::SP_DriveHDIcon);
    drives->setMaximumHeight(qBound(30, drives->count() * 30, 130));
    stack->addWidget(heading("Быстрый доступ", side));
    stack->addWidget(places);
    codexHistoryButton = new QToolButton(side);
    codexHistoryButton->setObjectName("quickCodex");
    codexHistoryButton->setText("Codex");
    codexHistoryButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    codexHistoryButton->setToolTip("Открыть историю чатов Codex");
    stack->addWidget(codexHistoryButton, 0, Qt::AlignLeft);
    connect(codexHistoryButton, &QToolButton::clicked, this, &Window::showCodexHistory);
#ifdef CHANDA_WEB_BROWSER
    webRuntime = new WebRuntime(this);
    webButton = new QToolButton(side);
    webButton->setObjectName("quickWeb");
    webButton->setText("Веб");
    webButton->setToolTip("Открыть браузер");
    stack->addWidget(webButton, 0, Qt::AlignLeft);
    const bool webEnabled = settings.value("web/enabled", false).toBool();
    webButton->setVisible(webEnabled);
    connect(webButton, &QToolButton::clicked, this, &Window::openWeb);
#endif
    stack->addSpacing(8);
    stack->addWidget(heading("Избранное", side));
    auto *pinButton = new QToolButton(side);
    pinButton->setText("＋ Текущая папка");
    pinButton->setToolTip("Добавить или убрать текущую папку из избранного");
    stack->addWidget(pinButton, 0, Qt::AlignLeft);
    stack->addWidget(favorites, 2);
    stack->addWidget(heading("Диски", side));
    stack->addWidget(drives, 1);
    performanceWidget = new PerformanceWidget(settings.value("widgets/performancePage", 0).toInt(), side);
    stack->addWidget(performanceWidget);
    performanceWidget->setVisible(settings.value("widgets/performance", false).toBool());
    connect(performanceWidget, &PerformanceWidget::pageChanged, this, [this](int page) {
        settings.setValue("widgets/performancePage", page);
    });
    auto *settingsButton = new QToolButton(side);
    settingsButton->setObjectName("settingsButton");
    settingsButton->setText("Настройки");
    auto *help = new QToolButton(side);
    help->setObjectName("helpButton");
    help->setText("?");
    help->setAccessibleName("Помощь");
    help->setToolTip("Открыть помощника чанды");
    auto *bottom = new QHBoxLayout;
    bottom->addWidget(settingsButton);
    bottom->addWidget(help);
    bottom->addStretch();
    stack->addLayout(bottom);
    connect(settingsButton, &QToolButton::clicked, this, &Window::openSettings);
    connect(help, &QToolButton::clicked, this, &Window::showAssistant);
    connect(pinButton, &QToolButton::clicked, this, [this] {
        if (auto *browser = qobject_cast<Browser *>(tabs->currentWidget()))
            pin(browser->folder());
        else if (auto *codex = qobject_cast<Codex *>(tabs->currentWidget()))
            pin(codex->folder());
        else if (auto *editor = qobject_cast<TextEditor *>(tabs->currentWidget()))
            pin(QFileInfo(editor->path()).absolutePath());
    });
    favorites->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(favorites, &QListWidget::customContextMenuRequested, this, [this](const QPoint &point) {
        if (auto *item = favorites->itemAt(point)) {
            QMenu menu(this);
            auto *remove = menu.addAction("Убрать из избранного");
            if (menu.exec(favorites->viewport()->mapToGlobal(point)) == remove)
                pin(item->data(pathRole).toString());
        }
    });
    updateFavorites();

    tabs = new QTabWidget(layout);
    tabs->setObjectName("mainTabs");
    tabs->setTabsClosable(true);
    tabs->setMovable(true);
    tabs->setDocumentMode(true);
    navigationToggle = new QToolButton(tabs);
    navigationToggle->setObjectName("navigationToggle");
    navigationToggle->setCheckable(true);
    navigationToggle->setIconSize(QSize(18, 18));
    tabs->setCornerWidget(navigationToggle, Qt::TopLeftCorner);
    connect(navigationToggle, &QToolButton::clicked, this, [this](bool visible) {
        setNavigationVisible(visible);
        settings.setValue("navigationVisible", visible);
    });
    auto *plus = new QToolButton(tabs);
    plus->setText("＋");
    plus->setAccessibleName("Новая вкладка");
    plus->setToolTip("Новая вкладка (Ctrl+T)");
    tabs->setCornerWidget(plus);
    const auto newTab = [this] {
        if (auto *browser = qobject_cast<Browser *>(tabs->currentWidget()))
            addBrowser(browser->folder());
        else if (auto *codex = qobject_cast<Codex *>(tabs->currentWidget()))
            addBrowser(codex->folder());
        else if (auto *editor = qobject_cast<TextEditor *>(tabs->currentWidget()))
            addBrowser(QFileInfo(editor->path()).absolutePath());
        else
            addBrowser(QDir::homePath());
    };
    connect(plus, &QToolButton::clicked, this, newTab);
    connect(tabs, &QTabWidget::tabCloseRequested, this, &Window::closeTab);
    connect(tabs, &QTabWidget::currentChanged, this, [this](int) {
        if (auto *chat = qobject_cast<Codex *>(tabs->currentWidget()))
            chat->activate();
        if (assistant)
            assistant->noticeAction();
    });
    const auto bind = [this](const QString &sequence, const std::function<void()> &handler) {
        connect(new QShortcut(QKeySequence(sequence), this), &QShortcut::activated, this, handler);
    };
    bind("Ctrl+T", newTab);
    bind("Ctrl+W", [this] { closeTab(tabs->currentIndex()); });
    bind("Ctrl+B", [this] { navigationToggle->click(); });

    layout->setStretchFactor(0, 0);
    layout->setStretchFactor(1, 1);
    layout->setSizes({195, 1045});
    applyTheme();
    restore(initial);
    setNavigationVisible(settings.value("navigationVisible", true).toBool());
}

void Window::setNavigationVisible(bool visible) {
    auto *navigation = layout->widget(0);
    if (visible && navigation->isHidden()) {
        navigation->show();
        layout->restoreState(visibleSplitterState);
    } else if (!visible && !navigation->isHidden()) {
        visibleSplitterState = layout->saveState();
        navigation->hide();
    }
    navigationToggle->setChecked(visible);
    const QString label = visible ? "Скрыть панель быстрого доступа" : "Показать панель быстрого доступа";
    navigationToggle->setAccessibleName(label);
    navigationToggle->setToolTip(label + " (Ctrl+B)");
}

void Window::openSettings() {
    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName("appSettings");
    dialog->setWindowTitle("Настройки");
    dialog->setMinimumWidth(310);

    auto *box = new QVBoxLayout(dialog);
    auto *form = new QFormLayout;
    auto *choice = new QComboBox(dialog);
    choice->setObjectName("appearanceTheme");
    for (const auto &theme : Appearance::themes())
        choice->addItem(theme.name, QString::fromLatin1(theme.id));
    choice->setCurrentIndex(choice->findData(themeId));
    form->addRow("Тема оформления", choice);
    box->addLayout(form);

    auto *widgets = new QGroupBox("Виджеты", dialog);
    auto *widgetOptions = new QVBoxLayout(widgets);
    auto *performance = new QCheckBox("Производительность", widgets);
    performance->setObjectName("enablePerformanceWidget");
    performance->setChecked(!performanceWidget->isHidden());
    widgetOptions->addWidget(performance);
    box->addWidget(widgets);
    connect(performance, &QCheckBox::toggled, this, [this](bool enabled) {
        performanceWidget->setVisible(enabled);
        settings.setValue("widgets/performance", enabled);
        settings.sync();
    });

#ifdef CHANDA_WEB_BROWSER
    auto *browserOptions = new QGroupBox("Браузер", dialog);
    auto *browserLayout = new QVBoxLayout(browserOptions);
    auto *web = new QCheckBox("Встроенный браузер", browserOptions);
    web->setObjectName("enableWebBrowser");
    web->setChecked(settings.value("web/enabled", false).toBool());
    browserLayout->addWidget(web);
    auto *browserStatus = new QLabel(browserOptions);
    browserStatus->setObjectName("webInstallStatus");
    browserStatus->setWordWrap(true);
    browserStatus->setTextFormat(Qt::PlainText);
    browserLayout->addWidget(browserStatus);
    auto *retry = new QPushButton("Повторить", browserOptions);
    browserLayout->addWidget(retry, 0, Qt::AlignLeft);
    const auto refreshBrowserStatus = [this, web, browserStatus, retry] {
        const auto text = webRuntime->message();
#ifdef Q_OS_WIN
        browserStatus->setText(web->isChecked() && !text.isEmpty() ? text : QString("При первом включении скачивается Chromium (132 МБ)."));
#else
        browserStatus->setText(web->isChecked() ? text : QString{});
#endif
        browserStatus->setVisible(!browserStatus->text().isEmpty());
        retry->setVisible(web->isChecked() && webRuntime->state() == WebRuntime::State::Failed);
    };
    connect(webRuntime, &WebRuntime::changed, dialog, refreshBrowserStatus);
    connect(web, &QCheckBox::toggled, dialog, [this, refreshBrowserStatus](bool enabled) {
        setWebEnabled(enabled);
        refreshBrowserStatus();
    });
    connect(retry, &QPushButton::clicked, webRuntime, &WebRuntime::start);
    box->addWidget(browserOptions);
    if (web->isChecked() && webRuntime->state() == WebRuntime::State::Missing)
        webRuntime->start();
    refreshBrowserStatus();
#endif

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    buttons->button(QDialogButtonBox::Close)->setText("Закрыть");
    box->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(choice, &QComboBox::currentIndexChanged, this, [this, choice] {
        themeId = choice->currentData().toString();
        settings.setValue("theme", themeId);
        settings.sync();
        applyTheme();
    });
    dialog->open();
}

#ifdef CHANDA_WEB_BROWSER
void Window::setWebEnabled(bool enabled) {
    settings.setValue("web/enabled", enabled);
    settings.sync();
    webButton->setVisible(enabled);
    if (enabled) {
        webRuntime->start();
    } else {
        webRuntime->cancel();
        if (webTab) {
            closeTab(tabs->indexOf(webTab));
            webTab = nullptr;
        }
    }
}

void Window::openWeb() {
    if (webTab) {
        tabs->setCurrentWidget(webTab);
        return;
    }
    webRuntime->start();
    if (auto *page = webRuntime->createPage(tabs)) {
        webTab = page;
        tabs->setCurrentIndex(tabs->addTab(page, "Веб"));
        page->setFocus();
    } else {
        status(webRuntime->message());
    }
}
#endif

void Window::applyTheme() {
    Appearance::apply(Appearance::theme(themeId));
    auto *navigation = layout->widget(0);
    navigation->setProperty("matrixRain", themeId == "matrix");
    navigation->update();
    navigationToggle->setIcon(Appearance::icon(Appearance::Icon::Sidebar));
    codexHistoryButton->setIcon(Appearance::icon(Appearance::Icon::Codex));
    for (int i = 0; i < tabs->count(); ++i)
        if (auto *browser = qobject_cast<Browser *>(tabs->widget(i)))
            browser->updateToolbarIcons();
}

QStringList Window::toolbar() const {
    return settings.value("toolbar", defaultToolbar).toStringList();
}

void Window::configureToolbar() {
    QDialog dialog(this);
    dialog.setWindowTitle("Настройка панели действий");
    dialog.resize(360, 390);
    auto *box = new QVBoxLayout(&dialog);
    auto *list = new QListWidget(&dialog);
    const auto selected = toolbar();
    QStringList order = settings.value("toolbarOrder", selected).toStringList();
    for (const auto &name : allToolbar)
        if (!order.contains(name))
            order.append(name);
    for (const auto &name : order) {
        auto *item = new QListWidgetItem(name, list);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(selected.contains(name) ? Qt::Checked : Qt::Unchecked);
    }
    box->addWidget(list, 1);
    auto *buttons = new QHBoxLayout;
    for (const auto &[shift, caption] : QList<QPair<int, QString>>{{-1, "Выше"}, {1, "Ниже"}}) {
        auto *button = new QPushButton(caption, &dialog);
        buttons->addWidget(button);
        connect(button, &QPushButton::clicked, &dialog, [list, shift] {
            const auto row = list->currentRow();
            if (row < 0 || row + shift < 0 || row + shift >= list->count())
                return;
            list->insertItem(row + shift, list->takeItem(row));
            list->setCurrentRow(row + shift);
        });
    }
    box->addLayout(buttons);
    auto *accept = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    box->addWidget(accept);
    connect(accept, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(accept, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted)
        return;
    QStringList chosen;
    order.clear();
    for (int i = 0; i < list->count(); ++i) {
        const auto *item = list->item(i);
        order.append(item->text());
        if (item->checkState() == Qt::Checked)
            chosen.append(item->text());
    }
    settings.setValue("toolbar", chosen);
    settings.setValue("toolbarOrder", order);
    for (int i = 0; i < tabs->count(); ++i)
        if (auto *browser = qobject_cast<Browser *>(tabs->widget(i)))
            browser->rebuildToolbar();
}

void Window::status(const QString &message) {
    statusBar()->showMessage(message.section('\n', 0, 0), 8000);
    statusBar()->setToolTip(message);
}

void Window::pin(const QString &path) {
    if (!favoritePaths.removeAll(path))
        favoritePaths.append(path);
    settings.setValue("favorites", favoritePaths);
    updateFavorites();
}

void Window::updateFavorites() {
    favorites->clear();
    for (const auto &path : favoritePaths) {
        const auto name = QFileInfo(path).fileName();
        addLocation(favorites, name.isEmpty() ? path : name, path, QStyle::SP_DirIcon);
    }
}

Browser *Window::addBrowser(const QString &path, const QJsonObject &state) {
    auto *browser = new Browser(this, path, state);
    connect(browser, &Browser::titleChanged, this,
        [this, browser](const QString &title) {
            tabs->setTabText(tabs->indexOf(browser), title);
            if (assistant && tabs->currentWidget() == browser)
                assistant->noticeAction();
        });
    tabs->setCurrentIndex(tabs->addTab(browser, browser->title()));
    return browser;
}

void Window::addCodex(const QString &path, const QJsonObject &state) {
    auto *codex = new Codex(path, state, tabs);
    connect(codex, &Codex::titleChanged, this,
        [this, codex](const QString &title) { tabs->setTabText(tabs->indexOf(codex), tabLabel(title)); });
    connect(codex, &Codex::conversationRenamed, this, &Window::syncChatName);
    connect(codex, &Codex::openConversation, this, [this](const QString &path, const QString &thread) {
        if (thread.isEmpty())
            addCodex(path);
        else
            openCodex(path, thread);
    });
    const auto base = QFileInfo(path).fileName();
    const auto name = state["name"].toString();
    tabs->setCurrentIndex(tabs->addTab(codex, tabLabel("Кодекс · " +
        (name.isEmpty() ? (base.isEmpty() ? path : base) : name.left(56)))));
}

void Window::openCodex(const QString &path, const QString &thread) {
    const auto folder = QDir::cleanPath(QDir::fromNativeSeparators(path));
    if (AssistantDialog::ownsThread(folder, thread)) {
        showAssistant();
        return;
    }
    if (thread.isEmpty() && !QFileInfo(folder).isDir()) {
        status("Рабочая папка Codex недоступна.");
        return;
    }
    for (int i = 0; i < tabs->count(); ++i) {
        auto *chat = qobject_cast<Codex *>(tabs->widget(i));
        if (chat && (thread.isEmpty() ? QDir(chat->folder()) == QDir(folder) : chat->threadId() == thread)) {
            tabs->setCurrentIndex(i);
            if (thread.isEmpty())
                chat->showHistory();
            return;
        }
    }
    if (auto *chat = qobject_cast<Codex *>(tabs->currentWidget()); chat && QDir(chat->folder()) == QDir(folder) &&
            chat->loadConversation(thread))
        return;
    addCodex(folder, {{"thread", thread}});
    if (thread.isEmpty())
        qobject_cast<Codex *>(tabs->currentWidget())->showHistory();
    else if (!QFileInfo(folder).isDir())
        status("Рабочая папка недоступна. Этот чат открыт для чтения.");
}

void Window::showCodexHistory() {
    if (!historyClient) {
        historyClient = new Codex(QDir::homePath(), {}, this, Codex::Mode::History);
        historyClient->hide();
        connect(historyClient, &Codex::conversationRenamed, this, &Window::syncChatName);
        connect(historyClient, &Codex::openConversation, this, [this](const QString &path, const QString &thread) {
            if (!thread.isEmpty()) {
                openCodex(path, thread);
                return;
            }
            if (const auto *browser = qobject_cast<Browser *>(tabs->currentWidget()))
                addCodex(QFileInfo(browser->folder()).isDir() ? browser->folder() : QDir::homePath());
            else if (const auto *codex = qobject_cast<Codex *>(tabs->currentWidget());
                     codex && QFileInfo(codex->folder()).isDir())
                addCodex(codex->folder());
            else
                addCodex(path);
        });
    }
    historyClient->showHistory(true);
}

void Window::showAssistant() {
    if (!assistant) {
        auto *dialog = new AssistantDialog(AssistantDialog::workspace(), this);
        if (!dialog->error().isEmpty()) {
            status(dialog->error());
            delete dialog;
            return;
        }
        assistant = dialog;
    }
    assistant->showChat();
}

void Window::syncChatName(const QString &id, const QString &name) {
    for (int i = 0; i < tabs->count(); ++i)
        if (auto *chat = qobject_cast<Codex *>(tabs->widget(i)))
            chat->applyConversationName(id, name);
}

void Window::openTextFile(const QString &path, Browser *origin) {
    addEditor(path, false, origin ? origin : qobject_cast<Browser *>(tabs->currentWidget()));
}

TextEditor *Window::addEditor(const QString &path, bool restoring, Browser *origin) {
    const auto canonical = QFileInfo(path).canonicalFilePath();
    const auto filePath = canonical.isEmpty() ? QFileInfo(path).absoluteFilePath() : canonical;
    for (int i = 0; i < tabs->count(); ++i) {
        auto *editor = qobject_cast<TextEditor *>(tabs->widget(i));
        if (editor && editor->path() == filePath) {
            if (!restoring) {
                if (origin)
                    editorOrigins.insert(editor, origin);
                tabs->setCurrentIndex(i);
                editor->focusText();
            }
            return editor;
        }
    }

    auto *editor = new TextEditor(filePath, tabs);
    const auto error = editor->load();
    if (!error.isEmpty()) {
        delete editor;
        if (!restoring)
            status(QString("Не удалось открыть «%1». %2").arg(QFileInfo(path).fileName(), error));
        return nullptr;
    }
    connect(editor, &TextEditor::titleChanged, this, [this, editor](const QString &title) {
        tabs->setTabText(tabs->indexOf(editor), tabLabel(title));
    });
    connect(editor, &TextEditor::saved, this, [this](const QString &savedPath) {
        status("Файл сохранён: " + QDir::toNativeSeparators(savedPath));
    });
    const int index = tabs->addTab(editor, tabLabel(editor->title()));
    tabs->setTabToolTip(index, QDir::toNativeSeparators(filePath));
    if (origin)
        editorOrigins.insert(editor, origin);
    if (!restoring) {
        tabs->setCurrentIndex(index);
        editor->focusText();
    }
    return editor;
}

void Window::closeTab(int index) {
    auto *page = tabs->widget(index);
    if (!page)
        return;
    auto *active = tabs->currentWidget();
    auto *editor = qobject_cast<TextEditor *>(page);
    if (editor && editor->modified()) {
        tabs->setCurrentWidget(editor);
        if (!editor->confirmClose())
            return;
    }
    if (editor) {
        const auto origin = editorOrigins.take(editor);
        auto *next = active == page ? origin.data() : active;
        if (next && tabs->indexOf(next) >= 0)
            tabs->setCurrentWidget(next);
    }
#ifdef CHANDA_WEB_BROWSER
    if (page == webTab)
        webTab = nullptr;
#endif
    tabs->removeTab(tabs->indexOf(page));
    page->deleteLater();
    if (!tabs->count())
        addBrowser(QDir::homePath());
}

void Window::save() {
    settings.setValue("geometry", saveGeometry());
    settings.setValue("splitter", navigationToggle->isChecked() ? layout->saveState() : visibleSplitterState);
    QList<QWidget *> savedTabs;
    int active = 0;
    for (int i = 0; i < tabs->count(); ++i) {
        auto *widget = tabs->widget(i);
        if (qobject_cast<Browser *>(widget) || qobject_cast<Codex *>(widget) || qobject_cast<TextEditor *>(widget)) {
            if (i <= tabs->currentIndex())
                active = int(savedTabs.size());
            savedTabs.append(widget);
        }
    }
    settings.setValue("activeTab", active);
    QJsonArray state;
    for (auto *widget : savedTabs) {
        if (auto *browser = qobject_cast<Browser *>(widget))
            state.append(browser->state());
        else if (auto *chat = qobject_cast<Codex *>(widget))
            state.append(chat->state());
        else if (auto *editor = qobject_cast<TextEditor *>(widget)) {
            QJsonObject page{{"kind", "editor"}, {"path", editor->path()}};
            const auto origin = editorOrigins.value(editor);
            if (const int index = int(savedTabs.indexOf(origin.data())); index >= 0)
                page["origin"] = index;
            state.append(page);
        }
    }
    settings.setValue("tabs", QJsonDocument(state).toJson(QJsonDocument::Compact));
    settings.sync();
}

void Window::restore(const QString &initial) {
    restoreGeometry(settings.value("geometry").toByteArray());
    layout->restoreState(settings.value("splitter").toByteArray());
    const QSignalBlocker pause(tabs);
    const auto state = QJsonDocument::fromJson(settings.value("tabs").toByteArray()).array();
    QList<Browser *> browsers(state.size(), nullptr);
    QList<QPair<TextEditor *, int>> origins;
    const auto savedActive = settings.value("activeTab").toInt();
    int current = 0;
    for (qsizetype i = 0; i < state.size(); ++i) {
        const auto page = state.at(i).toObject();
        const auto kind = page["kind"].toString();
        if (kind == "files")
            browsers[i] = addBrowser({}, page);
        else if (kind == "codex" && !page["folder"].toString().isEmpty() &&
                 (QFileInfo(page["folder"].toString()).isDir() || !page["thread"].toString().isEmpty()))
            addCodex(page["folder"].toString(), page);
        else if (kind == "editor" && QFileInfo(page["path"].toString()).isFile()) {
            if (auto *editor = addEditor(page["path"].toString(), true))
                origins.append({editor, page["origin"].toInt(-1)});
        }
        if (i <= savedActive && tabs->count())
            current = tabs->count() - 1;
    }
    for (const auto &[editor, origin] : origins)
        if (auto *browser = browsers.value(origin))
            editorOrigins.insert(editor, browser);
    if (tabs->count())
        tabs->setCurrentIndex(current);
    if (!initial.isEmpty()) {
        const QFileInfo target(initial);
        if (target.isDir() || (target.isFile() && target.suffix().compare("zip", Qt::CaseInsensitive) == 0)) {
            int existing = -1;
            for (int i = 0; i < tabs->count(); ++i) {
                const auto *browser = qobject_cast<Browser *>(tabs->widget(i));
                if (browser && target.isDir() && browser->folder() == target.absoluteFilePath()) {
                    existing = i;
                    break;
                }
            }
            if (existing < 0)
                addBrowser(target.absoluteFilePath());
            else
                tabs->setCurrentIndex(existing);
        } else if (Files::opensAsText(target.absoluteFilePath())) {
            if (!tabs->count())
                addBrowser(target.absolutePath());
            openTextFile(target.absoluteFilePath());
        } else {
            status("Папка, ZIP или текстовый файл недоступны: " + initial);
        }
    }
    if (!tabs->count())
        addBrowser(QDir::currentPath());
    if (auto *chat = qobject_cast<Codex *>(tabs->currentWidget()))
        chat->activate();
}

void Window::closeEvent(QCloseEvent *event) {
    auto *active = tabs->currentWidget();
    for (int i = 0; i < tabs->count(); ++i) {
        auto *editor = qobject_cast<TextEditor *>(tabs->widget(i));
        if (editor && editor->modified()) {
            tabs->setCurrentWidget(editor);
            if (!editor->confirmClose()) {
                event->ignore();
                return;
            }
        }
    }
    tabs->setCurrentWidget(active);
    if (assistant)
        assistant->dismiss();
    save();
    QMainWindow::closeEvent(event);
}
