#include "updates.hpp"
#include "files.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDirIterator>
#include <QFile>
#include <QLockFile>
#include <QMessageBox>
#include <QProcess>
#include <QRegularExpression>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace Updates {
namespace {
bool linked(const QFileInfo &info) {
    return info.isSymLink() || info.isJunction();
}

// Only package files are replaced. Never enumerate or move a user's data directory.
QString packageFiles(const QDir &dir, QStringList &names) {
    // MinGW ships libstdc++-6.dll alongside Chanda.exe.
    static const QRegularExpression allowed(
        R"(^(?:Chanda\.exe|Chanda\.portable|qt\.conf|README\.txt|libstdc\+\+-[0-9]+\.dll|[\w.-]+\.dll|web-support/[\w.-]+\.(?:dll|dat)|plugins/[\w.-]+/[\w.-]+\.dll|share/Chanda/licenses/[\w.-]+\.txt)$)");
    QDirIterator it(dir.path(), QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const auto info = it.nextFileInfo();
        const auto name = dir.relativeFilePath(info.filePath());
        if (linked(info)) return "В обновлении обнаружена ссылка «" + name + "».";
        if (info.isDir()) continue;
        if (!info.isFile() || !allowed.match(name).hasMatch())
            return "В обновлении есть неподдерживаемый файл «" + name + "».";
        names.append(name);
    }
    for (const auto *name : {"Chanda.exe", "qt.conf", "Chanda.portable", "Qt6Core.dll", "Qt6Widgets.dll",
                             "Qt6Network.dll", "Qt6Gui.dll", "plugins/platforms/qwindows.dll"})
        if (!names.contains(name)) return QString("В обновлении отсутствует файл «%1».").arg(name);
    names.removeOne("Chanda.exe");
    names.append("Chanda.exe");
    return {};
}

bool safeDestination(const QDir &root, const QString &name) {
    QString path = root.absolutePath();
    for (const auto &part : name.split('/')) {
        if (!Files::validName(part)) return false;
        path += '/' + part;
        if (linked(QFileInfo(path))) return false;
    }
    return true;
}
}

QString prepare(const QString &archive, const QDir &stage, const Release &release) {
    QFile zip(archive);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!zip.open(QIODevice::ReadOnly) || zip.size() != release.size || !hash.addData(&zip)
        || hash.result() != release.sha256)
        return "Не совпали размер или SHA-256 архива. Повторите загрузку.";
    zip.close();
    const auto payload = stage.filePath("payload");
    const auto error = Files::unpackZip(archive, payload);
    if (!error.isEmpty()) return error;
    QStringList names;
    return packageFiles(QDir(payload), names);
}

QString install(const QDir &payload, const QDir &bin, const QDir &backup, const std::function<bool()> &launch) {
    QStringList names;
    QString error = packageFiles(payload, names);
    if (!error.isEmpty()) return error;
    const bool portable = QFileInfo(bin.filePath("Chanda.portable")).isFile();
    QDir root(bin);
    if (!QFileInfo(bin.filePath("Chanda.exe")).isFile() || linked(QFileInfo(bin.path())) ||
        (!portable && (bin.dirName() != "bin" || !root.cdUp() || !QFileInfo(root.filePath("plugins/platforms/qwindows.dll")).isFile())))
        return "Не удалось определить папку установленной чанды.";
    if (backup.exists() || !QDir().mkpath(backup.path()))
        return "Не удалось создать резервную копию.";
    QStringList changed;
    for (const auto &name : names) {
        if (name == "Chanda.portable" || (!portable && (name == "qt.conf" || name == "README.txt"))) continue;
        const bool shared = name.startsWith("plugins/") || name.startsWith("share/");
        const auto relative = portable || shared ? name : "bin/" + name;
        const auto target = root.filePath(relative);
        const auto old = backup.filePath(relative);
        const QFileInfo dest(target);
        if (!safeDestination(root, relative) || !QDir().mkpath(dest.absolutePath()) ||
            (dest.exists() && (!dest.isFile() || !QDir().mkpath(QFileInfo(old).absolutePath()) ||
                               !QFile::rename(target, old)))) {
            error = "Не удалось заменить " + name + ". Закройте другие окна чанды и проверьте доступ к папке.";
            break;
        }
        changed.prepend(relative);
        if (!QFile::copy(payload.filePath(name), target)) {
            error = "Не удалось записать " + name + ". Проверьте свободное место.";
            break;
        }
    }
    if (error.isEmpty() && launch()) return {};
    if (error.isEmpty()) error = "Не удалось запустить новую версию.";
    bool restored = true;
    for (const auto &name : changed) {
        const auto target = root.filePath(name);
        const auto old = backup.filePath(name);
        if (QFileInfo::exists(target) && !QFile::remove(target)) restored = false;
        if (QFileInfo::exists(old) && !QFile::rename(old, target)) restored = false;
    }
    return error + (restored ? "\nПрежняя версия сохранена." :
                    "\nНе все файлы удалось восстановить. Резервная копия: " + QDir::toNativeSeparators(backup.path()));
}

#ifdef Q_OS_WIN
namespace {
bool waitForExit(qint64 pid) {
    if (pid <= 0 || pid > MAXDWORD || pid == GetCurrentProcessId()) return false;
    const auto process = OpenProcess(SYNCHRONIZE, FALSE, DWORD(pid));
    if (!process) return GetLastError() == ERROR_INVALID_PARAMETER;
    const bool exited = WaitForSingleObject(process, 60000) == WAIT_OBJECT_0;
    CloseHandle(process);
    return exited;
}
const QRegularExpression stageName(R"(^\.chanda-update-[a-zA-Z0-9]{6}$)");
}

int apply(qint64 parentPid) {
    QDir payload(QCoreApplication::applicationDirPath());
    QDir stage(payload);
    if (payload.dirName() != "payload" || linked(QFileInfo(payload.path())) || !stage.cdUp() ||
        !stageName.match(stage.dirName()).hasMatch() || linked(QFileInfo(stage.path()))) return 1;
    QDir bin(stage);
    if (!bin.cdUp()) return 1;
    QLockFile lock(bin.filePath(".chanda-install.lock"));
    QString error;
    if (!waitForExit(parentPid) || !lock.tryLock())
        error = "Не удалось дождаться закрытия чанды или уже идёт установка.";
    else {
        const auto ticket = QString::number(QCoreApplication::applicationPid()) + ":" + stage.dirName();
        error = install(payload, bin, QDir(stage.filePath("previous")), [&] {
            QFile marker(stage.filePath("installed"));
            if (!marker.open(QIODevice::NewOnly | QIODevice::WriteOnly) || marker.write(ticket.toUtf8()) != ticket.size())
                return false;
            marker.close();
            return QProcess::startDetached(bin.filePath("Chanda.exe"), {"--updated-from", ticket});
        });
    }
    if (error.isEmpty()) return 0;
    QMessageBox::critical(nullptr, "Обновление чанды", error);
    return 1;
}

void cleanUp(const QString &ticket) {
    const auto name = ticket.section(':', 1);
    if (!stageName.match(name).hasMatch()) return;
    QDir stage(QDir(QCoreApplication::applicationDirPath()).filePath(name));
    if (linked(QFileInfo(stage.path()))) return;
    QFile marker(stage.filePath("installed"));
    if (!marker.open(QIODevice::ReadOnly) || marker.read(128) != ticket.toUtf8()) return;
    marker.close();
    if (waitForExit(ticket.section(':', 0, 0).toLongLong()))
        stage.removeRecursively();
}
#endif
}
