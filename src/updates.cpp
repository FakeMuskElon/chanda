#include "updates.hpp"

#include <QApplication>
#include <QDesktopServices>
#include <QDialog>
#include <QFile>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPointer>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QVBoxLayout>
#include <QtConcurrentRun>
#include <memory>

namespace Updates {
namespace {
const QString releases = "https://github.com/FakeMuskElon/chanda/releases";
const QUrl api("https://api.github.com/repos/FakeMuskElon/chanda/releases?per_page=100");
constexpr qint64 maxArchive = 512 * 1024 * 1024;
constexpr qint64 maxMetadata = 4 * 1024 * 1024;
}

QString architecture() {
#if defined(Q_OS_WIN) && defined(Q_PROCESSOR_ARM_64)
    return "arm64";
#elif defined(Q_OS_WIN) && defined(Q_PROCESSOR_X86_64)
    return "x64";
#elif defined(Q_OS_WIN) && defined(Q_PROCESSOR_X86_32)
    return "x86";
#else
    return {};
#endif
}

Release latest(const QByteArray &json, const QString &arch, QString &error) {
    error.clear();
    const auto doc = QJsonDocument::fromJson(json);
    if (!doc.isArray()) {
        error = "Не удалось прочитать список релизов GitHub.";
        return {};
    }
    static const QRegularExpression tagPattern(R"(^v(0|[1-9]\d{0,7})\.(0|[1-9]\d{0,7})\.(0|[1-9]\d{0,7})$)");
    static const QRegularExpression digestPattern("^sha256:[a-f0-9]{64}$");
    Release result;
    for (const auto &value : doc.array()) {
        const auto row = value.toObject();
        const auto tag = row["tag_name"].toString();
        if (row["draft"].toBool(true) || row["prerelease"].toBool(true) || !tagPattern.match(tag).hasMatch()) continue;
        const auto version = QVersionNumber::fromString(tag.mid(1));
        if (version <= result.version) continue;
        result = {version, {}, {}, 0};
        const auto name = QString("Chanda-%1-Windows-%2-portable.zip").arg(version.toString(), arch);
        const auto url = releases + "/download/" + tag + "/" + name;
        for (const auto &entry : row["assets"].toArray()) {
            const auto asset = entry.toObject();
            const auto size = asset["size"].toInteger();
            const auto digest = asset["digest"].toString();
            if (arch.isEmpty() || asset["name"] != name || asset["state"] != "uploaded" ||
                asset["browser_download_url"] != url || size <= 0 || size > maxArchive ||
                !digestPattern.match(digest).hasMatch()) continue;
            result.download = QUrl(url);
            result.size = size;
            result.sha256 = QByteArray::fromHex(digest.mid(7).toLatin1());
            break;
        }
    }
    if (result.version.isNull()) error = "На GitHub не найдено стабильных релизов чанды.";
    return result;
}

bool trustedRedirect(const QUrl &url) {
    return url.scheme() == "https" && url.port(443) == 443 && url.userInfo().isEmpty() &&
        (url.host() == "release-assets.githubusercontent.com" || url.host() == "objects.githubusercontent.com");
}

namespace {
class UpdatePage final : public QWidget {
public:
    UpdatePage(QDialog *settings, QWidget *window) : QWidget(settings), settings(settings), window(window) {
        setObjectName("updatesPage");
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(16, 16, 16, 16);
        auto *title = new QLabel(QString("Установлена чанда %1").arg(qApp->applicationVersion()), this);
        auto font = title->font();
        font.setBold(true);
        title->setFont(font);
        layout->addWidget(title);
        status = new QLabel("Проверяйте стабильные версии на GitHub. Загрузка начнётся только по вашему выбору.", this);
        status->setTextFormat(Qt::PlainText);
        status->setObjectName("updateStatus");
        status->setWordWrap(true);
        layout->addWidget(status);
        progress = new QProgressBar(this);
        progress->hide();
        layout->addWidget(progress);
        auto *actions = new QHBoxLayout;
        primary = new QPushButton("Проверить обновления", this);
        primary->setObjectName("checkUpdates");
        auto *notes = new QPushButton("На GitHub", this);
        notes->setToolTip("Открыть описание релиза в браузере");
        for (auto *button : {primary, notes}) {
            button->setAutoDefault(false);
            actions->addWidget(button);
        }
        actions->addStretch();
        layout->addLayout(actions);
        layout->addStretch();
        connect(notes, &QPushButton::clicked, this, [this] {
            QDesktopServices::openUrl(QUrl(releases + (release.version.isNull() ? QString() :
                                                       "/tag/v" + release.version.toString())));
        });
        connect(primary, &QPushButton::clicked, this, [this] {
            if (reply) {
                reply->abort();
            } else if (stage) {
                restart();
            } else if (!release.download.isEmpty()) {
                download();
            } else {
                status->setText("Проверяю обновления на GitHub…");
                request(api);
            }
        });
    }

    ~UpdatePage() override {
        if (reply) {
            reply->disconnect(this);
            reply->abort();
        }
        archive.close();
    }

private:
    QDialog *settings;
    QWidget *window;
    QLabel *status;
    QPushButton *primary;
    QProgressBar *progress;
    Release release;
    QNetworkAccessManager network;
    QPointer<QNetworkReply> reply;
    QByteArray metadata;
    std::shared_ptr<QTemporaryDir> stage;
    QFile archive;
    QString failure;

    void reset(const QString &message) {
        archive.close();
        stage.reset();
        release = {};
        primary->setText("Проверить обновления");
        primary->setEnabled(true);
        progress->hide();
        status->setText(message);
    }

    void request(const QUrl &url) {
        failure.clear();
        metadata.clear();
        primary->setText("Отменить");
        progress->setRange(0, 0);
        progress->show();
        QNetworkRequest req(url);
        req.setRawHeader("User-Agent", "Chanda/" + qApp->applicationVersion().toLatin1());
        req.setTransferTimeout(30000);
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::UserVerifiedRedirectPolicy);
        req.setMaximumRedirectsAllowed(3);
        reply = network.get(req);
        reply->setReadBufferSize(512 * 1024);
        connect(reply, &QNetworkReply::redirected, this, [this](const QUrl &target) {
            if (stage && trustedRedirect(target)) reply->redirectAllowed();
            else {
                failure = "GitHub перенаправил запрос на неожиданный адрес.";
                reply->abort();
            }
        });
        connect(reply, &QNetworkReply::readyRead, this, [this] {
            if (!readChunk()) reply->abort();
        });
        connect(reply, &QNetworkReply::finished, this, [this] {
            auto *done = reply.data();
            const auto code = done->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (failure.isEmpty() && done->error() == QNetworkReply::NoError) readChunk();
            reply = nullptr;
            done->deleteLater();
            progress->hide();
            if (!failure.isEmpty()) return reset(failure);
            if (done->error() == QNetworkReply::OperationCanceledError) return reset("Отменено.");
            if (code == 403 || code == 429) return reset("GitHub ограничил запросы. Повторите проверку позже.");
            if (done->error() != QNetworkReply::NoError || code != 200)
                return reset("Ошибка подключения к GitHub. Проверьте сеть и повторите попытку.");
            if (stage) verify();
            else showRelease();
        });
    }

    bool readChunk() {
        const auto bytes = reply->readAll();
        if (!stage) {
            if (metadata.size() + bytes.size() > maxMetadata) failure = "Слишком большой ответ GitHub.";
            else metadata += bytes;
        } else if (archive.pos() + bytes.size() > release.size || archive.write(bytes) != bytes.size()) {
            failure = "Не удалось записать архив или его размер превышает ожидаемый.";
        } else {
            progress->setRange(0, 100);
            progress->setValue(int(archive.pos() * 100 / release.size));
        }
        return failure.isEmpty();
    }

    void showRelease() {
        QString error;
        release = latest(metadata, architecture(), error);
        if (!error.isEmpty()) return reset(error);
        const auto version = release.version.toString();
        const auto current = QVersionNumber::fromString(qApp->applicationVersion());
        if (release.version <= current)
            return reset("У вас актуальная версия. Последний стабильный релиз на GitHub — " + version + ".");
        if (release.download.isEmpty())
            return reset("Доступна чанда " + version + ". Для этой системы нет сборки с контрольной суммой. Откройте релизы на GitHub.");
        status->setText(QString("Доступна чанда %1 для Windows %2. Перед установкой будет проверена контрольная сумма SHA-256.")
                        .arg(version, architecture()));
        primary->setText(QString("Скачать %1 (%2 МБ)").arg(version).arg(release.size / 1000000.0, 0, 'f', 1));
    }

    void download() {
        const QDir bin(QCoreApplication::applicationDirPath());
        stage = std::make_shared<QTemporaryDir>(bin.filePath(".chanda-update-XXXXXX"));
        if (!stage->isValid()) return reset("Нет доступа к папке программы. Скачайте ZIP со страницы релизов.");
        archive.setFileName(stage->filePath("update.zip"));
        if (!archive.open(QIODevice::WriteOnly | QIODevice::NewOnly))
            return reset("Не удалось создать файл обновления.");
        status->setText("Скачиваю чанду " + release.version.toString() + "…");
        request(release.download);
    }

    void verify() {
        if (!archive.flush()) return reset("Не удалось сохранить архив обновления.");
        archive.close();
        primary->setEnabled(false);
        primary->setText("Проверка…");
        status->setText("Проверяю архив и подготавливаю установку…");
        auto *watcher = new QFutureWatcher<QString>(this);
        connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher] {
            const auto error = watcher->result();
            watcher->deleteLater();
            if (!error.isEmpty()) {
                reset("Обновление не установлено. " + error);
                primary->setText("Проверить ещё раз");
                return;
            }
            archive.remove();
            status->setText("Чанда " + release.version.toString() + " скачана и проверена.\n"
                            "Сохраните работу, закройте другие окна чанды и нажмите «Установить и перезапустить».");
            primary->setEnabled(true);
            primary->setText("Установить и перезапустить");
        });
        watcher->setFuture(QtConcurrent::run([dir = stage, info = release, path = archive.fileName()] {
            return prepare(path, QDir(dir->path()), info);
        }));
    }

    void restart() {
        const bool quit = qApp->quitOnLastWindowClosed();
        qApp->setQuitOnLastWindowClosed(false);
        settings->hide();
        const bool closed = window->close();
        qApp->setQuitOnLastWindowClosed(quit);
        if (closed) {
            const auto program = stage->filePath("payload/Chanda.exe");
            if (QProcess::startDetached(program, {"--apply-update", QString::number(QCoreApplication::applicationPid())})) {
                stage->setAutoRemove(false);
                qApp->quit();
                return;
            }
            window->show();
            reset("Не удалось запустить установку. Скачайте архив со страницы релизов.");
        }
        settings->open();
    }
};
}

QWidget *page(QDialog *settings, QWidget *window) {
    return new UpdatePage(settings, window);
}
}
