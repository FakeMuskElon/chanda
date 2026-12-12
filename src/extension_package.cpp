#include "extension_package.hpp"
#include "portable.hpp"

#include <QCryptographicHash>
#include <QFile>
#include <QLockFile>
#include <QNetworkAccessManager>
#include <QNetworkProxyFactory>
#include <QNetworkReply>
#include <QPointer>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>

namespace {
const QStringList playerFiles{
    "bin/Qt6Multimedia.dll", "bin/Qt6MultimediaWidgets.dll", "bin/avcodec-63.dll", "bin/avformat-63.dll",
    "bin/avutil-61.dll", "bin/swresample-7.dll", "bin/swscale-10.dll", "plugins/multimedia/ffmpegmediaplugin.dll"
};
const QString codexArchiveRoot = "package/vendor/x86_64-pc-windows-msvc";

struct Package {
    QString folder;
    QUrl url;
    QByteArray digest;
    QCryptographicHash::Algorithm algorithm;
    qint64 size;
    QStringList extract;
    QStringList required;
};

const Package &package(ExtensionPackage::Kind kind) {
    static const Package player{"extensions/player-qt-6.12.1-x64",
        QUrl("https://download.qt.io/online/qtsdkrepository/windows_x86/desktop/qt6_6121/qt6_6121_msvc2022_64/"
             "qt.qt6.6121.addons.qtmultimedia.win64_msvc2022_64/"
             "6.12.1-0-202611180427qtmultimedia-Windows-Windows_11_24H2-MSVC2022-Windows-Windows_11_24H2-X86_64.7z"),
        QByteArray::fromHex("f70caa38a0d3eb7203e361965eb52dba287710f653c18bb71e7f767cf9705b05"),
        QCryptographicHash::Sha256, 48343449, playerFiles, playerFiles};
    static const Package codex{"extensions/codex-0.174.0-x64",
        QUrl("https://registry.npmjs.org/@openai/codex/-/codex-0.174.0-win32-x64.tgz"),
        QByteArray::fromBase64("mtEih+wFTZwiWqY+zpuf7PIknEDUUAob5s3Cr5uRu4YeNYUZr9kJrNEZGLmYLs23gUj4Xu4kja1MpKiEr7DlEQ=="),
        QCryptographicHash::Sha512, 162219372, {"--strip-components", "3", codexArchiveRoot},
        {"bin/codex.exe", "codex-package.json", "codex-resources/codex-command-runner.exe"}};
    static const Package ssh{"extensions/putty-0.85-x64",
        QUrl("https://the.earth.li/~sgtatham/putty/0.85/w64/putty.exe"),
        QByteArray::fromHex("d01fdb5aae8f112526040a39b0bfb9e27d813003178645e65f8d1cfdb2a26c87"),
        QCryptographicHash::Sha256, 1706136, {}, {"putty.exe"}};
    if (kind == ExtensionPackage::Kind::Ssh)
        return ssh;
    return kind == ExtensionPackage::Kind::Player ? player : codex;
}

bool downloaded(const QDir &dir, const Package &release) {
    QFile marker(dir.filePath(".installed"));
    if (!marker.open(QIODevice::ReadOnly) || marker.read(129) != release.digest.toHex())
        return false;
    for (const auto &name : release.required)
        if (!QFileInfo(dir.filePath(name)).isFile())
            return false;
    return true;
}
} // namespace

struct ExtensionPackage::Download {
    Download(ExtensionPackage *owner, const Package &release)
        : owner(owner), release(release), checksum(release.algorithm) {}

    ExtensionPackage *owner;
    const Package &release;
    std::unique_ptr<QNetworkAccessManager> network;
    QPointer<QNetworkReply> reply;
    std::unique_ptr<QLockFile> lock;
    std::unique_ptr<QTemporaryDir> stage;
    QProcess extractor;
    QFile archive;
    QCryptographicHash checksum;
    QString status;

    void report(const QString &message) {
        if (status != message) {
            status = message;
            emit owner->changed();
        }
    }

    void reset() {
        if (reply) {
            reply->disconnect(owner);
            reply->abort();
            reply->deleteLater();
            reply = nullptr;
        }
        extractor.disconnect(owner);
        if (extractor.state() != QProcess::NotRunning) {
            extractor.kill();
            extractor.waitForFinished(1000);
        }
        archive.close();
        stage.reset();
        lock.reset();
    }

    void fail(const QString &message) {
        reset();
        report(message);
    }

    bool write() {
        const auto data = reply->readAll();
        if (archive.size() + data.size() > release.size || archive.write(data) != data.size()) {
            fail("Не удалось записать файл расширения.");
            return false;
        }
        checksum.addData(data);
        return true;
    }

    void publish(const QDir &payload) {
        {
            QFile marker(payload.filePath(".installed"));
            const auto signature = release.digest.toHex();
            if (!marker.open(QIODevice::WriteOnly) || marker.write(signature) != signature.size() || !marker.flush()) {
                marker.close();
                fail("Не удалось сохранить расширение.");
                return;
            }
        }
        if (!downloaded(payload, release)) {
            fail("В архиве отсутствуют файлы расширения.");
            return;
        }
        const auto target = owner->directory(owner->kind);
        const auto backup = QDir(stage->path()).filePath("previous");
        const auto replacing = QFileInfo::exists(target);
        if (replacing && !QDir().rename(target, backup)) {
            fail("Не удалось обновить расширение.");
            return;
        }
        if (!QDir().rename(payload.path(), target)) {
            if (replacing)
                QDir().rename(backup, target);
            fail("Не удалось сохранить папку расширения.");
            return;
        }
        reset();
        report("Расширение установлено.");
    }

    void extract() {
        const QDir payload(QDir(stage->path()).filePath("payload"));
        if (!QDir().mkpath(payload.path())) {
            fail("Не удалось создать папку расширения.");
            return;
        }
        if (owner->kind == Kind::Ssh) {
            if (!archive.rename(payload.filePath("putty.exe")))
                fail("Не удалось сохранить SSH-клиент.");
            else
                publish(payload);
            return;
        }
        QObject::connect(&extractor, &QProcess::errorOccurred, owner, [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart)
                fail("Не удалось запустить распаковку расширения.");
        });
        QObject::connect(&extractor, &QProcess::finished, owner, [this, payload](int result, QProcess::ExitStatus exit) {
            if (result != 0 || exit != QProcess::NormalExit)
                fail("Не удалось распаковать расширение.");
            else
                publish(payload);
        });
        report("Установка…");
        const auto tar = QDir(qEnvironmentVariable("SystemRoot")).filePath("System32/tar.exe");
        extractor.start(tar, QStringList{"-xf", archive.fileName(), "-C", payload.path()} + release.extract, QIODevice::ReadOnly);
    }
};

ExtensionPackage::ExtensionPackage(Kind kind, QObject *parent)
    : QObject(parent), kind(kind), download(std::make_unique<Download>(this, package(kind))) {}

ExtensionPackage::~ExtensionPackage() { download->reset(); }

QString ExtensionPackage::directory(Kind kind) {
    const auto portable = Portable::dataDirectory();
    return QDir(portable.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) : portable)
        .filePath(package(kind).folder);
}

QString ExtensionPackage::codexExecutable() {
    const QDir dir(directory(Kind::Codex));
    return downloaded(dir, package(Kind::Codex)) ? dir.filePath("bin/codex.exe") : QString{};
}

bool ExtensionPackage::ready() const { return downloaded(QDir(directory(kind)), download->release); }
bool ExtensionPackage::busy() const { return bool(download->stage); }
QString ExtensionPackage::message() const { return download->status; }

void ExtensionPackage::start() {
    auto &task = *download;
    if (busy() || ready())
        return;
#if defined(Q_OS_WIN) && defined(Q_PROCESSOR_X86_64)
    const QFileInfo target(directory(kind));
    const QDir root(target.absolutePath());
    if (!QDir().mkpath(root.path())) {
        task.report("Не удалось создать папку расширений.");
        return;
    }
    task.lock = std::make_unique<QLockFile>(root.filePath(target.fileName() + ".lock"));
    task.lock->setStaleLockTime(0);
    if (!task.lock->tryLock()) {
        task.fail("Установка уже выполняется или папка недоступна.");
        return;
    }
    if (ready()) {
        task.reset();
        emit changed();
        return;
    }
    task.stage = std::make_unique<QTemporaryDir>(root.filePath("install-XXXXXX"));
    task.archive.setFileName(QDir(task.stage->path()).filePath("extension.archive"));
    if (!task.stage->isValid() || !task.archive.open(QIODevice::WriteOnly)) {
        task.fail("Не удалось создать временный файл расширения.");
        return;
    }
    task.checksum.reset();
    QNetworkProxyFactory::setUseSystemConfiguration(true);
    if (!task.network)
        task.network = std::make_unique<QNetworkAccessManager>();
    QNetworkRequest request(task.release.url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(120000);
    task.reply = task.network->get(request);
    connect(task.reply, &QNetworkReply::readyRead, this, [&task] { task.write(); });
    connect(task.reply, &QNetworkReply::downloadProgress, this, [&task](qint64 bytes, qint64) {
        task.report(QString("Загрузка… %1%").arg(qMin(bytes, task.release.size) * 100 / task.release.size));
    });
    connect(task.reply, &QNetworkReply::finished, this, [&task] {
        if (task.reply->error() != QNetworkReply::NoError) {
            task.fail("Загрузка прервалась. " + task.reply->errorString());
            return;
        }
        if (!task.write())
            return;
        if (task.archive.size() != task.release.size || task.checksum.result() != task.release.digest || !task.archive.flush()) {
            task.fail("Контрольная сумма файла расширения не совпала.");
            return;
        }
        task.reply->deleteLater();
        task.reply = nullptr;
        task.archive.close();
        task.extract();
    });
    task.report("Загрузка… 0%");
#else
    task.report("Автоматическая загрузка доступна в Windows x64.");
#endif
}

void ExtensionPackage::cancel() {
    if (busy()) {
        download->reset();
        download->report({});
    }
}
