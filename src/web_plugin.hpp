#pragma once

#include <QtPlugin>

class QWidget;

class WebPlugin {
public:
    virtual ~WebPlugin() = default;
    virtual QWidget *createPage(QWidget *parent) = 0;
};

#define CHANDA_WEB_PLUGIN_IID "app.chanda.WebPlugin/1.0"
Q_DECLARE_INTERFACE(WebPlugin, CHANDA_WEB_PLUGIN_IID)
