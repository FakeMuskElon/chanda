#pragma once

#include "mail_message.hpp"
#include <QDir>

namespace MailTask {
QDir root();
QDir folder(const MailMessage &letter);
QString attachmentName(const MailAttachment &part);
QStringList availableFiles(const QDir &dir);
bool create(const MailMessage &letter, QString &error);
MailMessage read(const QDir &dir);
QJsonObject state(const QDir &dir, QString &error);
bool save(const QDir &dir, const QJsonObject &state, QString &error);
}
