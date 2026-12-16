#include "mail_credentials.hpp"
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#ifdef Q_OS_WIN
#include <windows.h>
#include <wincred.h>
#endif

QString MailCredentials::target(const QString &profile, const QString &login, const QString &imap, quint16 port,
                                const QString &smtp, quint16 smtpPort) {
    // Changing either server must never redirect a previously saved password.
    const QJsonArray fields{profile, login, imap.toLower(), port, smtp.toLower(), smtpPort};
    auto data = QJsonDocument(fields).toJson(QJsonDocument::Compact);
    return "Chanda/Mail/" + QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

bool MailCredentials::save(const QString &target, const QString &user, const QString &password) {
#ifdef Q_OS_WIN
    auto name = target.toStdWString();
    auto login = user.toStdWString();
    auto bytes = password.toUtf8();
    if (bytes.isEmpty() || bytes.size() > CRED_MAX_CREDENTIAL_BLOB_SIZE)
        return false;
    CREDENTIALW item{};
    item.Type = CRED_TYPE_GENERIC;
    item.TargetName = name.data();
    item.UserName = login.data();
    item.Persist = CRED_PERSIST_LOCAL_MACHINE;
    item.CredentialBlob = reinterpret_cast<LPBYTE>(bytes.data());
    item.CredentialBlobSize = DWORD(bytes.size());
    const bool saved = CredWriteW(&item, 0);
    SecureZeroMemory(bytes.data(), bytes.size());
    return saved;
#else
    Q_UNUSED(target)
    Q_UNUSED(user)
    Q_UNUSED(password)
    return false;
#endif
}

QString MailCredentials::load(const QString &target) {
#ifdef Q_OS_WIN
    PCREDENTIALW item = nullptr;
    if (CredReadW(target.toStdWString().c_str(), CRED_TYPE_GENERIC, 0, &item)) {
        const auto password = QString::fromUtf8(reinterpret_cast<const char *>(item->CredentialBlob),
                                                item->CredentialBlobSize);
        SecureZeroMemory(item->CredentialBlob, item->CredentialBlobSize);
        CredFree(item);
        return password;
    }
#else
    Q_UNUSED(target)
#endif
    return {};
}

bool MailCredentials::forget(const QString &target) {
#ifdef Q_OS_WIN
    return CredDeleteW(target.toStdWString().c_str(), CRED_TYPE_GENERIC, 0) || GetLastError() == ERROR_NOT_FOUND;
#else
    Q_UNUSED(target)
    return false;
#endif
}
