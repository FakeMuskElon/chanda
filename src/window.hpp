#pragma once

#include "codex_source.hpp"
#include <QHash>
#include <QJsonObject>
#include <QMainWindow>
#include <QPointer>
#include <QSettings>
#include <QStringList>
#include <QUrl>

class QCloseEvent;
class QListWidget;
class QSplitter;
class QTabWidget;
class QToolButton;
class Browser;
class Codex;
class AssistantDialog;
class ExtensionPackage;
class PerformanceWidget;
class MediaPage;
class DownloadsTab;
class TextEditor;
#ifdef CHANDA_WEB_BROWSER
class WebRuntime;
#endif

class Window final : public QMainWindow {
    Q_OBJECT
public:
    explicit Window(const QString &initial);
    QStringList toolbar() const;
    void configureToolbar();
    void status(const QString &message);
    void pin(const QString &path);
    void openCodex(const QString &path, const QString &thread = {});
    void openTextFile(const QString &path, Browser *origin = nullptr);
    bool openWebAddress(const QString &address, Browser *origin);
    bool openMedia(const QString &path, Browser *origin = nullptr);
    bool canPlayMedia(const QString &path) const;
    bool openPdf(const QString &path, Browser *origin = nullptr, int page = 0);

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    Browser *addBrowser(const QString &path, const QJsonObject &state = {}, const QString &selection = {});
    Codex *addCodex(const QString &path, const QJsonObject &state = {}, CodexSource source = {});
    void connectChatLinks(Codex *chat);
    void addFarm(const QString &folder, const QJsonObject &state = {});
    TextEditor *addEditor(const QString &path, bool restoring, Browser *origin = nullptr);
    void updateFavorites();
    void closeTab(int index);
    void openSettings();
    enum class Extension { Web, Player, Codex, Performance, Ssh, Farm };
    static QString extensionId(Extension extension);
    bool extensionEnabled(Extension extension) const;
    bool extensionShown(Extension extension) const;
    void setExtensionEnabled(Extension extension, bool enabled);
    void refreshExtensions();
    void refreshSourceActions();
    void openSourceCodex(QWidget *origin, CodexSource source, const QString &directory);
    bool ensureCodex();
#ifdef CHANDA_WEB_BROWSER
    void openWeb();
    void openWebPage(const QUrl &url, QWidget *source = nullptr);
#endif
    Codex *codexAccountClient();
    void showAssistant();
    void syncChatName(const QString &id, const QString &name);
    void setNavigationVisible(bool visible);
    void applyTheme();
    void save();
    void restore(const QString &initial);

    QSettings settings;
    QSplitter *layout = nullptr;
    QTabWidget *tabs = nullptr;
    QToolButton *navigationToggle = nullptr;
    QToolButton *codexHistoryButton = nullptr;
    QToolButton *codexLimitsButton = nullptr;
    QToolButton *farmButton = nullptr;
    Codex *historyClient = nullptr;
    AssistantDialog *assistant = nullptr;
    PerformanceWidget *performanceWidget = nullptr;
    ExtensionPackage *codexPackage = nullptr;
    ExtensionPackage *mediaPackage = nullptr;
    ExtensionPackage *sshPackage = nullptr;
    QToolButton *sshButton = nullptr;
    QToolButton *mediaButton = nullptr;
#ifdef CHANDA_MEDIA_PLAYER
    MediaPage *mediaPage = nullptr;
    QList<QPair<QString, QPointer<Browser>>> pendingMedia;
#endif
    QHash<QWidget *, QPointer<Browser>> pdfOrigins;
    QHash<QWidget *, QPointer<QWidget>> sourceOrigins;
#ifdef CHANDA_WEB_BROWSER
    WebRuntime *webRuntime = nullptr;
    DownloadsTab *downloads = nullptr;
    QToolButton *webButton = nullptr;
    QHash<QWidget *, QPointer<Browser>> webTabs;
    QList<QPair<QPointer<QWidget>, QUrl>> pendingWeb;
#endif
    QListWidget *favorites = nullptr;
    QHash<TextEditor *, QPointer<Browser>> editorOrigins;
    QStringList favoritePaths;
    QString themeId;
    QByteArray visibleSplitterState;
};
