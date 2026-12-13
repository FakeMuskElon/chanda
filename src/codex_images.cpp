#include "codex_images.hpp"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>

namespace {
constexpr qsizetype maxBytes = 48 * 1024 * 1024;
const QList<QByteArray> formats{"png", "jpeg", "webp", "gif", "bmp"};

bool localFile(const QUrl &url) {
    const auto path = QDir::fromNativeSeparators(url.toLocalFile());
    return url.isLocalFile() && url.host().isEmpty() && QDir::isAbsolutePath(path) &&
           !path.startsWith("//") && !path.startsWith("\\\\");
}

QUrl absoluteFile(const QString &source) {
    if (source.size() > 32767)
        return {};
    const QUrl url = QDir::isAbsolutePath(source) ? QUrl::fromLocalFile(source) : QUrl(source);
    return localFile(url) ? url : QUrl{};
}

QDir cacheDirectory() {
    const QSettings settings(QSettings::IniFormat, QSettings::UserScope, "Listva", "Listva C++");
    return QDir(QFileInfo(settings.fileName()).dir().filePath("codex-images"));
}

bool readableRaster(QImageReader &reader) {
    reader.setDecideFormatFromContent(true);
    if (!formats.contains(reader.format()))
        return false;
    const auto size = reader.size();
    return !size.isEmpty() && qint64(size.width()) * size.height() <= 80000000;
}

QJsonObject imageMessage(const QString &id, const QString &thread, const QString &savedPath,
                         const QString &result, const QString &label) {
    QJsonObject message{{"role", "Кодекс"}, {"itemId", id}, {"text", label}, {"generatedImage", true}};
    auto file = absoluteFile(savedPath);
    if (file.isEmpty()) {
        const auto candidate = absoluteFile(result);
        if (!candidate.isEmpty() && QFileInfo(candidate.toLocalFile()).isFile())
            file = candidate;
    }
    if (!file.isEmpty())
        message["imagePath"] = file.toLocalFile();

    // History can replace the original bytes with a server-side file ID.
    const auto dir = cacheDirectory();
    const auto key = QString::fromLatin1(QCryptographicHash::hash(thread.toUtf8() + '\0' + id.toUtf8(),
                                                                  QCryptographicHash::Sha256).toHex());
    for (const auto &format : formats) {
        const auto name = key + '.' + QString::fromLatin1(format);
        if (QFileInfo(dir.filePath(name)).isFile()) {
            message["imageCache"] = name;
            return message;
        }
    }

    QByteArray bytes;
    if (!file.isEmpty()) {
        QFile source(file.toLocalFile());
        if (QFileInfo(source).isFile() && source.size() <= maxBytes && source.open(QIODevice::ReadOnly)) {
            QImageReader reader(&source);
            if (readableRaster(reader) && source.seek(0))
                bytes = source.read(maxBytes + 1);
        }
    }
    if (bytes.isEmpty() && !result.isEmpty() && result.size() <= (maxBytes * 4 / 3) + 128) {
        QStringView encoded(result);
        if (encoded.startsWith(u"data:image/", Qt::CaseInsensitive)) {
            const auto comma = encoded.indexOf(u',');
            if (comma < 0 || !encoded.first(comma).endsWith(u";base64", Qt::CaseInsensitive))
                return message;
            encoded = encoded.sliced(comma + 1);
        }
        bytes = QByteArray::fromBase64(encoded.toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    }
    if (bytes.isEmpty() || bytes.size() > maxBytes)
        return message;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    if (!readableRaster(reader))
        return message;
    const auto name = key + '.' + QString::fromLatin1(reader.format());
    QSaveFile target(dir.filePath(name));
    if (dir.mkpath(".") && target.open(QIODevice::WriteOnly) && target.write(bytes) == bytes.size() && target.commit())
        message["imageCache"] = name;
    return message;
}
}

QJsonArray CodexImages::fromItem(const QJsonObject &item, const QString &thread) {
    const auto type = item["type"].toString();
    const auto id = item["id"].toString();
    if (id.isEmpty())
        return {};
    if (type == "imageGeneration") {
        if (item["status"] == "failed")
            return {QJsonObject{{"role", "Кодекс"}, {"itemId", id}, {"generatedImage", true},
                                {"text", "Не удалось сгенерировать изображение."}}};
        return {imageMessage(id, thread, item["savedPath"].toString(), item["result"].toString(),
                             "Сгенерированное изображение")};
    }
    QJsonArray parts;
    if (type == "mcpToolCall")
        parts = item["result"].toObject()["content"].toArray();
    else if (type == "dynamicToolCall")
        parts = item["contentItems"].toArray();
    else if (type == "functionCallOutput")
        parts = item["output"].toArray();
    QJsonArray messages;
    for (qsizetype i = 0; i < parts.size(); ++i) {
        const auto part = parts.at(i).toObject();
        QString data;
        if (part["type"] == "image")
            data = part["data"].toString();
        else if (part["type"] == "inputImage")
            data = part["imageUrl"].toString();
        else if (part["type"] == "input_image")
            data = part["image_url"].toString();
        else
            continue;
        messages.append(imageMessage(id + "/" + QString::number(i), thread, {}, data, "Изображение инструмента"));
    }
    return messages;
}

QUrl CodexImages::file(const QJsonObject &message) {
    const auto name = message["imageCache"].toString();
    static const QRegularExpression cacheName("^[0-9a-f]{64}\\.(png|jpeg|webp|gif|bmp)$");
    if (cacheName.match(name).hasMatch()) {
        const auto path = cacheDirectory().filePath(name);
        if (QFileInfo(path).isFile())
            return QUrl::fromLocalFile(path);
    }
    return absoluteFile(message["imagePath"].toString());
}

QImage CodexTranscript::preview(const QUrl &file) {
    if (!localFile(file))
        return {};
    const QFileInfo info(file.toLocalFile());
    if (!info.isFile() || info.size() > maxBytes)
        return {};
    const auto key = info.filePath() + '\n' + QString::number(info.lastModified().toMSecsSinceEpoch()) +
                     '/' + QString::number(info.size());
    if (auto *cached = previews.object(key))
        return *cached;
    QImageReader reader(info.filePath());
    if (!readableRaster(reader))
        return {};
    reader.setAutoTransform(true);
    const QSize limit(720, 480);
    if (reader.size().width() > limit.width() || reader.size().height() > limit.height())
        reader.setScaledSize(reader.size().scaled(limit, Qt::KeepAspectRatio));
    const auto image = reader.read();
    if (!image.isNull())
        previews.insert(key, new QImage(image), qMax(1, int(image.sizeInBytes() / 1024)));
    return image;
}

QString CodexTranscript::imageHtml(const QUrl &file, const QString &label) {
    if (preview(file).isNull())
        return {};
    auto resource = file;
    resource.setScheme("chanda-preview");
    return "<a href=\"" + file.toString(QUrl::FullyEncoded).toHtmlEscaped() + "\"><img src=\"" +
           resource.toString(QUrl::FullyEncoded).toHtmlEscaped() + "\" style=\"max-width:100%\" alt=\"" +
           label.toHtmlEscaped() + "\"></a>";
}

QVariant CodexTranscript::loadResource(int type, const QUrl &url) {
    if (type == QTextDocument::ImageResource && url.scheme() == "chanda-preview") {
        auto file = url;
        file.setScheme("file");
        return preview(file);
    }
    return QTextBrowser::loadResource(type, url);
}
