#include "context_dialog.hpp"
#include "codex_source.hpp"
#include "project_context.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCryptographicHash>
#include <QFileDialog>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QSplitter>
#include <QVBoxLayout>

namespace {
QSettings settings() { return QSettings(QSettings::IniFormat, QSettings::UserScope, "Listva", "Listva C++"); }
}

ContextDialog::ContextDialog(const QString &folder, const QString &excerpt, bool canAttach, QWidget *parent)
    : QDialog(parent) {
    auto path = QDir(folder).canonicalPath();
    if (path.isEmpty())
        path = QDir(folder).absolutePath();
#ifdef Q_OS_WIN
    path = path.toCaseFolded();
#endif
    const auto id = QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha256).toHex();
    key = "contextFolders/" + QString::fromLatin1(id);
    setWindowTitle("Контекст папки · " + QDir::toNativeSeparators(folder));
    resize(800, 500);
    auto *layout = new QVBoxLayout(this);
    auto *top = new QHBoxLayout;
    local = new QCheckBox("Локальный контекст", this);
    local->setObjectName("contextLocal");
    local->setChecked(settings().value(key + "/local", true).toBool());
    local->setToolTip("Сохранять заметки этой папки только в локальных данных Чанды. "
                      "Сообщения, которые вы отправляете в Codex, обрабатывает подключённая модель.");
    auto *shared = new QPushButton("Выбрать папку синхронизации…", this);
    shared->setVisible(!local->isChecked());
    auto *reload = new QPushButton("Обновить", this);
    top->addWidget(local);
    top->addWidget(shared);
    top->addStretch();
    top->addWidget(reload);
    layout->addLayout(top);
    location = new QLabel(this);
    location->setTextFormat(Qt::PlainText);
    location->setWordWrap(true);
    location->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(location);
    auto *split = new QSplitter(this);
    notes = new QListWidget(split);
    notes->setObjectName("contextNotes");
    notes->setWordWrap(true);
    notes->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    notes->setResizeMode(QListView::Adjust);
    notes->setSpacing(3);
    editor = new QPlainTextEdit(split);
    editor->setObjectName("contextText");
    editor->setPlainText(excerpt);
    editor->setPlaceholderText("Выберите заметку слева или запишите решения и следующие шаги…");
    split->setSizes({235, 510});
    layout->addWidget(split, 1);
    auto *hint = new QLabel("Сохраняется только текст справа. Изменения создают новую заметку. "
                           "В ChatGPT вставьте скопированный текст вручную.", this);
    hint->setWordWrap(true);
    layout->addWidget(hint);
    auto *actions = new QHBoxLayout;
    save = new QPushButton("Сохранить заметку", this);
    save->setObjectName("contextSave");
    auto *attach = new QPushButton("Приложить к запросу", this);
    attach->setObjectName("contextAttach");
    attach->setEnabled(canAttach);
    if (!canAttach)
        attach->setToolTip("Дождитесь окончания ответа и уберите предыдущий источник.");
    auto *copy = new QPushButton("Копировать для ChatGPT", this);
    copy->setObjectName("contextCopy");
    actions->addWidget(save);
    actions->addWidget(attach);
    actions->addWidget(copy);
    actions->addStretch();
    auto *close = new QPushButton("Закрыть", this);
    actions->addWidget(close);
    layout->addLayout(actions);
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    connect(local, &QCheckBox::toggled, this, [this, shared](bool checked) {
        settings().setValue(key + "/local", checked);
        shared->setVisible(!checked);
        refresh();
    });
    connect(shared, &QPushButton::clicked, this, [this] {
        const auto dir = QFileDialog::getExistingDirectory(this, "Выберите папку проекта в облачном диске");
        if (!dir.isEmpty())
            selectStorage(dir);
    });
    connect(reload, &QPushButton::clicked, this, &ContextDialog::refresh);
    connect(save, &QPushButton::clicked, this, &ContextDialog::saveNote);
    connect(copy, &QPushButton::clicked, this, [this, copy] {
        if (!editor->toPlainText().trimmed().isEmpty()) {
            QApplication::clipboard()->setText(editor->toPlainText());
            copy->setText("Скопировано");
        }
    });
    connect(editor, &QPlainTextEdit::textChanged, copy, [copy] { copy->setText("Копировать для ChatGPT"); });
    connect(attach, &QPushButton::clicked, this, [this] {
        const auto note = editor->toPlainText().trimmed();
        if (note.size() > CodexSource::textLimit) {
            QMessageBox::warning(this, windowTitle(), "Сократите текст до 80 000 символов.");
        } else if (!note.isEmpty()) {
            emit attachRequested(note);
            accept();
        }
    });
    connect(notes, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *item) {
        if (!item)
            return;
        if (editor->document()->isModified() &&
            QMessageBox::question(this, windowTitle(), "Заменить несохранённый текст выбранной заметкой?") != QMessageBox::Yes) {
            notes->setCurrentRow(-1);
            return;
        }
        QString error;
        const auto note = ProjectContext::read(storage, item->data(Qt::UserRole).toString(), error);
        if (error.isEmpty())
            editor->setPlainText(note.trimmed());
        else
            QMessageBox::warning(this, windowTitle(), error);
    });
    refresh();
}

void ContextDialog::selectStorage(const QString &path) {
    if (path.isEmpty())
        return;
    settings().setValue(key + "/shared", path);
    local->setChecked(false);
    refresh();
}

void ContextDialog::refresh() {
    notes->clear();
    const auto shared = settings().value(key + "/shared").toString();
    save->setEnabled(local->isChecked() || !shared.isEmpty());
    if (!save->isEnabled()) {
        location->setText("Для сохранения выберите папку на облачном диске или включите локальный контекст.");
        location->setToolTip({});
        return;
    }
    storage = local->isChecked() ? QDir(QFileInfo(settings().fileName()).dir().filePath(key)) : QDir(shared);
    const QDir dir(storage.filePath("context"));
    location->setToolTip(QDir::toNativeSeparators(dir.absolutePath()));
    location->setText(local->isChecked() ? QString("Заметки этой рабочей папки сохраняются на этом ПК.") :
                      "Синхронизация через приложение диска · " + QDir::toNativeSeparators(dir.absolutePath()));
    if (!dir.exists() || QFileInfo(dir.absolutePath()).isSymLink())
        return;
    for (const auto &info : dir.entryInfoList({"*.md"}, QDir::Files | QDir::NoSymLinks, QDir::Time)) {
        QFile input(info.absoluteFilePath());
        const auto preview = input.open(QIODevice::ReadOnly) ? QString::fromUtf8(input.read(400)).simplified() : QString();
        auto *item = new QListWidgetItem(info.lastModified().toString("dd.MM.yyyy  HH:mm") +
            "\n" + (preview.isEmpty() ? info.fileName() : preview.left(50)), notes);
        item->setToolTip(info.fileName());
        item->setData(Qt::UserRole, info.absoluteFilePath());
    }
}

void ContextDialog::saveNote() {
    const auto note = editor->toPlainText().trimmed();
    if (note.isEmpty())
        return;
    QString error;
    if (note.toUtf8().size() >= 1024 * 1024)
        error = "Заметка больше 1 МиБ.";
    else if (!storage.exists() && (!local->isChecked() || !storage.mkpath(".")))
        error = "Папка недоступна.";
    else if (!ProjectContext::save(storage, note, error).isEmpty()) {
        editor->document()->setModified(false);
        refresh();
        location->setText("Заметка сохранена. " + location->text());
        return;
    }
    QMessageBox::warning(this, windowTitle(), error);
}
