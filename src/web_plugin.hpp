#pragma once

#include "codex_source.hpp"
#include <QtPlugin>
#include <functional>

class QWidget;
class QUrl;

class WebPlugin {
public:
    using SourceAction = std::function<void(QWidget *, CodexSource)>;
    virtual ~WebPlugin() = default;
    virtual QWidget *createPage(const QUrl &initial, QWidget *parent, SourceAction openCodex) = 0;
};

#define CHANDA_WEB_PLUGIN_IID "app.chanda.WebPlugin/3.0"
Q_DECLARE_INTERFACE(WebPlugin, CHANDA_WEB_PLUGIN_IID)
