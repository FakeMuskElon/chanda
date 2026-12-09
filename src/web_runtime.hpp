#pragma once

#include "web_plugin.hpp"
#include <QObject>
#include <memory>

class QWidget;
class QUrl;

class WebRuntime final : public QObject {
    Q_OBJECT
public:
    explicit WebRuntime(QObject *parent);
    ~WebRuntime() override;

    enum class State { Missing, Installing, Ready, Failed };
    State state() const;
    QString message() const;
    void start();
    void cancel();
    QWidget *createPage(const QUrl &initial, QWidget *parent, WebDownloads *downloads, WebPlugin::SourceAction openCodex);

signals:
    void changed();

private:
    struct Installation;
    const std::unique_ptr<Installation> installation;
};
