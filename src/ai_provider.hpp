#pragma once
#include <QJsonObject>
#include <QList>
#include <QNetworkRequest>

struct AiProvider {
    enum Protocol { Responses, Messages, Completions };
    QString name, defaultModel, environment;
    QUrl endpoint;
    Protocol protocol;

    QNetworkRequest request(const QString &key) const;
    QJsonObject body(const QString &model, const QString &task) const;
    QString answer(const QJsonObject &response) const;
    QString key() const;
    bool setKey(const QString &key) const;
    static const QList<AiProvider> &all();
};
