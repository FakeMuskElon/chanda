#pragma once

#include "codex_source.hpp"
#include <QtPlugin>
#include <QWidget>
#include <functional>

class QUrl;

class WebDownloads : public QWidget {
public:
    using QWidget::QWidget;
    virtual void openHistory() = 0;
    virtual quint64 started(const QString &path, std::function<void()> cancel) = 0;
    virtual void progress(quint64 id, qint64 received, qint64 total) = 0;
    virtual void finished(quint64 id, bool saved, const QString &error) = 0;
};

class WebPlugin {
public:
    using SourceAction = std::function<void(QWidget *, CodexSource)>;
    virtual ~WebPlugin() = default;
    virtual QWidget *createPage(const QUrl &initial, QWidget *parent, WebDownloads *downloads, SourceAction openCodex) = 0;
};

#define CHANDA_WEB_PLUGIN_IID "app.chanda.WebPlugin/4.0"
Q_DECLARE_INTERFACE(WebPlugin, CHANDA_WEB_PLUGIN_IID)
