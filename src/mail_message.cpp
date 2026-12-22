#include "mail_message.hpp"
#include "files.hpp"
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QStringConverter>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextImageFormat>
#include <QUrl>
#include <cctype>

namespace {
QByteArray quotedPrintable(QByteArray data, bool header = false) {
    if (header)
        data.replace('_', ' ');
    QByteArray result;
    result.reserve(data.size());
    for (qsizetype i = 0; i < data.size(); ++i) {
        if (data[i] == '=' && i + 1 < data.size()) {
            if (data[i + 1] == '\r' && i + 2 < data.size() && data[i + 2] == '\n') {
                i += 2;
                continue;
            }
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
    auto name = charset.trimmed().toLower().split('*').first();
    name.replace('_', '-');
    name.replace("'", "");
    // Qt builds without ICU may not provide these legacy mail charsets.
    // Each table maps bytes 0x80 through 0xff to Unicode.
    static constexpr char16_t windows1251[] =
        u"ЂЃ‚ѓ„…†‡€‰Љ‹ЊЌЋЏђ‘’“”•–—�™љ›њќћџ"
        u"\u00a0ЎўЈ¤Ґ¦§Ё©Є«¬\u00ad®Ї°±Ііґµ¶·ё№є»јЅѕї"
        u"АБВГДЕЖЗИЙКЛМНОПРСТУФХЦЧШЩЪЫЬЭЮЯ"
        u"абвгдежзийклмнопрстуфхцчшщъыьэюя";
    static constexpr char16_t koi8r[] =
        u"─│┌┐└┘├┤┬┴┼▀▄█▌▐░▒▓⌠■∙√≈≤≥\u00a0⌡°²·÷"
        u"═║╒ё╓╔╕╖╗╘╙╚╛╜╝╞╟╠╡Ё╢╣╤╥╦╧╨╩╪╫╬©"
        u"юабцдефгхийклмнопярстужвьызшэщчъ"
        u"ЮАБЦДЕФГХИЙКЛМНОПЯРСТУЖВЬЫЗШЭЩЧЪ";
    static constexpr char16_t koi8u[] =
        u"─│┌┐└┘├┤┬┴┼▀▄█▌▐░▒▓⌠■∙√≈≤≥\u00a0⌡°²·÷"
        u"═║╒ёє╔ії╗╘╙╚╛ґ╝╞╟╠╡ЁЄ╣ІЇ╦╧╨╩╪Ґ╬©"
        u"юабцдефгхийклмнопярстужвьызшэщчъ"
        u"ЮАБЦДЕФГХИЙКЛМНОПЯРСТУЖВЬЫЗШЭЩЧЪ";
    static constexpr char16_t cp866[] =
        u"АБВГДЕЖЗИЙКЛМНОПРСТУФХЦЧШЩЪЫЬЭЮЯ"
        u"абвгдежзийклмноп░▒▓│┤╡╢╖╕╣║╗╝╜╛┐"
        u"└┴┬├─┼╞╟╚╔╩╦╠═╬╧╨╤╥╙╘╒╓╫╪┘┌█▄▌▐▀"
        u"рстуфхцчшщъыьэюяЁёЄєЇїЎў°∙·√№¤■\u00a0";
    static constexpr char16_t iso88595[] =
        u"\u0080\u0081\u0082\u0083\u0084\u0085\u0086\u0087\u0088\u0089\u008a\u008b\u008c\u008d\u008e\u008f\u0090\u0091\u0092\u0093\u0094\u0095\u0096\u0097\u0098\u0099\u009a\u009b\u009c\u009d\u009e\u009f"
        u"\u00a0ЁЂЃЄЅІЇЈЉЊЋЌ\u00adЎЏАБВГДЕЖЗИЙКЛМНОП"
        u"РСТУФХЦЧШЩЪЫЬЭЮЯабвгдежзийклмноп"
        u"рстуфхцчшщъыьэюя№ёђѓєѕіїјљњћќ§ўџ";
    const auto singleByte = [&data](const char16_t *table) {
        QString result;
        result.reserve(data.size());
        for (const uchar byte : data)
            result += QChar(byte < 128 ? char16_t(byte) : table[byte - 128]);
        return result;
    };
    if (name == "koi8-r" || name == "koi8r" || name == "koi8") return singleByte(koi8r);
    if (name == "koi8-u" || name == "koi8u") return singleByte(koi8u);
    if (name == "ibm866" || name == "cp866" || name == "866") return singleByte(cp866);
    if (name == "iso-8859-5" || name == "iso8859-5") return singleByte(iso88595);
    if (name == "windows-1251" || name == "cp1251" || name == "win-1251" ||
        name == "windows1251" || name == "x-cp1251" || name == "1251")
        return singleByte(windows1251);
    if (name.isEmpty() || name == "utf-8" || name == "utf8" || name == "us-ascii" || name == "ascii")
        return data.isValidUtf8() ? QString::fromUtf8(data) : singleByte(windows1251);
    QStringDecoder decoder(name.constData(), QStringConverter::Flag::Stateless);
    if (decoder.isValid())
        return decoder.decode(data);
    return data.isValidUtf8() ? QString::fromUtf8(data) : singleByte(windows1251);
}

QString headerText(const QByteArray &data) {
    static const QRegularExpression encoded(R"(=\?([^?\s]{1,60})\?([bBqQ])\?([^?]*)\?=)");
    const auto text = decode(data, {});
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
        if (line.isEmpty() || line == "\r")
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

QString fileName(const QByteArray &field, const QString &key) {
    auto encoded = parameter(field, key + "\\*");
    if (encoded.isEmpty()) {
        for (int i = 0; i < 32; ++i) {
            const auto part = parameter(field, key + "\\*" + QString::number(i) + "\\*?");
            if (part.isEmpty()) break;
            encoded += part;
        }
    }
    if (encoded.isEmpty())
        return headerText(parameter(field, key));
    const auto first = encoded.indexOf('\'');
    const auto last = first < 0 ? -1 : encoded.indexOf('\'', first + 1);
    return decode(QByteArray::fromPercentEncoding(encoded.mid(last + 1)),
                  last < 0 ? QByteArray() : encoded.left(first));
}

class MailDocument final : public QTextDocument {
    QVariant loadResource(int, const QUrl &) override { return QByteArray{}; }
};

struct Embedded {
    QHash<QString, QByteArray> parts;
    QString text;
    QMap<int, QString> references;

    void collect(const QTextDocument &doc) {
        if (!references.isEmpty()) return;
        for (auto block = doc.begin(); block.isValid(); block = block.next()) {
            for (auto it = block.begin(); !it.atEnd(); ++it) {
                const auto fragment = it.fragment();
                if (!fragment.charFormat().isImageFormat()) continue;
                const auto src = fragment.charFormat().toImageFormat().name().trimmed();
                if (src.isEmpty()) continue;
                references.insert(fragment.position(),src);
                if (references.size() >= 100) break;
            }
            if (references.size() >= 100) break;
        }
        if (!references.isEmpty()) text = doc.toPlainText();
    }

    void resolve(MailMessage &letter) const {
        for (auto it = references.cbegin(); it != references.cend(); ++it) {
            const auto &src = it.value();
            QByteArray data;
            if (src.startsWith("data:image/",Qt::CaseInsensitive)) {
                const auto comma = src.indexOf(',');
                if (comma > 0 && src.left(comma).endsWith(";base64",Qt::CaseInsensitive))
                    data = QByteArray::fromBase64(src.mid(comma+1).toLatin1());
            } else {
                data = parts.value(QUrl::fromPercentEncoding(src.toUtf8()).toCaseFolded());
            }
            if (!data.isEmpty() && it.key() < text.size() && text.at(it.key()) == QChar::ObjectReplacementCharacter)
                letter.inlineImages.insert(it.key(),data);
        }
        if (!letter.inlineImages.isEmpty()) letter.inlineText = text;
    }
};

struct Body {
    QString text;
    bool html = false;
};

Body extract(const QByteArray &data, int depth, int &budget, QList<MailAttachment> &files, Embedded &embedded) {
    static const QRegularExpression separator("\\r?\\n\\r?\\n");
    const auto split = separator.match(QString::fromLatin1(data.left(128 * 1024)));
    const auto pos = split.capturedStart();
    if (pos < 0 || depth > 10 || --budget < 0)
        return {};
    const auto fields = headers(data.left(pos));
    const auto type = fields.value("content-type", "text/plain");
    const auto mime = type.split(';').first().trimmed().toLower();
    const auto disposition = fields.value("content-disposition");
    auto name = fileName(disposition, "filename");
    if (name.isEmpty()) name = fileName(type, "name");
    const bool attached = !name.isEmpty() || disposition.toLower().startsWith("attachment");
    auto bytes = data.mid(split.capturedEnd());
    if (!attached && mime.startsWith("multipart/")) {
        const auto boundary = parameter(type, "boundary");
        if (boundary.isEmpty() || boundary.size() > 200)
            return {};
        const auto marker = "--" + boundary;
        qsizetype start = -1;
        Body fallback;
        for (qsizetype i = 0; i < bytes.size() && budget > 0;) {
            const auto end = bytes.indexOf('\n', i);
            if (QByteArrayView(bytes).sliced(i).startsWith(marker)) {
                const auto line = bytes.mid(i, end < 0 ? -1 : end - i).trimmed();
                if (line == marker || line == marker + "--") {
                    if (start >= 0) {
                        auto stop = i - 1;
                        if (stop > start && bytes[stop - 1] == '\r') --stop;
                        auto part = extract(bytes.mid(start, qMax<qsizetype>(0, stop - start)),
                                            depth + 1, budget, files, embedded);
                        if (!part.text.isEmpty() && (fallback.text.isEmpty() || (fallback.html && !part.html)))
                            fallback = part;
                    }
                    if (line != marker) break;
                    start = end + 1;
                }
            }
            if (end < 0) break;
            i = end + 1;
        }
        return fallback;
    }
    const auto encoding = fields.value("content-transfer-encoding").toLower();
    if (encoding == "base64")
        bytes = QByteArray::fromBase64(bytes);
    else if (encoding == "quoted-printable")
        bytes = quotedPrintable(bytes);
    if (attached || mime.startsWith("image/") || mime == "message/rfc822" ||
        (depth && mime.startsWith("application/"))) {
        name = name.replace('\\', '/').section('/', -1).trimmed();
        name.replace(QRegularExpression(R"([\p{Cc}\p{Cf}:*?"<>|])"), "_");
        const int number = int(files.size()) + 1;
        if (!Files::validName(name) || name.toUtf8().size() > 200) {
            static const QHash<QByteArray, QString> extensions = {
                {"text/plain", "txt"}, {"image/png", "png"}, {"image/jpeg", "jpg"},
                {"application/pdf", "pdf"}, {"message/rfc822", "eml"}};
            name = QString("file-%1.").arg(number) + extensions.value(mime, "bin");
        }
        if (mime.startsWith("image/") || mime == "application/octet-stream") {
            auto id = fields.value("content-id").trimmed();
            if (id.startsWith('<') && id.endsWith('>')) id = id.mid(1,id.size()-2);
            if (!id.isEmpty()) embedded.parts.insert("cid:" + QString::fromUtf8(id).toCaseFolded(), bytes);
            const auto location = fields.value("content-location").trimmed();
            if (!location.isEmpty()) embedded.parts.insert(QUrl::fromPercentEncoding(location).toCaseFolded(),bytes);
        }
        files.append({name, bytes, number});
        return {};
    }
    if (mime != "text/plain" && mime != "text/html")
        return {};
    bytes.replace("\r\n", "\n");
    auto charset = parameter(type, "charset");
    if (mime == "text/html" && charset.isEmpty()) {
        static const QRegularExpression meta(R"(<meta\b[^>]*\bcharset\s*=\s*['"]?([\w-]+))",
                                             QRegularExpression::CaseInsensitiveOption);
        charset = meta.match(QString::fromLatin1(bytes.left(8192))).captured(1).toLatin1();
    }
    auto text = decode(bytes, charset).trimmed();
    if (mime == "text/html") {
        if (text.size() > 1024 * 1024)
            return {};
        MailDocument doc;
        doc.setHtml(text);
        embedded.collect(doc);
        text = doc.toPlainText().trimmed();
    }
    return {text, mime == "text/html"};
}
} // namespace

MailMessage MailMessage::parse(const QByteArray &raw) {
    if (raw.size() > maxBytes)
        return {};
    const auto fields = headers(raw);
    int parts = 102; // 98 files, mixed and alternative containers, plain and HTML bodies.
    QList<MailAttachment> files;
    Embedded embedded;
    auto body = extract(raw, 0, parts, files, embedded).text;
    if (body.isEmpty() && !files.isEmpty())
        body = "[Письмо без текста с вложениями]";
    MailMessage letter{headerText(fields.value("subject")), headerText(fields.value("from")),
            headerText(fields.value("date")), body,
            headerText(fields.value("to")), headerText(fields.value("cc")),
            headerText(fields.value("reply-to")), headerText(fields.value("message-id"))};
    if (!files.isEmpty()) {
        letter.attachments = std::move(files);
        letter.attachmentKey = QString::fromLatin1(QCryptographicHash::hash(raw, QCryptographicHash::Sha256).toHex());
    }
    embedded.resolve(letter);
    return letter;
}

QJsonObject MailMessage::json() const {
    QJsonObject result{{"subject", subject}, {"sender", sender}, {"date", date}, {"body", body}, {"to", to}, {"cc", cc},
            {"replyTo", replyTo}, {"messageId", messageId}};
    if (!attachmentKey.isEmpty()) result.insert("attachmentKey", attachmentKey);
    return result;
}

MailMessage MailMessage::fromJson(const QJsonObject &obj) {
    return {obj["subject"].toString(), obj["sender"].toString(), obj["date"].toString(), obj["body"].toString(),
            obj["to"].toString(), obj["cc"].toString(), obj["replyTo"].toString(), obj["messageId"].toString(),
            false, {}, obj["attachmentKey"].toString()};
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
