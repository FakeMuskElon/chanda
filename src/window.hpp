#pragma once

#include <QHash>
#include <QJsonObject>
#include <QMainWindow>
#include <QPointer>
#include <QSettings>
#include <QStringList>

class QCloseEvent;
class QListWidget;
class QSplitter;
class QTabWidget;
class QToolButton;
class Browser;
class Codex;
class AssistantDialog;
class PerformanceWidget;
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

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    Browser *addBrowser(const QString &path, const QJsonObject &state = {});
    void addCodex(const QString &path, const QJsonObject &state = {});
    TextEditor *addEditor(const QString &path, bool restoring, Browser *origin = nullptr);
    void updateFavorites();
    void closeTab(int index);
    void openSettings();
#ifdef CHANDA_WEB_BROWSER
    void setWebEnabled(bool enabled);
    void openWeb();
#endif
    void showCodexHistory();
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
    Codex *historyClient = nullptr;
    AssistantDialog *assistant = nullptr;
    PerformanceWidget *performanceWidget = nullptr;
#ifdef CHANDA_WEB_BROWSER
    WebRuntime *webRuntime = nullptr;
    QToolButton *webButton = nullptr;
    QPointer<QWidget> webTab;
#endif
    QListWidget *favorites = nullptr;
    QHash<TextEditor *, QPointer<Browser>> editorOrigins;
    QStringList favoritePaths;
    QString themeId;
    QByteArray visibleSplitterState;
};
