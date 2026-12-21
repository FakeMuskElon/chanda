#pragma once

#include "files.hpp"
#include <QHash>
#include <QIcon>
#include <QJsonObject>
#include <QWidget>

class QCheckBox;
class QFileSystemWatcher;
class QLabel;
class QLineEdit;
class QSplitter;
class QTimer;
class QToolBar;
class QToolButton;
class EditorSurface;
class BrowserView;
class EntryModel;
class EntrySort;
class Window;

class Browser final : public QWidget {
    Q_OBJECT
public:
    Browser(Window *window, const QString &path, const QJsonObject &state = {}, const QString &initialSelection = {});
    ~Browser() override;
    QString folder() const;
    QString title() const;
    QJsonObject state() const;
    void go(const QString &path);
    void rebuildToolbar();
    void updateToolbarIcons();

signals:
    void titleChanged(const QString &title);

private:
    void navigate(const Files::Location &next, QString select = {}, bool reset = true);
    void visitHistory(int offset);
    void up();
    void reload();
    void applyListing();
    void filterChanged();
    void updatePreview();
    QList<Files::Entry> selected() const;
    Files::Filter filter() const;
    void setFilter(const Files::Filter &filter);
    void sidePanel(int mode);
    void openEntry();
    void openExternal(const Files::Entry &entry);
    void contextMenu(const QPoint &point);
    void create(bool directory);
    void rename();
    void trash();
    void properties();
    void followLink();
    void clipboard(bool move);
    void copyPaths();
    void paste();
    void transfer(const QStringList &paths, const QString &target, bool move, bool localClipboard = false);
    void extract();
    void createZip(const QList<Files::Entry> &items);
    void runZip(const QStringList &paths, const QString &destination, bool unpack);
    void showTerminal(const QString &path);
    void shortcuts();

    Window *window;
    QList<Files::Location> history;
    int position = -1;
    Files::Location location;
    Files::Cancel cancel;
    Files::Listing listing;
    quint64 previewId = 0;
    QString selection;
    QStringList restoreSelection;
    int scrollPosition = -1;
    QLineEdit *address = nullptr, *query = nullptr;
    QLineEdit *dateFrom = nullptr, *dateTo = nullptr, *minSize = nullptr, *maxSize = nullptr;
    QCheckBox *deep = nullptr;
    QToolButton *back = nullptr, *forward = nullptr;
    bool hidden = false, busy = false, restoring = false;
    int panel = 1;
    QToolBar *toolbar = nullptr;
    BrowserView *view = nullptr;
    EntryModel *model = nullptr;
    EntrySort *sort = nullptr;
    QFileSystemWatcher *watcher = nullptr;
    QTimer *delay = nullptr, *previewDelay = nullptr;
    QSplitter *split = nullptr;
    QLabel *caption = nullptr, *summary = nullptr, *image = nullptr, *details = nullptr;
    EditorSurface *previewText = nullptr;
    QWidget *previewPane = nullptr, *filterPane = nullptr;
    QHash<QString, QCheckBox *> types;
};
