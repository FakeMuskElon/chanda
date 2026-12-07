#include "web_plugin.hpp"

#include <QAction>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QObject>
#include <QShortcut>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWebEngineNewWindowRequest>
#include <QWebEnginePage>
#include <QWebEnginePermission>
#include <QWebEngineSettings>
#include <QWebEngineView>

namespace {
bool isWebUrl(const QUrl &url) {
    return url.isValid() && !url.host().isEmpty() && (url.scheme() == "http" || url.scheme() == "https");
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
    QWidget *createPage(const QUrl &initial, QWidget *parent) override {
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
        layout->addLayout(controls);
        auto *status = new QLabel(widget);
        status->setTextFormat(Qt::PlainText);
        status->hide();
        layout->addWidget(status);
        layout->addWidget(view, 1);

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
        connect(view, &QWebEngineView::loadFinished, status, [status, view](bool ok) {
            status->setText("Не удалось загрузить страницу.");
            status->setVisible(!ok && isWebUrl(view->url()));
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
