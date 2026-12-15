#include "project_context.hpp"
#include <QDate>
#include <QFileInfo>
#include <QSaveFile>
#include <QUuid>

QDir ProjectContext::root(const QString &folder) {
    QDir dir(folder);
    do {
        if (dir.exists(".git"))
            return dir;
    } while (dir.cdUp());
    return QDir(folder);
}

QString ProjectContext::save(const QDir &root, const QString &note, QString &error) {
    const auto folder = root.filePath("context");
    if (!root.exists() || !root.mkpath("context") ||
        QDir(root.canonicalPath()).relativeFilePath(QFileInfo(folder).canonicalFilePath()) != "context") {
        error = "Не удалось открыть папку контекста внутри проекта.";
        return {};
    }
    const auto name = QDate::currentDate().toString(Qt::ISODate) + "-" +
                      QUuid::createUuid().toString(QUuid::WithoutBraces) + ".md";
    QSaveFile file(QDir(folder).filePath(name));
    const auto bytes = note.trimmed().toUtf8() + '\n';
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        error = file.errorString();
        return {};
    }
    return file.fileName();
}

QString ProjectContext::read(const QDir &root, const QString &path, QString &error) {
    const QFileInfo info(path);
    const auto relative = QDir(root.canonicalPath()).relativeFilePath(info.canonicalFilePath());
    if (!info.isFile() || relative.section('/', 0, 0) != "context" || relative.count('/') != 1 ||
        info.suffix().compare("md", Qt::CaseInsensitive) != 0) {
        error = "Выберите Markdown-заметку из папки context проекта.";
        return {};
    }
    QFile file(info.canonicalFilePath());
    if (!file.open(QIODevice::ReadOnly)) {
        error = file.errorString();
        return {};
    }
    const auto bytes = file.read(1024 * 1024 + 1);
    if (!file.atEnd() || bytes.size() > 1024 * 1024 || file.error() != QFileDevice::NoError) {
        error = "Не удалось прочитать заметку целиком (предел 1 МиБ).";
        return {};
    }
    return QString::fromUtf8(bytes);
}
