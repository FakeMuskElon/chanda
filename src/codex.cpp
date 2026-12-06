#include "codex.hpp"

#include <QComboBox>
#include <QBuffer>
#include <QFile>
#include <QImageReader>
#include <QMimeData>
#include <QPixmap>
#include <QTemporaryDir>
#include <QToolButton>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileSystemModel>
#include <QFormLayout>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QSplitter>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTimer>
#include <QScopeGuard>
#include <QTreeView>
#include <QUrl>
#include <QVBoxLayout>
#include <utility>

#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <signal.h>
#include <unistd.h>
#endif

namespace {
QString executable() {
    const auto path = qEnvironmentVariable("LISTVA_CODEX_EXE");
    if (!path.isEmpty())
        return QFileInfo(path).isFile() ? path : QString{};
#ifdef Q_OS_WIN
    const auto found = QStandardPaths::findExecutable("codex.exe");
#else
    const auto found = QStandardPaths::findExecutable("codex");
#endif
    if (!found.isEmpty())
        return found;
#ifdef Q_OS_WIN
    const QDir extensions(QDir::home().filePath(".vscode/extensions"));
    for (const auto &info : extensions.entryInfoList({"openai.chatgpt-*"}, QDir::Dirs, QDir::Name | QDir::Reversed)) {
        const auto candidate = QDir(info.absoluteFilePath()).filePath("bin/windows-" +
            (QSysInfo::currentCpuArchitecture() == "arm64" ? QString("aarch64") : QString("x86_64")) + "/codex.exe");
        if (QFileInfo::exists(candidate))
            return candidate;
    }
    const QDir install(QDir(qEnvironmentVariable("LOCALAPPDATA")).filePath("OpenAI/Codex/bin"));
    for (const auto &info : install.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Time)) {
        const auto candidate = QDir(info.absoluteFilePath()).filePath("codex.exe");
        if (QFileInfo::exists(candidate))
            return candidate;
    }
#endif
    return {};
}

QString text(const QJsonObject &obj, const QString &key) { return obj.value(key).toString(); }

QString errorText(const QJsonObject &obj) { return text(obj["error"].toObject(), "message"); }

QString chatTitle(const QJsonObject &thread) {
    auto title = text(thread, "name");
    if (title.isEmpty())
        title = text(thread, "preview").simplified();
    if (title.isEmpty())
        title = "Чат Codex";
    return title.size() > 56 ? title.left(55) + "…" : title;
}


constexpr int maxAttachments = 6;
constexpr qsizetype maxAttachmentBytes = 12 * 1024 * 1024;
constexpr int maxImageEdge = 3840;

bool isImageFile(const QUrl &url) {
    static const QStringList extensions{"png", "jpg", "jpeg", "webp", "bmp", "gif", "tif", "tiff", "avif"};
    return url.isLocalFile() && extensions.contains(QFileInfo(url.toLocalFile()).suffix().toLower());
}

QImage readAttachment(const QString &path) {
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const auto size = reader.size();
    if (!size.isValid() || qint64(size.width()) * size.height() > 80'000'000)
        return {};
    if (size.width() > maxImageEdge || size.height() > maxImageEdge)
        reader.setScaledSize(size.scaled(maxImageEdge, maxImageEdge, Qt::KeepAspectRatio));
    return reader.read();
}

QString imageSummary(const QString &message, int count) {
    if (!count)
        return message;
    return message + (message.isEmpty() ? QString{} : QString("\n")) +
        QString("[Изображений: %1]").arg(count);
}

class PromptEdit final : public QPlainTextEdit {
public:
    using QPlainTextEdit::QPlainTextEdit;
    std::function<bool(const QMimeData &)> attach;

protected:
    bool canInsertFromMimeData(const QMimeData *data) const override {
        if (data->hasImage())
            return true;
        for (const auto &url : data->urls())
            if (isImageFile(url))
                return true;
        return QPlainTextEdit::canInsertFromMimeData(data);
    }

    void insertFromMimeData(const QMimeData *data) override {
        if (!attach(*data))
            QPlainTextEdit::insertFromMimeData(data);
    }
};

QSettings prefs() { return QSettings(QSettings::IniFormat, QSettings::UserScope, "Listva", "Listva C++"); }
} // namespace

Codex::Codex(const QString &folder, const QJsonObject &saved, QWidget *parent)
    : QWidget(parent), directory(folder), thread(text(saved, "thread")), transcript(saved["messages"].toArray()) {
    preferredModel = saved["model"].toString(prefs().value("codex/model").toString());
    preferredEffort = saved["effort"].toString(prefs().value("codex/effort").toString());

    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 3, 0, 0);
    auto *bar = new QHBoxLayout;
    model = new QComboBox(this);
    model->setAccessibleName("Модель");
    model->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    model->setMinimumContentsLength(12);
    effort = new QComboBox(this);
    effort->setAccessibleName("Усилие");
    access = new QComboBox(this);
    access->setAccessibleName("Доступ");
    access->addItem("Рабочая папка", false);
    access->addItem("Полный доступ", true);
    access->setCurrentIndex(1);
    connectButton = new QPushButton("Подключить", this);
    historyButton = new QPushButton("Чаты папки", this);
    auto *fresh = new QPushButton("Новый чат", this);
    bar->addWidget(new QLabel("Модель", this));
    bar->addWidget(model);
    bar->addWidget(new QLabel("Усилие", this));
    bar->addWidget(effort);
    bar->addWidget(access);
    bar->addStretch();
    bar->addWidget(historyButton);
    bar->addWidget(fresh);
    bar->addWidget(connectButton);
    outer->addLayout(bar);

    panes = new QSplitter(Qt::Horizontal, this);
    panes->setChildrenCollapsible(false);
    outer->addWidget(panes, 1);
    auto *tree = new QTreeView(panes);
    tree->setObjectName("codexFileTree");
    auto *fs = new QFileSystemModel(tree);
    fs->setOption(QFileSystemModel::DontUseCustomDirectoryIcons);
    fs->setReadOnly(true);
    tree->setModel(fs);
    tree->setRootIndex(fs->setRootPath(folder));
    tree->setHeaderHidden(true);
    for (int col = 1; col < 4; ++col)
        tree->hideColumn(col);
    connect(tree, &QTreeView::doubleClicked, this, [this, fs](const QModelIndex &index) {
        if (fs->isDir(index))
            return;
        const QString path = QDir(directory).relativeFilePath(fs->filePath(index));
        auto cursor = compose->textCursor();
        if (cursor.positionInBlock() && !cursor.block().text().at(cursor.positionInBlock() - 1).isSpace())
            cursor.insertText(" ");
        cursor.insertText(path.contains(' ') ? '"' + path + '"' : path);
        compose->setTextCursor(cursor);
        compose->setFocus();
    });
    auto *body = new QWidget(panes);
    auto *bodyLayout = new QVBoxLayout(body);
    bodyLayout->setContentsMargins(8, 0, 0, 0);
    auto *vertical = new QSplitter(Qt::Vertical, body);
    chat = new QTextBrowser(vertical);
    chat->setObjectName("codexTranscript");
    chat->setOpenLinks(false);
    activity = new QPlainTextEdit(vertical);
    activity->setObjectName("codexActivity");
    activity->setReadOnly(true);
    activity->setMaximumBlockCount(1200);
    activity->hide();
    vertical->setStretchFactor(0, 3);
    vertical->setStretchFactor(1, 1);
    bodyLayout->addWidget(vertical, 1);
    auto *row = new QHBoxLayout;
    status = new QLabel("Подключение к Codex…", body);
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    auto *work = new QPushButton("Ход работы", body);
    work->setCheckable(true);
    connect(work, &QPushButton::toggled, activity, &QPlainTextEdit::setVisible);
    row->addWidget(status, 1);
    row->addWidget(work);
    bodyLayout->addLayout(row);
    auto *prompt = new PromptEdit(body);
    prompt->attach = [this](const QMimeData &data) { return attachImages(data); };
    compose = prompt;
    compose->setObjectName("codexInput");
    compose->setMaximumHeight(100);
    compose->setPlaceholderText("Сообщение Codex · Ctrl+V или перетащите скриншот сюда");
    compose->setPlainText(text(saved, "draft"));
    compose->installEventFilter(this);
    bodyLayout->addWidget(compose);
    attachmentTray = new QWidget(body);
    attachmentTray->setObjectName("codexAttachments");
    auto *attachmentLayout = new QHBoxLayout(attachmentTray);
    attachmentLayout->setContentsMargins(0, 0, 0, 0);
    qsizetype bytes = 0;
    for (const auto item : saved["draftImages"].toArray()) {
        auto png = QByteArray::fromBase64(item.toString().toLatin1());
        bytes += png.size();
        if (bytes > maxAttachmentBytes || attachments.size() == maxAttachments)
            break;
        if (png.startsWith("\x89PNG\r\n\x1a\n"))
            attachments.append(std::move(png));
    }
    updateAttachments();
    bodyLayout->addWidget(attachmentTray);
    auto *actions = new QHBoxLayout;
    sendButton = new QPushButton("Отправить", body);
    stopButton = new QPushButton("Остановить", body);
    actions->addStretch();
    actions->addWidget(stopButton);
    actions->addWidget(sendButton);
    bodyLayout->addLayout(actions);
    panes->setStretchFactor(0, 0);
    panes->setStretchFactor(1, 1);
    panes->setSizes({saved["treeWidth"].toInt(205), 700});
    for (const auto item : transcript) {
        const auto record = item.toObject();
        const auto message = record["prompt"].toString(text(record, "text"));
        if (text(record, "role") == "Вы" && !message.trimmed().isEmpty())
            sent.append(message);
    }
    historyPosition = sent.size();

    connect(sendButton, &QPushButton::clicked, this, &Codex::send);
    connect(stopButton, &QPushButton::clicked, this, &Codex::stop);
    connect(connectButton, &QPushButton::clicked, this, [this] {
        if (!loginId.isEmpty()) {
            const auto cancel = std::exchange(loginId, QString{});
            request("account/login/cancel", {{"loginId", cancel}}, [this](const QJsonObject &, const QString &error) {
                setStatus(error.isEmpty() ? "Вход отменён." : error);
            });
        } else if (ready && !authorized)
            login();
        else if (!started)
            start();
    });
    connect(historyButton, &QPushButton::clicked, this, &Codex::showHistory);
    connect(fresh, &QPushButton::clicked, this, [this] { emit openConversation({}); });
    connect(model, &QComboBox::currentIndexChanged, this, &Codex::efforts);
    connect(effort, &QComboBox::currentIndexChanged, this, [this] {
        if (effort->currentIndex() >= 0)
            preferredEffort = effort->currentData().toString();
    });
    connect(&process, &QProcess::started, this, [this] {
#ifdef Q_OS_WIN
        jobHandle = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        const auto child = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE,
                                       static_cast<DWORD>(process.processId()));
        if (jobHandle && (!child || !SetInformationJobObject(jobHandle, JobObjectExtendedLimitInformation,
                &limits, sizeof(limits)) || !AssignProcessToJobObject(jobHandle, child))) {
            CloseHandle(jobHandle);
            jobHandle = nullptr;
        }
        if (child)
            CloseHandle(child);
#endif
        request("initialize", {{"clientInfo", QJsonObject{{"name", "chanda"}, {"title", "чанда"}, {"version", "1.0"}}},
            {"capabilities", QJsonObject{{"experimentalApi", true}}}},
            [this](const QJsonObject &, const QString &error) {
                if (!error.isEmpty()) {
                    setStatus(error);
                    activity->appendPlainText(error);
                    return;
                }
                write({{"method", "initialized"}});
                ready = true;
                checkAccount();
            });
    });
    connect(&process, &QProcess::readyReadStandardOutput, this, &Codex::read);
    connect(&process, &QProcess::readyReadStandardError, this, [this] {
        activity->appendPlainText(QString::fromUtf8(process.readAllStandardError()).trimmed());
    });
    connect(&process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            started = false;
            pending.clear();
            setStatus(process.errorString());
        }
    });
    connect(&process, &QProcess::finished, this, [this](int, QProcess::ExitStatus) {
        for (auto *dialog : findChildren<QDialog *>(QString{}, Qt::FindDirectChildrenOnly))
            dialog->reject();
#ifdef Q_OS_WIN
        if (jobHandle)
            CloseHandle(std::exchange(jobHandle, nullptr));
#endif
        started = ready = running = stopping = authorized = resumed = reading = false;
        currentItem.clear();
        turn.clear();
        imageFiles.reset();
        loginId.clear();
        pending.clear();
        if (!currentText.isEmpty())
            addMessage("Кодекс", std::exchange(currentText, QString{}));
        render();
        setStatus("Сеанс Codex завершён. Можно подключиться снова.");
    });
#ifdef Q_OS_WIN
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *args) {
        args->flags |= CREATE_NO_WINDOW;
    });
#else
    process.setChildProcessModifier([] { ::setsid(); });
#endif
    streaming = new QTimer(this);
    streaming->setSingleShot(true);
    streaming->setInterval(45);
    connect(streaming, &QTimer::timeout, this, &Codex::render);
    render();
    updateControls();
}

Codex::~Codex() {
#ifdef Q_OS_WIN
    const auto ownedJob = qScopeGuard([this] { if (jobHandle) CloseHandle(jobHandle); });
#endif
    if (process.state() == QProcess::NotRunning)
        return;
    disconnect(&process, nullptr, this, nullptr);
    if (!thread.isEmpty() && !turn.isEmpty()) {
        write({{"id", ++nextId}, {"method", "turn/interrupt"},
               {"params", QJsonObject{{"threadId", thread}, {"turnId", turn}}}});
        process.waitForBytesWritten(100);
    }
    process.closeWriteChannel();
    if (process.waitForFinished(250))
        return;
#ifndef Q_OS_WIN
    const auto pid = process.processId();
    if (pid > 1)
        ::kill(-static_cast<pid_t>(pid), SIGTERM);
#endif
    process.kill();
    process.waitForFinished(500);
}

QJsonObject Codex::state() const {
    auto history = transcript;
    if (!currentText.isEmpty())
        history.append(QJsonObject{{"role", "Кодекс"}, {"text", currentText}});
    QJsonArray draftImages;
    for (const auto &png : attachments)
        draftImages.append(QString::fromLatin1(png.toBase64()));
    return {{"kind", "codex"}, {"folder", directory}, {"thread", thread},
        {"draft", compose->toPlainText()}, {"draftImages", draftImages}, {"messages", history},
        {"model", preferredModel}, {"effort", preferredEffort},
        {"treeWidth", panes->sizes().value(0, 205)}};
}

bool Codex::eventFilter(QObject *watched, QEvent *event) {
    if (watched != compose || event->type() != QEvent::KeyPress)
        return QWidget::eventFilter(watched, event);
    auto *key = static_cast<QKeyEvent *>(event);
    if ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) && !(key->modifiers() & Qt::ShiftModifier)) {
        send();
        return true;
    }
    if (sent.isEmpty() || key->modifiers() != Qt::NoModifier || (key->key() != Qt::Key_Up && key->key() != Qt::Key_Down))
        return false;
    if (historyPosition == sent.size() && (key->key() != Qt::Key_Up || !compose->toPlainText().isEmpty()))
        return false;
    if (historyPosition == sent.size())
        draft = compose->toPlainText();
    historyPosition = qBound(0, historyPosition + (key->key() == Qt::Key_Up ? -1 : 1), int(sent.size()));
    compose->setPlainText(historyPosition == sent.size() ? draft : sent.at(historyPosition));
    compose->moveCursor(QTextCursor::End);
    return true;
}

void Codex::activate() {
    if (!started)
        start();
}

void Codex::start() {
    const auto program = executable();
    if (program.isEmpty()) {
        setStatus("Codex не найден. Укажите LISTVA_CODEX_EXE или добавьте Codex CLI в PATH.");
        return;
    }
    started = true;
    input.clear();
    process.setWorkingDirectory(directory);
    process.start(program, {"app-server"});
    setStatus("Подключение к Codex…");
}
void Codex::checkAccount() {
    request("account/read", {{"refreshToken", false}}, [this](const QJsonObject &reply, const QString &error) {
        if (!error.isEmpty()) {
            setStatus(error);
            return;
        }
        authorized = reply["account"].isObject() || !reply["requiresOpenaiAuth"].toBool(true);
        setStatus(authorized ? "Codex готов." : "Войдите через ChatGPT, чтобы начать.");
        if (authorized) {
            modelList = {};
            models();
            if (!thread.isEmpty())
                readThread();
            if (historyPending) {
                historyPending = false;
                showHistory();
            }
        }
    });
}

void Codex::models(const QString &cursor) {
    QJsonObject params{{"limit", 100}, {"includeHidden", false}};
    if (!cursor.isEmpty())
        params["cursor"] = cursor;
    request("model/list", params, [this](const QJsonObject &reply, const QString &error) {
        if (!error.isEmpty()) {
            activity->appendPlainText(error);
            return;
        }
        for (const auto item : reply["data"].toArray())
            modelList.append(item);
        const auto next = text(reply, "nextCursor");
        if (!next.isEmpty()) {
            models(next);
            return;
        }
        const QSignalBlocker pause(model);
        model->clear();
        int fallback = 0;
        for (const auto entry : modelList) {
            const auto object = entry.toObject();
            model->addItem(object["displayName"].toString(text(object, "model")), text(object, "model"));
            if (object["isDefault"].toBool())
                fallback = model->count() - 1;
        }
        const int chosen = model->findData(preferredModel);
        model->setCurrentIndex(chosen < 0 ? fallback : chosen);
        efforts();
    });
}

void Codex::efforts() {
    if (model->currentIndex() < 0)
        return;
    preferredModel = model->currentData().toString();
    const auto item = modelList.at(model->currentIndex()).toObject();
    const QSignalBlocker pause(effort);
    effort->clear();
    for (const auto info : item["supportedReasoningEfforts"].toArray()) {
        const auto name = text(info.toObject(), "reasoningEffort");
        effort->addItem(name, name);
    }
    const int selected = effort->findData(preferredEffort);
    const int fallback = effort->findData(item["defaultReasoningEffort"].toString());
    effort->setCurrentIndex(selected >= 0 ? selected : qMax(0, fallback));
    preferredEffort = effort->currentData().toString();
}

void Codex::login() {
    connectButton->setEnabled(false);
    request("account/login/start", {{"type", "chatgpt"}}, [this](const QJsonObject &reply, const QString &error) {
        if (!error.isEmpty()) {
            setStatus(error);
            return;
        }
        loginId = text(reply, "loginId");
        const QUrl url(text(reply, "authUrl"));
        if (url.scheme() != "https" || !QDesktopServices::openUrl(url)) {
            setStatus("Не удалось открыть страницу входа.");
            return;
        }
        setStatus("Завершите вход в браузере.");
    });
}

void Codex::write(const QJsonObject &data) {
    if (process.state() == QProcess::Running)
        process.write(QJsonDocument(data).toJson(QJsonDocument::Compact) + '\n');
}

void Codex::request(const QString &method, const QJsonObject &params, Reply callback) {
    if (process.state() != QProcess::Running) {
        callback({}, "Codex отключён.");
        return;
    }
    const int id = ++nextId;
    pending.insert(id, std::move(callback));
    write({{"id", id}, {"method", method}, {"params", params}});
}

void Codex::read() {
    input += process.readAllStandardOutput();
    qsizetype start = 0;
    while (true) {
        const auto end = input.indexOf('\n', start);
        if (end < 0)
            break;
        const auto parsed = QJsonDocument::fromJson(input.sliced(start, end - start));
        start = end + 1;
        if (parsed.isObject())
            packet(parsed.object());
    }
    input.remove(0, start);
}

void Codex::packet(const QJsonObject &data) {
    const auto method = text(data, "method");
    const auto id = data.value("id");
    if (!method.isEmpty()) {
        if (!id.isUndefined() && !id.isNull())
            serverRequest(method, data["params"].toObject(), id);
        else
            notification(method, data["params"].toObject());
    } else {
        const auto callback = pending.take(id.toInt(-1));
        if (callback)
            callback(data["result"].toObject(), errorText(data));
    }
}

bool Codex::attachImages(const QMimeData &data) {
    if (data.hasImage()) {
        const QVariant value = data.imageData();
        auto image = qvariant_cast<QImage>(value);
        if (image.isNull() && value.canConvert<QPixmap>())
            image = qvariant_cast<QPixmap>(value).toImage();
        addImage(std::move(image));
        return true;
    }
    bool handled = false;
    for (const auto &url : data.urls()) {
        if (!isImageFile(url))
            continue;
        handled = true;
        if (attachments.size() == maxAttachments) {
            setStatus(QString("Можно прикрепить до %1 изображений.").arg(maxAttachments));
            break;
        }
        addImage(readAttachment(url.toLocalFile()));
    }
    return handled;
}

void Codex::addImage(QImage image) {
    if (image.isNull()) {
        setStatus("Не удалось прочитать изображение.");
        return;
    }
    if (attachments.size() == maxAttachments) {
        setStatus(QString("Можно прикрепить до %1 изображений.").arg(maxAttachments));
        return;
    }
    if (image.width() > maxImageEdge || image.height() > maxImageEdge)
        image = image.scaled(maxImageEdge, maxImageEdge, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QByteArray png;
    QBuffer buffer(&png);
    if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "PNG")) {
        setStatus("Не удалось подготовить изображение.");
        return;
    }
    qsizetype bytes = png.size();
    for (const auto &current : attachments)
        bytes += current.size();
    if (bytes > maxAttachmentBytes) {
        setStatus("Суммарный размер изображений превышает 12 МиБ.");
        return;
    }
    attachments.append(std::move(png));
    updateAttachments();
}

void Codex::updateAttachments() {
    auto *layout = qobject_cast<QHBoxLayout *>(attachmentTray->layout());
    while (auto *item = layout->takeAt(0)) {
        if (auto *widget = item->widget()) {
            widget->hide();
            widget->deleteLater();
        }
        delete item;
    }
    for (qsizetype i = 0; i < attachments.size(); ++i) {
        auto *remove = new QToolButton(attachmentTray);
        remove->setText("×");
        remove->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        const auto thumb = QImage::fromData(attachments.at(i), "PNG").scaled(62, 39,
            Qt::KeepAspectRatio, Qt::SmoothTransformation);
        remove->setIcon(QIcon(QPixmap::fromImage(thumb)));
        remove->setIconSize(QSize(62, 39));
        const auto label = QString("Удалить изображение %1").arg(i + 1);
        remove->setAccessibleName(label);
        remove->setToolTip(label);
        connect(remove, &QToolButton::clicked, this, [this, i] {
            attachments.removeAt(i);
            updateAttachments();
            compose->setFocus();
        });
        layout->addWidget(remove);
    }
    layout->addStretch();
    attachmentTray->setVisible(!attachments.isEmpty());
}

void Codex::send() {
    if (!authorized || running || reading)
        return;
    const auto message = compose->toPlainText();
    if (message.trimmed().isEmpty() && attachments.isEmpty())
        return;
    QJsonArray content;
    if (!message.trimmed().isEmpty())
        content.append(QJsonObject{{"type", "text"}, {"text", message}});
    if (!attachments.isEmpty()) {
        auto files = std::make_unique<QTemporaryDir>(QDir::temp().filePath("chanda-images-XXXXXX"));
        if (!files->isValid()) {
            setStatus("Не удалось создать папку для вложений. " + files->errorString());
            return;
        }
        for (qsizetype i = 0; i < attachments.size(); ++i) {
            QFile file(files->filePath(QString("image-%1.png").arg(i + 1)));
            if (!file.open(QIODevice::WriteOnly) || file.write(attachments.at(i)) != attachments.at(i).size()
                    || !file.flush()) {
                setStatus("Не удалось сохранить вложение. " + file.errorString());
                return;
            }
            content.append(QJsonObject{{"type", "localImage"}, {"path", file.fileName()}});
        }
        imageFiles = std::move(files);
    }
    const auto shown = imageSummary(message, attachments.size());
    compose->clear();
    attachments.clear();
    updateAttachments();
    if (!message.trimmed().isEmpty())
        sent.append(message);
    historyPosition = sent.size();
    activity->clear();
    commandContext.clear();
    transcript.append(QJsonObject{{"role", "Вы"}, {"text", shown}, {"prompt", message}});
    render();
    running = true;
    stopping = false;
    setStatus("Codex готовит ответ…");
    auto settings = prefs();
    settings.setValue("codex/model", preferredModel);
    settings.setValue("codex/effort", preferredEffort);
    if (resumed) {
        startTurn(content);
        return;
    }
    const bool full = access->currentData().toBool();
    QJsonObject params{{"cwd", directory}, {"approvalPolicy", full ? "never" : "on-request"},
                       {"sandbox", full ? "danger-full-access" : "workspace-write"}, {"approvalsReviewer", "user"}};
    if (!preferredModel.isEmpty())
        params["model"] = preferredModel;
    if (!thread.isEmpty()) {
        params["threadId"] = thread;
        params["excludeTurns"] = true;
    }
    request(thread.isEmpty() ? "thread/start" : "thread/resume", params,
        [this, content](const QJsonObject &reply, const QString &error) {
            if (!error.isEmpty()) {
                imageFiles.reset();
                running = stopping = false;
                setStatus(error);
                return;
            }
            thread = text(reply["thread"].toObject(), "id");
            resumed = !thread.isEmpty();
            if (!resumed || stopping) {
                imageFiles.reset();
                running = stopping = false;
                setStatus(resumed ? "Запрос остановлен." : "Codex не вернул идентификатор чата.");
                return;
            }
            startTurn(content);
        });
}

void Codex::startTurn(const QJsonArray &content) {
    const bool full = access->currentData().toBool();
    QJsonObject policy{{"type", full ? "dangerFullAccess" : "workspaceWrite"}};
    if (!full)
        policy["writableRoots"] = QJsonArray{directory};
    QJsonObject params{{"threadId", thread}, {"cwd", directory}, {"sandboxPolicy", policy},
        {"approvalPolicy", full ? "never" : "on-request"}, {"approvalsReviewer", "user"},
        {"input", content}};
    if (!preferredModel.isEmpty())
        params["model"] = preferredModel;
    if (!preferredEffort.isEmpty())
        params["effort"] = preferredEffort;
    request("turn/start", params, [this](const QJsonObject &reply, const QString &error) {
        if (!error.isEmpty()) {
            imageFiles.reset();
            running = stopping = false;
            setStatus(error);
            return;
        }
        if (running) {
            turn = text(reply["turn"].toObject(), "id");
            if (stopping)
                stop();
        }
    });
}

void Codex::stop() {
    if (!running)
        return;
    stopping = true;
    setStatus("Остановка…");
    if (turn.isEmpty())
        return;
    request("turn/interrupt", {{"threadId", thread}, {"turnId", turn}},
        [this](const QJsonObject &, const QString &error) {
            if (!error.isEmpty() && running) {
                stopping = false;
                setStatus(error);
            }
        });
}

void Codex::notification(const QString &method, const QJsonObject &data) {
    if (method == "account/login/completed") {
        loginId.clear();
        if (data["success"].toBool())
            checkAccount();
        else
            setStatus("Вход не выполнен. " + text(data, "error"));
        return;
    }
    const auto tid = text(data, "threadId");
    if (!tid.isEmpty() && tid != thread)
        return;
    if (method == "item/agentMessage/delta") {
        const auto item = text(data, "itemId");
        if (currentItem != item && !currentText.isEmpty())
            addMessage("Кодекс", std::exchange(currentText, QString{}));
        currentItem = item;
        currentText += text(data, "delta");
        if (!streaming->isActive())
            streaming->start();
    } else if (method == "item/started" || method == "item/completed") {
        const auto item = data["item"].toObject();
        const auto type = text(item, "type");
        if (type == "agentMessage" && method == "item/completed") {
            if (currentItem == text(item, "id")) {
                currentItem.clear();
                currentText.clear();
            }
            addMessage("Кодекс", text(item, "text"));
        } else if (type == "commandExecution" && method == "item/started") {
            const auto command = text(item, "command");
            commandContext.insert(text(item, "id"), command);
            activity->appendPlainText(command);
            setStatus("Codex выполняет команду…");
        } else if (type == "fileChange" && method == "item/completed") {
            for (const auto change : item["changes"].toArray())
                activity->appendPlainText("Изменён файл: " + text(change.toObject(), "path"));
        } else if (type == "plan" && method == "item/completed") {
            activity->appendPlainText(text(item, "text"));
        }
    } else if (method == "item/commandExecution/outputDelta" || method == "item/reasoning/summaryTextDelta") {
        auto cursor = activity->textCursor();
        cursor.movePosition(QTextCursor::End);
        cursor.insertText(text(data, "delta"));
        activity->setTextCursor(cursor);
    } else if (method == "turn/completed") {
        if (!currentText.isEmpty())
            addMessage("Кодекс", std::exchange(currentText, QString{}));
        currentItem.clear();
        turn.clear();
        imageFiles.reset();
        running = stopping = false;
        const auto completed = data["turn"].toObject();
        const auto outcome = text(completed, "status");
        setStatus(outcome == "interrupted" ? "Запрос остановлен." :
                    outcome == "failed" ? "Ответ не завершён. " + errorText(completed) : "Codex готов.");
    } else if (method == "turn/started" && running) {
        turn = text(data["turn"].toObject(), "id");
    } else if (method == "serverRequest/resolved") {
        const auto id = data["requestId"];
        if (auto *dialog = requests.take(id.isString() ? id.toString() : QString::number(id.toInteger()))) {
            dialog->blockSignals(true);
            dialog->close();
        }
    } else if (method == "thread/name/updated") {
        const auto name = text(data, "threadName");
        if (!name.isEmpty())
            emit titleChanged("Кодекс · " + name.left(42));
    }
}
void Codex::serverRequest(const QString &method, const QJsonObject &p, const QJsonValue &id) {
    const auto reply = [this, id](const QJsonObject &result) { write({{"id", id}, {"result", result}}); };
    const auto track = [this, id](QDialog *dialog) {
        requests.insert(id.isString() ? id.toString() : QString::number(id.toInteger()), dialog);
        connect(dialog, &QDialog::finished, this, [this, id] {
            requests.remove(id.isString() ? id.toString() : QString::number(id.toInteger()));
        });
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->show();
    };
    if (method == "item/tool/requestUserInput") {
        auto *dialog = new QDialog(this);
        dialog->setWindowTitle("Вопрос Codex");
        auto *form = new QFormLayout(dialog);
        QList<QPair<QString, QComboBox *>> fields;
        for (const auto raw : p["questions"].toArray()) {
            const auto question = raw.toObject();
            auto *label = new QLabel(text(question, "question"), dialog);
            label->setTextFormat(Qt::PlainText);
            label->setWordWrap(true);
            auto *field = new QComboBox(dialog);
            field->setEditable(true);
            for (const auto option : question["options"].toArray())
                field->addItem(text(option.toObject(), "label"));
            field->setCurrentIndex(-1);
            if (question["isSecret"].toBool())
                field->lineEdit()->setEchoMode(QLineEdit::Password);
            form->addRow(label, field);
            fields.append({text(question, "id"), field});
        }
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
        form->addRow(buttons);
        connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
        connect(dialog, &QDialog::finished, this, [reply, fields](int result) {
            QJsonObject answers;
            if (result == QDialog::Accepted)
                for (const auto &[key, field] : fields)
                    answers[key] = QJsonObject{{"answers", QJsonArray{field->currentText()}}};
            reply({{"answers", answers}});
        });
        dialog->resize(520, dialog->sizeHint().height());
        track(dialog);
        return;
    }
    const bool permissions = method == "item/permissions/requestApproval";
    const bool command = method == "item/commandExecution/requestApproval";
    if (!permissions && !command && method != "item/fileChange/requestApproval") {
        write({{"id", id}, {"error", QJsonObject{{"code", -32601}, {"message", "Unsupported server request"}}}});
        return;
    }
    QString detail = text(p, "reason");
    if (command) {
        const auto network = p["networkApprovalContext"].toObject();
        if (!network.isEmpty())
            detail += "\n" + text(network, "protocol") + " · " + text(network, "host");
        else
            detail += "\n" + p["command"].toString(commandContext.value(text(p, "itemId"))) + "\n" + text(p, "cwd");
        if (p["additionalPermissions"].isObject())
            detail += "\n" + QString::fromUtf8(QJsonDocument(p["additionalPermissions"].toObject()).toJson());
    } else if (permissions)
        detail += "\n" + QString::fromUtf8(QJsonDocument(p["permissions"].toObject()).toJson());
    else
        detail += "\n" + text(p, "grantRoot");
    const auto decisions = p["availableDecisions"].toArray();
    const bool allow = decisions.isEmpty() || decisions.contains("accept");
    auto *box = new QMessageBox(QMessageBox::Question, "Запрос Codex",
        permissions ? "Предоставить доступ на этот ход?" :
            command ? "Разрешить выполнить команду один раз?" : "Разрешить изменение файлов один раз?",
        QMessageBox::No | (allow ? QMessageBox::Yes : QMessageBox::NoButton), this);
    box->setTextFormat(Qt::PlainText);
    box->setInformativeText(detail.trimmed());
    box->setDefaultButton(QMessageBox::No);
    connect(box, &QMessageBox::finished, this, [reply, permissions, p](int result) {
        const bool ok = result == QMessageBox::Yes;
        if (permissions)
            reply({{"permissions", ok ? p["permissions"].toObject() : QJsonObject{}}, {"scope", "turn"}});
        else
            reply({{"decision", ok ? "accept" : "decline"}});
    });
    setStatus("Codex ждёт решения.");
    track(box);
}

void Codex::readThread() {
    reading = true;
    setStatus("Чтение переписки…");
    request("thread/read", {{"threadId", thread}, {"includeTurns", false}},
        [this](const QJsonObject &reply, const QString &error) {
            if (!error.isEmpty()) {
                reading = false;
                setStatus(error);
                return;
            }
            const auto info = reply["thread"].toObject();
            if (text(info, "id") != thread || QDir(text(info, "cwd")) != QDir(directory)) {
                reading = false;
                thread.clear();
                setStatus("Чат недоступен в текущей папке.");
                return;
            }
            emit titleChanged("Кодекс · " + chatTitle(info));
            if (text(info, "historyMode") == "paginated") {
                historyCursors.clear();
                readPage({});
                return;
            }
            request("thread/read", {{"threadId", thread}, {"includeTurns", true}},
                [this](const QJsonObject &data, const QString &failure) {
                    if (!failure.isEmpty()) {
                        historyCursors.clear();
                        readPage({});
                        return;
                    }
                    sent.clear();
                    transcript = {};
                    restoreMessages(data["thread"].toObject()["turns"].toArray());
                    reading = false;
                    setStatus("Codex готов.");
                });
        });
}

void Codex::readPage(const QString &cursor) {
    QJsonObject params{{"threadId", thread}, {"limit", 8}, {"sortDirection", "asc"}, {"itemsView", "full"}};
    if (!cursor.isEmpty())
        params["cursor"] = cursor;
    request("thread/turns/list", params, [this, cursor](const QJsonObject &result, const QString &error) {
        if (!error.isEmpty()) {
            reading = false;
            setStatus(error);
            return;
        }
        if (cursor.isEmpty()) {
            sent.clear();
            transcript = {};
        }
        restoreMessages(result["data"].toArray());
        const auto next = text(result, "nextCursor");
        if (!next.isEmpty() && !historyCursors.contains(next)) {
            historyCursors.insert(next);
            readPage(next);
            return;
        }
        reading = false;
        setStatus(next.isEmpty() ? "Codex готов." : "Codex вернул повторную страницу истории.");
    });
}

void Codex::restoreMessages(const QJsonArray &turns) {
    for (const auto t : turns) {
        for (const auto raw : t.toObject()["items"].toArray()) {
            const auto item = raw.toObject();
            const auto type = text(item, "type");
            if (type == "userMessage") {
                QStringList content;
                int images = 0;
                for (const auto part : item["content"].toArray()) {
                    const auto input = part.toObject();
                    const auto kind = text(input, "type");
                    const auto line = text(input, "text");
                    if (!line.isEmpty())
                        content.append(line);
                    if (kind == "image" || kind == "localImage")
                        ++images;
                }
                const auto message = content.join('\n');
                if (!message.isEmpty())
                    sent.append(message);
                if (!message.isEmpty() || images)
                    transcript.append(QJsonObject{{"role", "Вы"}, {"text", imageSummary(message, images)}, {"prompt", message}});
            } else if (type == "agentMessage") {
                const auto line = text(item, "text");
                if (!line.isEmpty())
                    transcript.append(QJsonObject{{"role", "Кодекс"}, {"text", line}});
            }
        }
    }
    historyPosition = sent.size();
    render();
}

void Codex::showHistory() {
    if (!authorized) {
        historyPending = true;
        activate();
        return;
    }
    loadHistory({}, {});
}

void Codex::loadHistory(QJsonArray items, const QString &cursor) {
    QJsonObject params{{"cwd", directory}, {"limit", 50}, {"sortKey", "updated_at"}, {"archived", false},
                       {"sourceKinds", QJsonArray{"appServer", "vscode", "cli", "exec", "unknown"}}};
    if (!cursor.isEmpty())
        params["cursor"] = cursor;
    request("thread/list", params, [this, items](const QJsonObject &reply, const QString &error) mutable {
        if (!error.isEmpty()) {
            setStatus(error);
            return;
        }
        for (const auto t : reply["data"].toArray()) {
            const QString cwd = QDir::cleanPath(QDir::fromNativeSeparators(text(t.toObject(), "cwd")));
#ifdef Q_OS_WIN
            const bool same = cwd.compare(directory, Qt::CaseInsensitive) == 0;
#else
            const bool same = cwd == directory;
#endif
            if (same)
                items.append(t);
        }
        const auto next = text(reply, "nextCursor");
        auto *dialog = new QDialog(this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setWindowTitle("Чаты папки");
        dialog->resize(570, 380);
        auto *layout = new QVBoxLayout(dialog);
        auto *label = new QLabel(directory, dialog);
        label->setTextFormat(Qt::PlainText);
        layout->addWidget(label);
        auto *list = new QListWidget(dialog);
        layout->addWidget(list, 1);
        for (const auto row : items) {
            const auto chat = row.toObject();
            const auto stamp = chat["updatedAt"].toInteger();
            auto *item = new QListWidgetItem(chatTitle(chat) + (stamp
                ? "\n" + QDateTime::fromSecsSinceEpoch(stamp).toString("dd.MM.yyyy HH:mm") : QString{}), list);
            item->setData(Qt::UserRole, text(chat, "id"));
        }
        if (items.isEmpty())
            layout->addWidget(new QLabel("В этой папке пока нет сохранённых чатов.", dialog));
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
        auto *fresh = buttons->addButton("Новый чат", QDialogButtonBox::ActionRole);
        auto *open = buttons->addButton("Открыть", QDialogButtonBox::ActionRole);
        open->setEnabled(false);
        connect(list, &QListWidget::currentItemChanged, dialog,
            [open](QListWidgetItem *item) { open->setEnabled(item != nullptr); });
        if (!next.isEmpty()) {
            auto *more = buttons->addButton("Загрузить ещё", QDialogButtonBox::ActionRole);
            connect(more, &QPushButton::clicked, dialog, [this, dialog, items, next] {
                dialog->close();
                loadHistory(items, next);
            });
        }
        connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
        connect(fresh, &QPushButton::clicked, dialog, [this, dialog] {
            dialog->accept();
            if (!thread.isEmpty() || running)
                emit openConversation({});
            else
                compose->setFocus();
        });
        const auto pick = [this, dialog, list] {
            if (const auto *item = list->currentItem()) {
                const auto id = item->data(Qt::UserRole).toString();
                dialog->accept();
                if (id.isEmpty() || id == thread)
                    return;
                if (thread.isEmpty() && !running && transcript.isEmpty()) {
                    thread = id;
                    readThread();
                } else {
                    emit openConversation(id);
                }
            }
        };
        connect(list, &QListWidget::itemDoubleClicked, dialog, pick);
        connect(open, &QPushButton::clicked, dialog, pick);
        layout->addWidget(buttons);
        dialog->show();
    });
}

void Codex::addMessage(const QString &role, const QString &message) {
    if (!message.isEmpty())
        transcript.append(QJsonObject{{"role", role}, {"text", message}});
    render();
}

void Codex::render() {
    auto *scroll = chat->verticalScrollBar();
    const int position = scroll->value();
    const bool bottom = position >= scroll->maximum() - 8;
    QString html;
    const auto put = [&html](const QString &role, const QString &message) {
        html += "<p><b>" + role.toHtmlEscaped() + "</b></p><p style='white-space:pre-wrap'>" +
            message.toHtmlEscaped().replace('\n', "<br>") + "</p>";
    };
    for (const auto item : transcript)
        put(text(item.toObject(), "role"), text(item.toObject(), "text"));
    if (!currentText.isEmpty())
        put("Кодекс", currentText);
    chat->setHtml(html);
    scroll->setValue(bottom ? scroll->maximum() : position);
}

void Codex::updateControls() {
    connectButton->setVisible(!authorized);
    connectButton->setEnabled(!started || ready);
    connectButton->setText(!loginId.isEmpty() ? "Отменить вход" :
                           ready ? "Войти через ChatGPT" : "Подключить");
    sendButton->setEnabled(authorized && !running && !reading);
    stopButton->setEnabled(running && !stopping);
    historyButton->setEnabled(authorized);
    access->setEnabled(!running);
    model->setEnabled(!running);
    effort->setEnabled(!running);
}

void Codex::setStatus(const QString &message) {
    status->setText(message);
    updateControls();
}