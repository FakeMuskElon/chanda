#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QMap>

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
    bool attachmentSelectionMade = false; // Also distinguishes an explicit empty selection from a saved letter.
    // Display only. Keep the plain body stable for replies, task IDs and search.
    QString inlineText = {};
    QMap<int, QByteArray> inlineImages = {};
    QString topic() const;
    QString id() const;
    QJsonObject json() const;
    static MailMessage fromJson(const QJsonObject &obj);
    static MailMessage parse(const QByteArray &raw);
};
