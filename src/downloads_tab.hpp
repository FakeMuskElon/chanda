#pragma once

#include "web_plugin.hpp"
#include <QHash>

class QSettings;
class QTreeWidget;
class QTreeWidgetItem;
class QPushButton;

class DownloadsTab final : public WebDownloads {
    Q_OBJECT
public:
    DownloadsTab(QSettings &settings, QWidget *parent);
    void openHistory() override { emit openRequested(); }
    quint64 started(const QString &path, std::function<void()> cancel) override;
    void progress(quint64 id, qint64 received, qint64 total) override;
    void finished(quint64 id, bool saved, const QString &error) override;

signals:
    void openRequested();
    void revealRequested(const QString &path);
    void notice(const QString &message);

private:
    QTreeWidgetItem *insert(const QString &path, const QString &state, bool saved);
    void updateActions();
    QSettings &settings;
    QTreeWidget *list;
    QPushButton *reveal, *cancel;
    struct Transfer {
        QTreeWidgetItem *row = nullptr;
        std::function<void()> cancel;
    };
    QHash<quint64, Transfer> active;
    quint64 nextId = 0;
};
