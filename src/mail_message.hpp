#pragma once

#include <QJsonObject>

struct MailMessage {
    static constexpr int maxBytes = 10 * 1024 * 1024;
    QString subject, sender, date, body, to, cc, replyTo, messageId;
    bool unread = false;
    QString topic() const;
    QString id() const;
    QJsonObject json() const;
    static MailMessage fromJson(const QJsonObject &obj);
    static MailMessage parse(const QByteArray &raw);
};
