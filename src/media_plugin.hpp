#pragma once

#include <QtPlugin>
#include <QWidget>

class MediaPage : public QWidget {
public:
    using QWidget::QWidget;
    virtual void enqueue(const QString &path) = 0;
};

class MediaPlugin {
public:
    virtual ~MediaPlugin() = default;
    virtual MediaPage *createPage(QWidget *parent, const QStringList &extensions) = 0;
};

#define CHANDA_MEDIA_PLUGIN_IID "app.chanda.MediaPlugin/2.0"
Q_DECLARE_INTERFACE(MediaPlugin, CHANDA_MEDIA_PLUGIN_IID)
