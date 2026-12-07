#pragma once

#include <QtPlugin>

class QWidget;

class MediaPlugin {
public:
    virtual ~MediaPlugin() = default;
    virtual QWidget *createPage(const QString &path, QWidget *parent) = 0;
};

#define CHANDA_MEDIA_PLUGIN_IID "app.chanda.MediaPlugin/1.0"
Q_DECLARE_INTERFACE(MediaPlugin, CHANDA_MEDIA_PLUGIN_IID)
