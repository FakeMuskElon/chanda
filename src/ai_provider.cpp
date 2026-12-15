#include "ai_provider.hpp"
#include <QJsonArray>
#ifdef Q_OS_WIN
#include <windows.h>
#include <wincred.h>
#else
#include <QHash>
static QHash<QString, QString> sessionKeys;
#endif

const QList<AiProvider> &AiProvider::all() {
    static const QList<AiProvider> providers{
        {"OpenAI", "gpt-6.3-astra", "OPENAI_API_KEY", QUrl("https://api.openai.com/v1/responses"), Responses},
        {"Claude", "claude-sonnet-5-5", "ANTHROPIC_API_KEY", QUrl("https://api.anthropic.com/v1/messages"), Messages},
        {"Gemini", "gemini-4-hydrogen", "GEMINI_API_KEY", QUrl("https://generativelanguage.googleapis.com/v1beta/openai/chat/completions"), Completions},
        {"DeepSeek", "deepseek-flash", "DEEPSEEK_API_KEY", QUrl("https://api.deepseek.com/chat/completions"), Completions},
        {"Kimi", "kimi-k3.1-pro", "MOONSHOT_API_KEY", QUrl("https://api.moonshot.ai/v1/chat/completions"), Completions}
    };
    return providers;
}

QNetworkRequest AiProvider::request(const QString &key) const {
    QNetworkRequest req(endpoint);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    req.setTransferTimeout(180000);
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    if (protocol == Messages) {
        req.setRawHeader("x-api-key", key.toUtf8());
        req.setRawHeader("anthropic-version", "2023-06-01");
    } else {
        req.setRawHeader("Authorization", "Bearer " + key.toUtf8());
    }
    return req;
}

QJsonObject AiProvider::body(const QString &model, const QString &task) const {
    QJsonObject body{{"model", model}};
    if (protocol == Responses) {
        body["input"] = task;
        body["store"] = false;
    } else {
        body["messages"] = QJsonArray{QJsonObject{{"role", "user"}, {"content", task}}};
        if (protocol == Messages)
            body["max_tokens"] = 8192;
    }
    return body;
}

QString AiProvider::answer(const QJsonObject &response) const {
    if (protocol == Completions)
        return response["choices"].toArray().at(0).toObject()["message"].toObject()["content"].toString();
    QStringList lines;
    const auto collect = [&](const QJsonArray &parts, const QString &type) {
        for (const auto part : parts) {
            const auto block = part.toObject();
            if (block["type"] == type)
                lines.append(block["text"].toString());
            else if (block["type"] == "refusal")
                lines.append(block["refusal"].toString());
        }
    };
    if (protocol == Messages)
        collect(response["content"].toArray(), "text");
    else
        for (const auto item : response["output"].toArray()) {
            const auto msg = item.toObject();
            if (msg["type"] == "message")
                collect(msg["content"].toArray(), "output_text");
        }
    return lines.join('\n');
}

QString AiProvider::key() const {
#ifdef Q_OS_WIN
    PCREDENTIALW credential = nullptr;
    const auto target = ("Chanda/AI/" + name).toStdWString();
    if (CredReadW(target.c_str(), CRED_TYPE_GENERIC, 0, &credential)) {
        const auto value = QString::fromUtf8(reinterpret_cast<const char *>(credential->CredentialBlob),
                                             credential->CredentialBlobSize);
        CredFree(credential);
        if (!value.isEmpty())
            return value;
    }
#else
    if (sessionKeys.contains(name))
        return sessionKeys.value(name);
#endif
    return qEnvironmentVariable(environment.toLatin1().constData()).trimmed();
}

bool AiProvider::setKey(const QString &key) const {
#ifdef Q_OS_WIN
    auto target = ("Chanda/AI/" + name).toStdWString();
    if (key.isEmpty())
        return CredDeleteW(target.c_str(), CRED_TYPE_GENERIC, 0) || GetLastError() == ERROR_NOT_FOUND;
    auto bytes = key.toUtf8();
    if (bytes.size() > CRED_MAX_CREDENTIAL_BLOB_SIZE)
        return false;
    CREDENTIALW credential{};
    credential.Type = CRED_TYPE_GENERIC;
    credential.TargetName = target.data();
    credential.CredentialBlob = reinterpret_cast<LPBYTE>(bytes.data());
    credential.CredentialBlobSize = DWORD(bytes.size());
    credential.Persist = CRED_PERSIST_LOCAL_MACHINE;
    return CredWriteW(&credential, 0);
#else
    if (key.isEmpty())
        sessionKeys.remove(name);
    else
        sessionKeys.insert(name, key);
    return true;
#endif
}
