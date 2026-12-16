#include "mail_task.hpp"
#include "assistant.hpp"
#include "files.hpp"
#include <QJsonDocument>
#include <QSaveFile>

namespace {
bool writeJson(const QString &path, const QJsonObject &object, QString &error) {
    QSaveFile file(path);
    const auto bytes = QJsonDocument(object).toJson(QJsonDocument::Compact);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        error = "Не удалось сохранить задачу: " + file.errorString();
        return false;
    }
    return true;
}

bool inside(const QDir &dir) {
    const auto root = MailTask::root();
    return !QFileInfo(root.absolutePath()).isSymLink() && dir.exists() &&
        QDir(root.canonicalPath()).relativeFilePath(dir.canonicalPath()) == dir.dirName() &&
        dir.dirName().size() == 64;
}
}

QDir MailTask::root() {
    return QDir(QDir(AssistantDialog::workspace()).filePath("mail"));
}

QDir MailTask::folder(const MailMessage &letter) {
    return QDir(root().filePath(letter.id()));
}

bool MailTask::create(const MailMessage &letter, QString &error) {
    const auto dir = folder(letter);
    if (letter.body.isEmpty() || QFileInfo(root().absolutePath()).isSymLink() ||
        !dir.mkpath(".") || !inside(dir)) {
        error = "Не удалось создать папку почтовой задачи.";
        return false;
    }
    const auto file = dir.filePath("letter.json");
    if (QFileInfo::exists(file)) {
        if (read(dir).id() != letter.id()) {
            error = "Копия письма повреждена. Проверьте " + file;
            return false;
        }
    } else if (!writeJson(file, letter.json(), error)) {
        return false;
    }
    if (letter.attachments.isEmpty()) return true;
    const QDir output(dir.filePath("attachments"));
    const QFileInfo target(output.absolutePath());
    if (target.isSymLink() || target.isJunction() || !output.mkpath(".") ||
        dir.relativeFilePath(output.canonicalPath()) != "attachments") {
        error = "Папка вложений недоступна.";
        return false;
    }
    for (const auto &part : letter.attachments) {
        const auto name = QString::number(part.number) + "_" + part.name;
        const QFileInfo dest(output.filePath(name));
        if (!Files::validName(name) || dest.isSymLink() || dest.isJunction()) {
            error = "Недопустимый путь вложения.";
            return false;
        }
        // Keep any edits made during an earlier session.
        if (dest.isFile()) continue;
        QFile copy(dest.filePath());
        if (!copy.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
            error = "Не удалось создать файл вложения: " + copy.errorString();
            return false;
        }
        if (copy.write(part.bytes) != part.bytes.size() || !copy.flush()) {
            error = "Не удалось записать вложение: " + copy.errorString();
            copy.remove();
            return false;
        }
    }
    return true;
}

MailMessage MailTask::read(const QDir &dir) {
    QFile file(dir.filePath("letter.json"));
    if (!inside(dir) || QFileInfo(file).isSymLink() || !file.open(QIODevice::ReadOnly) ||
        file.size() > 2 * 1024 * 1024)
        return {};
    const auto letter = MailMessage::fromJson(QJsonDocument::fromJson(file.readAll()).object());
    return letter.id() == dir.dirName() ? letter : MailMessage{};
}

QJsonObject MailTask::state(const QDir &dir, QString &error) {
    QFile file(dir.filePath("chat.json"));
    if (!file.exists())
        return {};
    if (inside(dir) && !QFileInfo(file).isSymLink() && file.open(QIODevice::ReadOnly)) {
        const auto data = QJsonDocument::fromJson(file.readAll()).object();
        if (data["mailTask"].toBool())
            return data;
    }
    error = "Не удалось прочитать историю задачи: " + file.fileName();
    return {};
}

bool MailTask::save(const QDir &dir, const QJsonObject &state, QString &error) {
    if (!inside(dir) || !state["mailTask"].toBool() || QFileInfo(dir.filePath("chat.json")).isSymLink()) {
        error = "Папка задачи недоступна.";
        return false;
    }
    return writeJson(dir.filePath("chat.json"), state, error);
}
