#pragma once

#include <QDateTime>
#include <QJsonObject>

struct MailAttachment {
    QString name;
    QByteArray bytes;
    int number;
};

struct MailMessage {
    static constexpr int maxBytes = 10 * 1024 * 1024;
    QString subject, sender, date, body, to, cc, replyTo, messageId;
    bool unread = false;
    QList<MailAttachment> attachments = {};
    QString attachmentKey = {};
    QDateTime receivedAt = {};
    QString topic() const;
    QString id() const;
    QJsonObject json() const;
    static MailMessage fromJson(const QJsonObject &obj);
    static MailMessage parse(const QByteArray &raw);
};
