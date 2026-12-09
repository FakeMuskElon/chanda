#include "web_runtime.hpp"
#include "portable.hpp"
#include "web_plugin.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPluginLoader>
#include <utility>

#ifdef Q_OS_WIN
#include <QCryptographicHash>
#include <QLockFile>
#include <QNetworkAccessManager>
#include <QNetworkProxyFactory>
#include <QNetworkReply>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <cstdlib>
#include <windows.h>
#endif

namespace {
QString pluginName() {
#ifdef Q_OS_WIN
    return "chanda_web.dll";
#else
    return "chanda_web.so";
#endif
}

QString pluginFile() {
    QDir application(QCoreApplication::applicationDirPath());
#ifdef Q_OS_MACOS
    if (QFileInfo(application.filePath("../PlugIns/" + pluginName())).isFile())
        return application.filePath("../PlugIns/" + pluginName());
#endif
    return application.filePath(pluginName());
}

#ifdef Q_OS_WIN
// Native Qt binaries from the Qt for Python project's Windows x64 wheel.
constexpr auto wheelUrl = "https://files.pythonhosted.org/packages/ee/09/"
    "342258fc4f1aa13ac3e7052a83d5ad92fdc2bbbceca6a7f47963efee08f8/"
    "pyside6_webengine-6.12.1.140-cp310-abi3-win_amd64.whl";
constexpr auto wheelSha256 = "53e48784eb270d75e2f6551bcb7285a9774f2a645c75d9be1f001d45caea65b6";
constexpr qint64 wheelSize = 131976157;

const QStringList engineFiles{"Qt6WebEngineCore.dll", "Qt6WebEngineWidgets.dll", "QtWebEngineProcess.exe",
    "resources/qtwebengine_devtools_resources.pak", "resources/qtwebengine_resources.pak",
    "resources/qtwebengine_resources_100p.pak", "resources/qtwebengine_resources_200p.pak",
    "resources/v8_context_snapshot.bin", "translations/qtwebengine_locales"};

QDir runtimeDirectory() {
    const auto portable = Portable::dataDirectory();
    const QDir data(portable.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) : portable);
    return QDir(data.filePath("web/qt-6.12.1-engine-6.140.0-x64"));
}

QDir supportDirectory() {
    return QDir(QDir(QCoreApplication::applicationDirPath()).filePath("web-support"));
}

bool runtimeReady() {
    const auto dir = runtimeDirectory();
    QFile marker(dir.filePath(".installed"));
    if (!marker.open(QIODevice::ReadOnly) || marker.read(65) != wheelSha256 ||
            !dir.exists("resources/icudtl.dat") || !dir.exists("qt.conf"))
        return false;
    for (const auto &name : engineFiles + supportDirectory().entryList({"Qt6*.dll"}, QDir::Files))
        if (!dir.exists(name))
            return false;
    return true;
}

bool writeFile(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size() && file.flush();
}

bool setWindowsPath(const wchar_t *variable, const QString &path) {
    return _wputenv_s(variable, reinterpret_cast<const wchar_t *>(path.utf16())) == 0;
}

bool copySupportFiles(const QDir &destination) {
    const auto support = supportDirectory();
    const QDir app(QCoreApplication::applicationDirPath());
    const auto modules = support.entryList({"Qt6*.dll"}, QDir::Files);
    if (modules.size() != 10)
        return false;
    for (const auto &name : modules)
        if (!QFile::copy(support.filePath(name), destination.filePath(name)))
            return false;
    const QStringList baseModules{"Qt6Core.dll", "Qt6Gui.dll", "Qt6Network.dll", "Qt6Widgets.dll"};
    const auto redist = app.entryList({"msvcp140*.dll", "vcruntime140*.dll", "concrt140.dll"}, QDir::Files);
    for (const auto &name : baseModules + redist)
        if (!QFile::copy(app.filePath(name), destination.filePath(name)))
            return false;
    return QFile::copy(support.filePath("icudtl.dat"), destination.filePath("resources/icudtl.dat")) &&
        writeFile(destination.filePath("qt.conf"), "[Paths]\nPrefix=.\nBinaries=.\nTranslations=translations\n");
}
#endif
} // namespace

struct WebRuntime::Installation {
    explicit Installation(WebRuntime *owner) : owner(owner) {}
    WebRuntime *owner;
    State state = State::Missing;
    QString message;
    QPluginLoader plugin;

    void update(State next, const QString &text) {
        if (state == next && message == text)
            return;
        state = next;
        message = text;
        emit owner->changed();
    }

#ifdef Q_OS_WIN
    std::unique_ptr<QNetworkAccessManager> network;
    QNetworkReply *reply = nullptr;
    QProcess extractor;
    std::unique_ptr<QLockFile> lock;
    std::unique_ptr<QTemporaryDir> temporary;
    QFile archive;
    QCryptographicHash checksum{QCryptographicHash::Sha256};

    void cleanup() {
        if (auto *pending = std::exchange(reply, nullptr)) {
            pending->disconnect(owner);
            pending->abort();
            pending->deleteLater();
        }
        extractor.disconnect(owner);
        if (extractor.state() != QProcess::NotRunning) {
            extractor.kill();
            extractor.waitForFinished(1000);
        }
        archive.close();
        temporary.reset();
        lock.reset();
    }

    void fail(const QString &error) {
        cleanup();
        update(State::Failed, error);
    }

    void stream() {
        const auto bytes = reply->readAll();
        if (archive.size() + bytes.size() > wheelSize || archive.write(bytes) != bytes.size()) {
            fail("Не удалось записать файл браузера.");
            return;
        }
        checksum.addData(bytes);
    }

    void extract() {
        const QDir stage(temporary->path());
        if (!stage.mkdir("runtime")) {
            fail("Не удалось создать папку браузера.");
            return;
        }
        const QDir destination(stage.filePath("runtime"));
        QStringList args{"-xf", QDir::toNativeSeparators(archive.fileName()), "-C",
                         QDir::toNativeSeparators(destination.path()), "--strip-components", "1"};
        for (const auto &name : engineFiles)
            args.append("PySide6/" + name);
        QObject::connect(&extractor, &QProcess::errorOccurred, owner, [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart)
                fail("Не удалось запустить распаковку браузера.");
        });
        QObject::connect(&extractor, &QProcess::finished, owner, [this, destination](int status, QProcess::ExitStatus exit) {
            if (exit != QProcess::NormalExit || status != 0 || !copySupportFiles(destination) ||
                !writeFile(destination.filePath(".installed"), QByteArray(wheelSha256))) {
                fail("Не удалось распаковать компоненты браузера.");
                return;
            }
            const auto target = runtimeDirectory().path();
            const auto backup = QDir(temporary->path()).filePath("previous");
            const bool replace = QFileInfo::exists(target);
            if (replace && !QDir().rename(target, backup)) {
                fail("Не удалось обновить папку браузера.");
                return;
            }
            if (!QDir().rename(destination.path(), target)) {
                if (replace)
                    QDir().rename(backup, target);
                fail("Не удалось сохранить папку браузера.");
                return;
            }
            cleanup();
            update(State::Ready, "Браузер установлен.");
        });
        update(State::Installing, "Установка браузера…");
        const QString windows = qEnvironmentVariable("SystemRoot");
        extractor.start(QDir(windows).filePath("System32/tar.exe"), args, QIODevice::ReadOnly);
    }
#endif
};

WebRuntime::WebRuntime(QObject *parent) : QObject(parent), installation(std::make_unique<Installation>(this)) {}

WebRuntime::~WebRuntime() {
#ifdef Q_OS_WIN
    installation->cleanup();
#endif
}

WebRuntime::State WebRuntime::state() const {
    return installation->state;
}

QString WebRuntime::message() const {
    return installation->message;
}

void WebRuntime::start() {
    auto &setup = *installation;
    if (setup.state == State::Installing)
        return;
    if (!QFileInfo(pluginFile()).isFile()) {
        setup.update(State::Failed, "Модуль браузера отсутствует в сборке.");
        return;
    }
#ifdef Q_OS_WIN
    if (!runtimeReady()) {
        const QDir root(QFileInfo(runtimeDirectory().path()).absolutePath());
        if (!QDir().mkpath(root.path()) || !supportDirectory().exists()) {
            setup.fail("Не удалось подготовить папку браузера.");
            return;
        }
        setup.lock = std::make_unique<QLockFile>(root.filePath("install.lock"));
        setup.lock->setStaleLockTime(0);
        if (!setup.lock->tryLock()) {
            setup.fail("Браузер уже устанавливается в другом окне или папка недоступна.");
            return;
        }
        if (!runtimeReady()) {
            setup.temporary = std::make_unique<QTemporaryDir>(root.filePath("install-XXXXXX"));
            setup.archive.setFileName(QDir(setup.temporary->path()).filePath("browser.whl"));
            if (!setup.temporary->isValid() || !setup.archive.open(QIODevice::WriteOnly)) {
                setup.fail("Не удалось создать файл для загрузки браузера.");
                return;
            }
            setup.checksum.reset();
            QNetworkProxyFactory::setUseSystemConfiguration(true);
            if (!setup.network)
                setup.network = std::make_unique<QNetworkAccessManager>();
            QNetworkRequest request{QUrl(wheelUrl)};
            request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
            request.setTransferTimeout(120000);
            setup.reply = setup.network->get(request);
            connect(setup.reply, &QNetworkReply::readyRead, this, [&setup] { setup.stream(); });
            connect(setup.reply, &QNetworkReply::downloadProgress, this, [&setup](qint64 received, qint64) {
                const int percentage = int(qMin(received, wheelSize) * 100 / wheelSize);
                setup.update(State::Installing, QString("Загрузка браузера… %1%").arg(percentage));
            });
            connect(setup.reply, &QNetworkReply::finished, this, [&setup] {
                if (setup.reply->error() != QNetworkReply::NoError) {
                    setup.fail("Скачивание браузера прервалось. " + setup.reply->errorString());
                    return;
                }
                setup.stream();
                if (!setup.reply)
                    return;
                if (setup.archive.size() != wheelSize || setup.checksum.result().toHex() != wheelSha256 || !setup.archive.flush()) {
                    setup.fail("Не удалось проверить скачанный файл браузера.");
                    return;
                }
                setup.archive.close();
                std::exchange(setup.reply, nullptr)->deleteLater();
                setup.extract();
            });
            setup.update(State::Installing, "Загрузка браузера… 0%");
            return;
        }
        setup.lock.reset();
    }
#endif
    setup.update(State::Ready, "Браузер установлен.");
}

void WebRuntime::cancel() {
    if (state() != State::Installing)
        return;
#ifdef Q_OS_WIN
    installation->cleanup();
#endif
    installation->update(State::Missing, {});
}

QWidget *WebRuntime::createPage(const QUrl &initial, QWidget *parent, WebDownloads *downloads, WebPlugin::SourceAction openCodex) {
    auto &setup = *installation;
    if (setup.state != State::Ready)
        return nullptr;
    if (!setup.plugin.isLoaded()) {
        auto file = pluginFile();
#ifdef Q_OS_WIN
        const auto dir = runtimeDirectory();
        QFile source(file);
        QCryptographicHash hash(QCryptographicHash::Sha256);
        if (!source.open(QIODevice::ReadOnly) || !hash.addData(&source)) {
            setup.update(State::Failed, "Не удалось прочитать модуль браузера.");
            return nullptr;
        }
        const auto name = QString("chanda_web_%1.dll").arg(QString::fromLatin1(hash.result().toHex().left(16)));
        file = dir.filePath(name);
        if (!QFileInfo::exists(file) && !QFile::copy(source.fileName(), file) && !QFileInfo::exists(file)) {
            setup.update(State::Failed, "Не удалось открыть папку модуля браузера.");
            return nullptr;
        }
        if (!setWindowsPath(L"QTWEBENGINEPROCESS_PATH", dir.filePath("QtWebEngineProcess.exe")) ||
                !setWindowsPath(L"QTWEBENGINE_RESOURCES_PATH", dir.filePath("resources")) ||
                !setWindowsPath(L"QTWEBENGINE_LOCALES_PATH", dir.filePath("translations/qtwebengine_locales"))) {
            setup.update(State::Failed, "Не удалось передать браузеру путь к его файлам.");
            return nullptr;
        }
#endif
        setup.plugin.setFileName(file);
#ifdef Q_OS_WIN
        // Resolve Chromium's dependencies from its own directory. Keep Qt's
        // plugin loader responsible for the lifetime of the loaded module.
        const auto nativePath = QDir::toNativeSeparators(file);
        const auto module = LoadLibraryExW(reinterpret_cast<LPCWSTR>(nativePath.utf16()), nullptr,
            LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        if (!module) {
            const auto code = GetLastError();
            setup.update(State::Failed, QString("Не удалось загрузить компоненты браузера. Ошибка Windows %1.").arg(code));
            return nullptr;
        }
        const bool loaded = setup.plugin.load();
        FreeLibrary(module);
        if (!loaded) {
            setup.update(State::Failed, "Не удалось запустить браузер. " + setup.plugin.errorString());
            return nullptr;
        }
#endif
    }
    if (auto *browser = qobject_cast<WebPlugin *>(setup.plugin.instance()))
        return browser->createPage(initial, parent, downloads, std::move(openCodex));
    setup.update(State::Failed, "Не удалось запустить браузер. " + setup.plugin.errorString());
    return nullptr;
}
