#include "media_runtime.hpp"
#include "extension_package.hpp"
#include "media_plugin.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPluginLoader>
#include <QScopeGuard>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace MediaRuntime {
const QStringList &extensions() {
    static const QStringList names{"mp3", "wav", "flac", "ogg", "opus", "m4a", "aac", "wma", "aiff", "alac", "mka",
                                   "mp4", "mkv", "webm", "avi", "mov", "m4v", "wmv", "mpeg", "mpg", "mts", "m2ts", "flv", "3gp"};
    return names;
}

MediaPage *open(QWidget *parent, QString &error) {
    static auto *loader = new QPluginLoader(qApp);
    if (!loader->isLoaded()) {
        const QDir application(QCoreApplication::applicationDirPath());
#ifdef Q_OS_WIN
        const QDir runtime(ExtensionPackage::directory(ExtensionPackage::Kind::Player));
        const QDir bin(runtime.filePath("bin"));
        QFile source(application.filePath("chanda_media.dll"));
        QCryptographicHash hash(QCryptographicHash::Sha256);
        if (!source.open(QIODevice::ReadOnly) || !hash.addData(&source)) {
            error = "Модуль плеера отсутствует в сборке.";
            return nullptr;
        }
        const auto wrapper = bin.filePath("chanda_media_" + QString::fromLatin1(hash.result().toHex().left(16)) + ".dll");
        if (!QFileInfo::exists(wrapper) && !QFile::copy(source.fileName(), wrapper) && !QFileInfo::exists(wrapper)) {
            error = "Не удалось сохранить модуль плеера.";
            return nullptr;
        }
        QCoreApplication::addLibraryPath(runtime.filePath("plugins"));
        // Qt's FFmpeg factory runs in this process. Resolve its DLLs from the verified package.
        const auto load = [](const QString &file) {
            const auto native = QDir::toNativeSeparators(file);
            return LoadLibraryExW(reinterpret_cast<LPCWSTR>(native.utf16()), nullptr,
                LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        };
        QList<HMODULE> libraries;
        const auto release = qScopeGuard([&] {
            for (auto it = libraries.crbegin(); it != libraries.crend(); ++it)
                FreeLibrary(*it);
        });
        for (const auto &file : {wrapper, bin.filePath("avformat-63.dll"), bin.filePath("swresample-7.dll"),
                                 bin.filePath("swscale-10.dll"), runtime.filePath("plugins/multimedia/ffmpegmediaplugin.dll")}) {
            const auto module = load(file);
            if (!module) {
                error = QString("Не удалось загрузить %1. Ошибка Windows %2.").arg(QFileInfo(file).fileName()).arg(GetLastError());
                return nullptr;
            }
            libraries.append(module);
        }
        loader->setFileName(wrapper);
        if (auto *plugin = qobject_cast<MediaPlugin *>(loader->instance()))
            return plugin->createPage(parent, extensions());
#elif defined(Q_OS_MACOS)
        const auto bundled = application.filePath("../PlugIns/chanda_media.so");
        loader->setFileName(QFileInfo(bundled).isFile() ? bundled : application.filePath("chanda_media.so"));
#else
        loader->setFileName(application.filePath("chanda_media.so"));
#endif
    }
    if (auto *plugin = qobject_cast<MediaPlugin *>(loader->instance()))
        return plugin->createPage(parent, extensions());
    error = "Не удалось открыть плеер. " + loader->errorString();
    return nullptr;
}
} // namespace MediaRuntime
