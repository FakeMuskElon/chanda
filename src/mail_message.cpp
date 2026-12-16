#include "mail_message.hpp"
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QStringConverter>
#include <QTextDocumentFragment>
#include <cctype>

namespace {
QByteArray quotedPrintable(QByteArray data, bool header = false) {
    if (header)
        data.replace('_', ' ');
    QByteArray result;
    result.reserve(data.size());
    for (qsizetype i = 0; i < data.size(); ++i) {
        if (data[i] == '=' && i + 1 < data.size()) {
            if (data[i + 1] == '\n') {
                ++i;
                continue;
            }
            if (i + 2 < data.size() && std::isxdigit(uchar(data[i + 1])) && std::isxdigit(uchar(data[i + 2]))) {
                result += char(data.mid(i + 1, 2).toInt(nullptr, 16));
                i += 2;
                continue;
            }
        }
        result += data[i];
    }
    return result;
}

QString decode(const QByteArray &data, const QByteArray &charset) {
    const auto name = charset.toLower();
    if (name == "windows-1251" || name == "cp1251") {
        static const QString lower = QStringLiteral(
            "ЂЃ‚ѓ„…†‡€‰Љ‹ЊЌЋЏђ‘’“”•–—�™љ›њќћџ"
            "\u00a0ЎўЈ¤Ґ¦§Ё©Є«¬\u00ad®Ї°±Ііґµ¶·ё№є»јЅѕї");
        QString result;
        result.reserve(data.size());
        for (const uchar byte : data)
            result += byte < 128 ? QChar(ushort(byte)) : byte < 192 ? lower.at(byte - 128) :
                      QChar(ushort(0x410 + byte - 192));
        return result;
    }
    QStringDecoder decoder(name.constData(), QStringConverter::Flag::Stateless);
    if (decoder.isValid())
        return decoder.decode(data);
    return QString::fromUtf8(data);
}

QString headerText(const QByteArray &data) {
    static const QRegularExpression encoded(R"(=\?([^?\s]{1,60})\?([bBqQ])\?([^?]*)\?=)");
    const auto text = QString::fromUtf8(data);
    QString result;
    qsizetype start = 0;
    for (const auto &match : encoded.globalMatch(text)) {
        const auto gap = text.mid(start, match.capturedStart() - start);
        if (!start || !gap.trimmed().isEmpty())
            result += gap;
        const auto bytes = match.captured(3).toLatin1();
        result += decode(match.captured(2).toLower() == "b" ? QByteArray::fromBase64(bytes)
                                                           : quotedPrintable(bytes, true),
                         match.captured(1).toLatin1());
        start = match.capturedEnd();
    }
    return (result + text.mid(start)).simplified().left(512);
}

using Headers = QHash<QByteArray, QByteArray>;
Headers headers(const QByteArray &data) {
    Headers fields;
    QByteArray key;
    for (const auto &line : data.left(128 * 1024).split('\n')) {
        if (line.isEmpty())
            break;
        if (line.startsWith(' ') || line.startsWith('\t')) {
            if (!key.isEmpty())
                fields[key] += ' ' + line.trimmed();
            continue;
        }
        const auto colon = line.indexOf(':');
        key = colon > 0 ? line.left(colon).trimmed().toLower() : QByteArray();
        if (!key.isEmpty())
            fields[key] = line.mid(colon + 1).trimmed();
    }
    return fields;
}

QByteArray parameter(const QByteArray &contentType, const QString &name) {
    const QRegularExpression regex(";\\s*" + name + R"param(\s*=\s*(?:"([^"]+)"|([^;\s]+)))param",
                                   QRegularExpression::CaseInsensitiveOption);
    const auto match = regex.match(QString::fromLatin1(contentType));
    return (match.captured(1) + match.captured(2)).toLatin1();
}

struct Body {
    QString text;
    bool html = false;
};

Body extract(const QByteArray &data, int depth, int &budget) {
    const auto pos = data.indexOf("\n\n");
    if (pos < 0 || depth > 10 || --budget < 0)
        return {};
    const auto fields = headers(data.left(pos));
    const auto type = fields.value("content-type", "text/plain");
    const auto mime = type.split(';').first().trimmed().toLower();
    if (fields.value("content-disposition").toLower().startsWith("attachment") ||
        !parameter(type, "name").isEmpty())
        return {};
    auto bytes = data.mid(pos + 2);
    if (mime.startsWith("multipart/")) {
        const auto boundary = parameter(type, "boundary");
        if (boundary.isEmpty() || boundary.size() > 200)
            return {};
        const auto marker = "\n--" + boundary;
        bytes.prepend('\n');
        auto from = bytes.indexOf(marker);
        Body fallback;
        while (from >= 0 && budget > 0) {
            from += marker.size();
            if (bytes.mid(from, 2) == "--")
                break;
            const auto next = bytes.indexOf(marker, from);
            if (next < 0)
                break;
            auto part = extract(bytes.mid(from, next - from).trimmed(), depth + 1, budget);
            if (!part.text.isEmpty()) {
                if (!part.html)
                    return part;
                if (fallback.text.isEmpty())
                    fallback = part;
            }
            from = next;
        }
        return fallback;
    }
    if (mime != "text/plain" && mime != "text/html")
        return {};
    const auto encoding = fields.value("content-transfer-encoding").toLower();
    if (encoding == "base64")
        bytes = QByteArray::fromBase64(bytes);
    else if (encoding == "quoted-printable")
        bytes = quotedPrintable(bytes);
    auto text = decode(bytes, parameter(type, "charset")).trimmed();
    if (mime == "text/html") {
        if (text.size() > 1024 * 1024)
            return {};
        text = QTextDocumentFragment::fromHtml(text).toPlainText().trimmed();
    }
    return {text, mime == "text/html"};
}
} // namespace

MailMessage MailMessage::parse(const QByteArray &raw) {
    if (raw.size() > maxBytes)
        return {};
    auto data = raw;
    data.replace("\r\n", "\n");
    const auto fields = headers(data);
    int parts = 100;
    return {headerText(fields.value("subject")), headerText(fields.value("from")),
            headerText(fields.value("date")), extract(data, 0, parts).text,
            headerText(fields.value("to")), headerText(fields.value("cc")),
            headerText(fields.value("reply-to")), headerText(fields.value("message-id"))};
}

QJsonObject MailMessage::json() const {
    return {{"subject", subject}, {"sender", sender}, {"date", date}, {"body", body}, {"to", to}, {"cc", cc},
            {"replyTo", replyTo}, {"messageId", messageId}};
}

MailMessage MailMessage::fromJson(const QJsonObject &obj) {
    return {obj["subject"].toString(), obj["sender"].toString(), obj["date"].toString(), obj["body"].toString(),
            obj["to"].toString(), obj["cc"].toString(), obj["replyTo"].toString(), obj["messageId"].toString()};
}

QString MailMessage::topic() const {
    static const QRegularExpression prefix(R"(^(?:(?:re|fw|fwd|ответ|пересылка)(?:\[\d+\])?\s*:\s*)+)",
                                           QRegularExpression::CaseInsensitiveOption);
    return subject.simplified().remove(prefix).toCaseFolded();
}

QString MailMessage::id() const {
    // Preserve the key of tasks created before recipient headers were stored.
    auto data = json();
    for (const auto key : {"to", "cc", "replyTo", "messageId"})
        data.remove(key);
    return QString::fromLatin1(QCryptographicHash::hash(QJsonDocument(data).toJson(QJsonDocument::Compact),
                                                      QCryptographicHash::Sha256).toHex());
}
