#pragma once
#include <QString>

namespace MailCredentials {
QString target(const QString &profile, const QString &login, const QString &imap, quint16 port,
               const QString &smtp, quint16 smtpPort);
bool save(const QString &target, const QString &user, const QString &password);
QString load(const QString &target);
bool forget(const QString &target);
}
