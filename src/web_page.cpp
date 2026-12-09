#include "web_plugin.hpp"

#include <QAction>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QObject>
#include <QPointer>
#include <QShortcut>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWebEngineDownloadRequest>
#include <QWebEngineLoadingInfo>
#include <QWebEngineNewWindowRequest>
#include <QWebEnginePage>
#include <QWebEnginePermission>
#include <QWebEngineProfile>
#include <QWebEngineScript>
#include <QWebEngineSettings>
#include <QWebEngineView>

namespace {
bool isWebUrl(const QUrl &url) {
    return url.isValid() && !url.host().isEmpty() && (url.scheme() == "http" || url.scheme() == "https");
}

void saveDownload(QWebEngineDownloadRequest *request, QWidget *tab, QVBoxLayout *layout) {
    using Download = QWebEngineDownloadRequest;
    if (request->state() != Download::DownloadRequested)
        return;

    QPointer<QWidget> owner(tab);
    QPointer<Download> pending(request);
    const auto suggested = QDir(request->downloadDirectory()).filePath(QFileInfo(request->downloadFileName()).fileName());
    const auto path = QFileDialog::getSaveFileName(tab, "Сохранить файл", suggested);
    if (!pending)
        return;
    if (path.isEmpty() || !owner) {
        request->cancel();
        return;
    }

    const QFileInfo target(path);
    request->setDownloadDirectory(target.absolutePath());
    request->setDownloadFileName(target.fileName());
    auto *row = new QWidget(tab);
    auto *line = new QHBoxLayout(row);
    line->setContentsMargins(0, 0, 0, 0);
    auto *label = new QLabel(row);
    label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    label->setTextFormat(Qt::PlainText);
    label->setToolTip(QDir::toNativeSeparators(path));
    auto *button = new QToolButton(row);
    button->setText("Отменить");
    line->addWidget(label, 1);
    line->addWidget(button);
    layout->insertWidget(layout->count() - 1, row);
    const auto progress = [request, label, name = target.fileName()] {
        const QLocale locale;
        auto size = locale.formattedDataSize(request->receivedBytes());
        if (request->totalBytes() > 0)
            size += " из " + locale.formattedDataSize(request->totalBytes());
        label->setText(QString("Скачивание «%1» — %2").arg(name, size));
    };
    QObject::connect(request, &Download::receivedBytesChanged, row, progress);
    QObject::connect(request, &Download::totalBytesChanged, row, progress);
    QObject::connect(button, &QToolButton::clicked, request, &Download::cancel);
    QObject::connect(request, &Download::isFinishedChanged, row, [request, label, button, row, path] {
        if (!request->isFinished())
            return;
        switch (request->state()) {
        case Download::DownloadCompleted:
            label->setText("Сохранено в " + QDir::toNativeSeparators(path));
            break;
        case Download::DownloadInterrupted:
            label->setText(QString("Не удалось скачать «%1». %2").arg(request->downloadFileName(), request->interruptReasonString()));
            break;
        default:
            row->deleteLater();
            return;
        }
        button->setText("Закрыть");
        QObject::disconnect(button, nullptr, request, nullptr);
        QObject::connect(button, &QToolButton::clicked, row, &QObject::deleteLater);
    });
    QObject::connect(request, &Download::isFinishedChanged, request, [request] {
        if (request->isFinished())
            request->deleteLater();
    });
    progress();
    request->accept();
}

class Page final : public QWebEnginePage {
public:
    using QWebEnginePage::QWebEnginePage;

protected:
    bool acceptNavigationRequest(const QUrl &url, NavigationType, bool mainFrame) override {
        return !mainFrame || isWebUrl(url) || url == QUrl("about:blank");
    }
};
} // namespace

class ChromiumPlugin final : public QObject, public WebPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID CHANDA_WEB_PLUGIN_IID)
    Q_INTERFACES(WebPlugin)

public:
    QWidget *createPage(const QUrl &initial, QWidget *parent, SourceAction openCodex) override {
        auto *widget = new QWidget(parent);
        widget->setObjectName("webPage");
        auto *layout = new QVBoxLayout(widget);
        layout->setContentsMargins(0, 0, 0, 0);
        auto *controls = new QHBoxLayout;
        auto *view = new QWebEngineView(widget);
        view->setObjectName("webContent");
        auto *page = new Page(view);
        view->setPage(page);
        page->settings()->setAttribute(QWebEngineSettings::LocalContentCanAccessFileUrls, false);
        page->settings()->setAttribute(QWebEngineSettings::JavascriptCanOpenWindows, false);
        page->settings()->setUnknownUrlSchemePolicy(QWebEngineSettings::DisallowUnknownUrlSchemes);
        connect(page, &QWebEnginePage::permissionRequested, widget, [](QWebEnginePermission permission) { permission.deny(); });
        connect(page, &QWebEnginePage::newWindowRequested, widget, [page](QWebEngineNewWindowRequest &request) {
            if (request.isUserInitiated() && isWebUrl(request.requestedUrl()))
                request.openIn(page);
        });

        const auto button = [&](QWebEnginePage::WebAction command, const QString &symbol, const QString &label) {
            auto *action = page->action(command);
            auto *tool = new QToolButton(widget);
            tool->setText(symbol);
            tool->setAccessibleName(label);
            tool->setToolTip(label);
            tool->setEnabled(action->isEnabled());
            connect(action, &QAction::changed, tool, [action, tool] { tool->setEnabled(action->isEnabled()); });
            connect(tool, &QToolButton::clicked, action, &QAction::trigger);
            controls->addWidget(tool);
        };
        button(QWebEnginePage::Back, "←", "Назад");
        button(QWebEnginePage::Forward, "→", "Вперёд");
        button(QWebEnginePage::Reload, "↻", "Обновить");

        auto *address = new QLineEdit(widget);
        address->setObjectName("webAddress");
        address->setPlaceholderText("Адрес сайта");
        address->setAccessibleName("Адрес сайта");
        controls->addWidget(address, 1);
        auto *codex = new QToolButton(widget);
        codex->setObjectName("sourceCodexButton");
        codex->setText("Codex");
        codex->setToolTip("Открыть чат с текущей страницей");
        codex->setEnabled(false);
        codex->hide();
        controls->addWidget(codex);
        layout->addLayout(controls);
        auto *status = new QLabel(widget);
        status->setTextFormat(Qt::PlainText);
        status->hide();
        layout->addWidget(status);
        layout->addWidget(view, 1);
        connect(page->profile(), &QWebEngineProfile::downloadRequested, widget, [page, widget, layout](QWebEngineDownloadRequest *request) {
            if (request->page() == page)
                saveDownload(request, widget, layout);
        });

        connect(address, &QLineEdit::returnPressed, widget, [address, status, view] {
            const auto url = QUrl::fromUserInput(address->text().trimmed());
            if (!isWebUrl(url)) {
                status->setText("Введите адрес сайта HTTP или HTTPS.");
                status->show();
                return;
            }
            address->setText(url.toDisplayString());
            view->load(url);
            view->setFocus();
        });
        connect(view, &QWebEngineView::urlChanged, widget, [address](const QUrl &url) {
            if (!address->hasFocus() || !address->isModified())
                address->setText(isWebUrl(url) ? url.toDisplayString() : QString{});
        });
        connect(view, &QWebEngineView::titleChanged, widget, [widget](const QString &title) {
            widget->setWindowTitle(title.simplified());
        });
        connect(view, &QWebEngineView::loadStarted, status, &QLabel::hide);
        connect(view, &QWebEngineView::loadStarted, codex, [codex] { codex->setEnabled(false); });
        connect(page, &QWebEnginePage::loadingChanged, status, [status, view, codex, loaded = false](const QWebEngineLoadingInfo &info) mutable {
            if (info.status() == QWebEngineLoadingInfo::LoadStartedStatus)
                return;
            bool failed = info.status() == QWebEngineLoadingInfo::LoadFailedStatus;
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
            failed = failed && !info.isDownload();
#endif
            if (failed || info.status() == QWebEngineLoadingInfo::LoadSucceededStatus)
                loaded = !failed;
            status->setText("Не удалось загрузить страницу.");
            status->setVisible(failed && isWebUrl(view->url()));
            codex->setEnabled(loaded && isWebUrl(view->url()));
        });
        connect(codex, &QToolButton::clicked, widget, [view, page, widget, codex, openCodex = std::move(openCodex)] {
            const auto url = view->url();
            if (!isWebUrl(url) || page->isLoading())
                return;
            static const auto script = QStringLiteral(R"js((() => {
                const text = document.body?.innerText?.trim() ?? '';
                const end = %1;
                const limit = /[\uD800-\uDBFF]/.test(text.charAt(end - 1)) ? end - 1 : end;
                return {title: document.title.slice(0, 400), text: text.slice(0, limit), truncated: text.length > end};
            })())js").arg(CodexSource::textLimit);
            codex->setEnabled(false);
            page->runJavaScript(script, QWebEngineScript::ApplicationWorld,
                [view = QPointer(view), widget = QPointer(widget), codex = QPointer(codex), url, openCodex](const QVariant &result) {
                    if (!result.isValid() || !view || !widget || !codex || view->url() != url || view->page()->isLoading())
                        return;
                    codex->setEnabled(true);
                    const auto captured = result.toMap();
                    const auto location = url.toDisplayString(QUrl::RemoveUserInfo | QUrl::RemoveQuery | QUrl::RemoveFragment);
                    const auto title = captured.value("title").toString().simplified();
                    CodexSource source{title.isEmpty() ? url.host() : title, location, {}, captured.value("text").toString(), {}};
                    if (captured.value("truncated").toBool())
                        source.note = "В контекст вошло начало текста страницы.";
                    if (source.text.isEmpty()) {
                        source.image = view->grab().toImage().scaled(1600, 1600, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                        source.note = source.image.isNull() ? "На странице нет доступного текста." :
                            "На странице нет доступного текста. Приложен снимок видимой области.";
                    }
                    openCodex(widget, std::move(source));
                });
        });
        auto *focusAddress = new QShortcut(QKeySequence("Ctrl+L"), widget);
        focusAddress->setContext(Qt::WidgetWithChildrenShortcut);
        connect(focusAddress, &QShortcut::activated, address, [address] {
            address->setFocus();
            address->selectAll();
        });
        widget->setFocusProxy(address);
        if (isWebUrl(initial))
            view->load(initial);
        return widget;
    }
};

#include "web_page.moc"
