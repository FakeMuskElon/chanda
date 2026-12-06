#pragma once

#include <QMainWindow>
#include <QJsonObject>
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

class Window final : public QMainWindow {
    Q_OBJECT
public:
    explicit Window(const QString &initial);
    QStringList toolbar() const;
    void configureToolbar();
    void status(const QString &message);
    void pin(const QString &path);
    void openCodex(const QString &path, const QString &thread = {});
    void openTextFile(const QString &path);

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    void addBrowser(const QString &path, const QJsonObject &state = {});
    void addCodex(const QString &path, const QJsonObject &state = {});
    void addEditor(const QString &path, bool restoring);
    void updateFavorites();
    void closeTab(int index);
    void openSettings();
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
    QListWidget *favorites = nullptr;
    QStringList favoritePaths;
    QString themeId;
    QByteArray visibleSplitterState;
};
