#include "ai_farm.hpp"
#include "ai_provider.hpp"
#include "project_context.hpp"
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QCoreApplication>
#include <QFutureWatcher>
#include <QtConcurrentRun>
#include <QFileDialog>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QSplitter>
#include <QTabWidget>
#include <QVBoxLayout>
#include <algorithm>

namespace {
QString modelFor(const AiProvider &p) {
    return QSettings(QSettings::IniFormat, QSettings::UserScope, "Listva", "Listva C++")
        .value("farm/models/" + p.name, p.defaultModel).toString();
}
}

AiFarm::AiFarm(const QString &folder, const QJsonObject &saved, QWidget *parent, QNetworkAccessManager *transport)
    : QWidget(parent), project(ProjectContext::root(folder)),
      network(transport ? transport : new QNetworkAccessManager(this)) {
    auto *layout = new QVBoxLayout(this);
    auto *providers = new QHBoxLayout;
    for (const auto &p : AiProvider::all()) {
        auto *box = new QCheckBox(p.name, this);
        box->setChecked(saved.contains("recipients") ? saved["recipients"].toArray().contains(p.name) : recipients.isEmpty());
        recipients.append(box);
        providers->addWidget(box);
    }
    auto *settings = new QPushButton("Подключения…", this);
    providers->addStretch();
    providers->addWidget(settings);
    connect(settings, &QPushButton::clicked, this, &AiFarm::configure);
    layout->addLayout(providers);

    auto *split = new QSplitter(Qt::Vertical, this);
    auto *inputs = new QWidget(split);
    auto *editor = new QVBoxLayout(inputs);
    editor->setContentsMargins(0, 0, 0, 0);
    auto *notes = new QHBoxLayout;
    notes->addWidget(new QLabel("Общий контекст", inputs));
    notes->addStretch();
    auto *load = new QPushButton("Из проекта…", inputs);
    auto *save = new QPushButton("Сохранить в проект…", inputs);
    save->setObjectName("farmSaveNote");
    notes->addWidget(load);
    notes->addWidget(save);
    editor->addLayout(notes);
    context = new QPlainTextEdit(saved["context"].toString(), inputs);
    context->setObjectName("farmContext");
    context->setPlaceholderText("Материалы для выбранных моделей");
    editor->addWidget(context, 2);
    editor->addWidget(new QLabel("Задача", inputs));
    task = new QPlainTextEdit(saved["task"].toString(), inputs);
    task->setObjectName("farmTask");
    task->setPlaceholderText("Что нужно сделать?");
    editor->addWidget(task, 1);
    answers = new QTabWidget(split);
    answers->setTabsClosable(true);
    answers->setObjectName("farmAnswers");
    split->addWidget(inputs);
    split->addWidget(answers);
    split->setStretchFactor(0, 1);
    split->setStretchFactor(1, 1);
    layout->addWidget(split, 1);
    auto *actions = new QHBoxLayout;
    useAnswer = new QPushButton("Продолжить с ответом", this);
    useAnswer->setObjectName("farmHandoff");
    toCodex = new QPushButton("В Codex…", this);
    toCodex->setObjectName("farmCodex");
    submit = new QPushButton("Спросить выбранных", this);
    submit->setObjectName("farmSend");
    stop = new QPushButton("Остановить", this);
    for (auto *button : {useAnswer, toCodex, stop, submit})
        actions->addWidget(button);
    layout->addLayout(actions);
    status = new QLabel(this);
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    layout->addWidget(status);
    connect(load, &QPushButton::clicked, this, &AiFarm::loadNotes);
    connect(save, &QPushButton::clicked, this, &AiFarm::saveNote);
    connect(submit, &QPushButton::clicked, this, &AiFarm::send);
    connect(stop, &QPushButton::clicked, this, [this] {
        const auto replies = pending;
        for (auto *reply : replies)
            reply->abort();
    });
    connect(useAnswer, &QPushButton::clicked, this, [this] {
        const auto chosen = results.at(answers->currentIndex()).toObject();
        context->setPlainText(chosen["input"].toString() + "\n\n" + chosen["label"].toString() +
                              "\n" + chosen["text"].toString());
        task->clear();
        task->setFocus();
        status->setText("Выберите модель и укажите следующий шаг.");
    });
    connect(toCodex, &QPushButton::clicked, this, [this] { emit codexRequested(project.path(), packet()); });
    connect(answers, &QTabWidget::tabCloseRequested, this, [this](int i) {
        auto *page = answers->widget(i);
        results.removeAt(i);
        answers->removeTab(i);
        page->deleteLater();
        updateControls();
    });
    connect(answers, &QTabWidget::currentChanged, this, &AiFarm::updateControls);
    for (auto *check : recipients)
        connect(check, &QCheckBox::toggled, this, &AiFarm::updateControls);
    connect(task, &QPlainTextEdit::textChanged, this, &AiFarm::updateControls);
    connect(context, &QPlainTextEdit::textChanged, this, &AiFarm::updateControls);
    for (const auto raw : saved["results"].toArray())
        addResult(raw.toObject());
    if (answers->count())
        answers->setCurrentIndex(qBound(0, saved["active"].toInt(), answers->count()-1));
    updateControls();
}

AiFarm::~AiFarm() {
    for (auto *reply : std::as_const(pending)) {
        disconnect(reply, nullptr, this, nullptr);
        reply->abort();
        reply->deleteLater();
    }
}

QString AiFarm::packet() const {
    const auto shared = context->toPlainText().trimmed();
    const auto prompt = task->toPlainText().trimmed();
    if (shared.isEmpty() || prompt.isEmpty())
        return shared + prompt;
    return shared + "\n\nЗадача\n" + prompt;
}

void AiFarm::updateControls() {
    const bool any = std::any_of(recipients.begin(), recipients.end(), [](auto *box) { return box->isChecked(); });
    submit->setEnabled(!busy() && any && !task->document()->isEmpty());
    stop->setEnabled(busy());
    const int i = answers->currentIndex();
    useAnswer->setEnabled(i >= 0 && i < results.size() && !results.at(i).toObject()["error"].toBool());
    toCodex->setEnabled(!task->document()->isEmpty() || !context->document()->isEmpty());
}

void AiFarm::configure() {
    QDialog dialog(this);
    dialog.setWindowTitle("Подключения ИИ");
    auto *grid = new QGridLayout(&dialog);
    grid->addWidget(new QLabel("Провайдер", &dialog), 0, 0);
    grid->addWidget(new QLabel("Модель", &dialog), 0, 1);
    grid->addWidget(new QLabel("Новый ключ API", &dialog), 0, 2);
    struct Fields { QLineEdit *model, *key; QCheckBox *forget; };
    QList<Fields> rows;
    for (const auto &p : AiProvider::all()) {
        const int row = int(rows.size()) + 1;
        auto *model = new QLineEdit(modelFor(p), &dialog);
        auto *key = new QLineEdit(&dialog);
        key->setEchoMode(QLineEdit::Password);
        key->setPlaceholderText(p.key().isEmpty() ? p.environment : QString("Ключ подключён"));
        auto *forget = new QCheckBox("Удалить ключ", &dialog);
        connect(forget, &QCheckBox::toggled, key, &QWidget::setDisabled);
        grid->addWidget(new QLabel(p.name, &dialog), row, 0);
        grid->addWidget(model, row, 1);
        grid->addWidget(key, row, 2);
        grid->addWidget(forget, row, 3);
        rows.append({model, key, forget});
    }
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    grid->addWidget(buttons, int(rows.size()) + 1, 0, 1, 4);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "Listva", "Listva C++");
        for (int i = 0; i < rows.size(); ++i) {
            const auto &p = AiProvider::all()[i];
            const auto &row = rows[i];
            const auto key = row.key->text().trimmed();
            if ((row.forget->isChecked() || !key.isEmpty()) && !p.setKey(row.forget->isChecked() ? QString{} : key)) {
                QMessageBox::warning(&dialog, "Подключения ИИ", "Не удалось изменить ключ для " + p.name);
                return;
            }
            const auto model = row.model->text().trimmed();
            prefs.setValue("farm/models/" + p.name, model.isEmpty() ? p.defaultModel : model);
        }
        dialog.accept();
    });
    dialog.exec();
}

void AiFarm::send() {
    if (busy() || task->toPlainText().trimmed().isEmpty())
        return;
    const auto input = packet();
    const auto &providers = AiProvider::all();
    for (int i = 0; i < recipients.size(); ++i)
        if (recipients[i]->isChecked() && providers[i].key().isEmpty()) {
            status->setText("Добавьте ключ для " + providers[i].name + " в «Подключения…» или задайте " + providers[i].environment);
            return;
        }
    for (int i = 0; i < recipients.size(); ++i) {
        if (!recipients[i]->isChecked())
            continue;
        const auto p = providers[i];
        const auto model = modelFor(p);
        auto *reply = network->post(p.request(p.key()), QJsonDocument(p.body(model, input)).toJson(QJsonDocument::Compact));
        pending.append(reply);
        connect(reply, &QNetworkReply::finished, this, [this, reply, p, model, input] {
            pending.removeOne(reply);
            const auto body = QJsonDocument::fromJson(reply->readAll()).object();
            const auto code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            auto answer = p.answer(body);
            bool failed = reply->error() != QNetworkReply::NoError || code >= 300 || answer.trimmed().isEmpty();
            if (reply->error() == QNetworkReply::OperationCanceledError)
                answer = "Запрос остановлен.";
            else if (failed) {
                // Provider error bodies can echo request data or fragments of credentials.
                answer = code == 401 || code == 403 ? "Проверьте ключ и доступ к модели." :
                         code == 429 ? "Достигнут лимит запросов или баланс исчерпан." :
                         code >= 300 ? QString("Провайдер вернул HTTP %1. Проверьте модель и параметры подключения.").arg(code) :
                         reply->error() ? reply->errorString() : QString("Провайдер вернул ответ без текста.");
            }
            addResult({{"label", p.name + " · " + model}, {"input", input}, {"text", answer}, {"error", failed}});
            status->setText(busy() ? QString("Осталось ответов: %1").arg(pending.size()) : QString("Запросы завершены."));
            reply->deleteLater();
            updateControls();
        });
    }
    status->setText(QString("Ожидаем ответов: %1").arg(pending.size()));
    updateControls();
}

void AiFarm::addResult(const QJsonObject &entry) {
    results.append(entry);
    auto *view = new QPlainTextEdit(entry["text"].toString(), answers);
    view->setReadOnly(true);
    const auto label = entry["label"].toString();
    answers->addTab(view, entry["error"].toBool() ? label + " · ошибка" : label);
}

QJsonObject AiFarm::state() const {
    QJsonArray selected;
    for (auto *box : recipients)
        if (box->isChecked())
            selected.append(box->text());
    return {{"kind", "farm"}, {"folder", project.path()}, {"context", context->toPlainText()}, {"task", task->toPlainText()},
            {"results", results}, {"active", answers->currentIndex()}, {"recipients", selected}};
}

void AiFarm::loadNotes() {
    const auto files = QFileDialog::getOpenFileNames(this, "Добавить контекст проекта", project.filePath("context"), "Markdown (*.md)");
    QStringList notes;
    for (const auto &path : files) {
        QString error;
        const auto note = ProjectContext::read(project, path, error);
        if (!error.isEmpty()) {
            status->setText(error);
            return;
        }
        notes.append(note.trimmed());
    }
    if (!notes.isEmpty())
        context->appendPlainText(notes.join("\n\n"));
}

void AiFarm::saveNote() {
    QDialog review(this);
    review.setWindowTitle("Контекст проекта");
    auto *layout = new QVBoxLayout(&review);
    layout->addWidget(new QLabel("Текст заметки для " + project.filePath("context"), &review));
    auto *edit = new QPlainTextEdit(packet(), &review);
    layout->addWidget(edit);
    auto *commit = new QCheckBox("Создать Git-коммит только с этой заметкой", &review);
    commit->setEnabled(project.exists(".git"));
    layout->addWidget(commit);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &review);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &review, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &review, &QDialog::reject);
    review.resize(560, 340);
    if (review.exec() != QDialog::Accepted || edit->toPlainText().trimmed().isEmpty())
        return;
    QString error;
    const auto path = ProjectContext::save(project, edit->toPlainText(), error);
    status->setText(error.isEmpty() ? "Сохранено: " + QDir::toNativeSeparators(path) : error);
    if (path.isEmpty() || !commit->isChecked())
        return;
    const auto file = project.relativeFilePath(path);
    auto *watcher = new QFutureWatcher<QString>(QCoreApplication::instance());
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, file] {
        const auto error = watcher->result();
        status->setText(error.isEmpty() ? "Создан Git-коммит: " + file : file + " сохранён. Ошибка Git: " + error);
    });
    connect(watcher, &QFutureWatcher<QString>::finished, watcher, &QObject::deleteLater);
    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, watcher, [watcher] { watcher->waitForFinished(); });
    status->setText("Git сохраняет " + file);
    watcher->setFuture(QtConcurrent::run([dir = project.path(), file]() -> QString {
        QProcess git;
        git.setWorkingDirectory(dir);
        const QList<QStringList> commands{{"add", "--", file}, {"commit", "--only", "-m", "Save project task context", "--", file}};
        for (const auto &args : commands) {
            git.start("git", args);
            if (!git.waitForFinished(-1))
                return git.errorString();
            if (git.exitStatus() != QProcess::NormalExit || git.exitCode() != 0) {
                const auto detail = QString::fromLocal8Bit(git.readAllStandardError()).trimmed().left(500);
                return detail.isEmpty() ? QString("Код завершения %1").arg(git.exitCode()) : detail;
            }
        }
        return {};
    }));
}
