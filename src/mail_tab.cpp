#include "mail_tab.hpp"
#include "codex_source.hpp"
#include "imap_client.hpp"
#include "mail_task.hpp"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QFile>
#include <utility>
#include <QSpinBox>
#include <QSplitter>
#include <QVBoxLayout>

namespace {
enum Section { Inbox, Files, Tasks };

QLabel *label(QWidget *parent) {
    auto *result = new QLabel(parent);
    result->setTextFormat(Qt::PlainText);
    result->setWordWrap(true);
    result->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return result;
}

QString subject(const MailMessage &letter) {
    return letter.subject.isEmpty() ? QString("Без темы") : letter.subject;
}
}

MailTab::MailTab(QWidget *parent) : QWidget(parent), imap(new ImapClient(this)) {
    setObjectName("mailTab");
    auto *layout = new QVBoxLayout(this);
    auto *toolbar = new QHBoxLayout;
    connectButton = new QPushButton("Подключить ящик…", this);
    connectButton->setObjectName("mailConnect");
    refresh = new QPushButton("Обновить", this);
    auto *load = new QPushButton("Открыть .eml…", this);
    toolbar->addWidget(connectButton);
    toolbar->addWidget(refresh);
    toolbar->addWidget(load);
    toolbar->addStretch();
    layout->addLayout(toolbar);
    notice = label(this);
    notice->setText("Подключите IMAP или откройте письмо с компьютера. Сохранённые задачи доступны без входа.");
    layout->addWidget(notice);

    auto *split = new QSplitter(this);
    auto *left = new QWidget(split);
    auto *side = new QVBoxLayout(left);
    side->setContentsMargins(0, 0, 4, 0);
    section = new QComboBox(left);
    section->setObjectName("mailSection");
    section->addItems({"Входящие", "Файлы .eml", "Задачи Codex"});
    side->addWidget(section);
    search = new QLineEdit(left);
    search->setPlaceholderText("Тема или отправитель");
    search->setClearButtonEnabled(true);
    side->addWidget(search);
    list = new QListWidget(left);
    list->setObjectName("mailList");
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setTextElideMode(Qt::ElideRight);
    list->setSpacing(2);
    side->addWidget(list, 1);

    auto *right = new QWidget(split);
    auto *reader = new QVBoxLayout(right);
    reader->setContentsMargins(6, 0, 0, 0);
    title = label(right);
    auto font = title->font();
    font.setBold(true);
    title->setFont(font);
    details = label(right);
    reader->addWidget(title);
    reader->addWidget(details);
    preview = new QPlainTextEdit(right);
    preview->setObjectName("mailPreview");
    preview->setReadOnly(true);
    preview->setPlaceholderText("Выберите письмо или задачу слева");
    reader->addWidget(preview, 1);
    auto *actions = new QHBoxLayout;
    summary = new QPushButton("Выжимка", right);
    reply = new QPushButton("Черновик ответа", right);
    task = new QPushButton("Создать задачу", right);
    recap = new QPushButton("Что сделали?", right);
    summary->setObjectName("mailSummary");
    reply->setObjectName("mailReply");
    task->setObjectName("mailTask");
    recap->setObjectName("mailRecap");
    for (auto *button : {summary, reply, task, recap})
        actions->addWidget(button);
    actions->addStretch();
    reader->addLayout(actions);
    privacy = label(right);
    reader->addWidget(privacy);
    split->setSizes({270, 640});
    split->setChildrenCollapsible(false);
    layout->addWidget(split, 1);

    connect(connectButton, &QPushButton::clicked, this, [this] {
        if (connected) {
            imap->close();
            listing = false;
            inbox.clear();
            connected = false;
            connectButton->setText("Подключить ящик…");
            notice->setText("Ящик отключён.");
            if (section->currentIndex() == Inbox)
                reload();
        } else {
            account();
        }
    });
    connect(load, &QPushButton::clicked, this, [this] {
        const auto path = QFileDialog::getOpenFileName(this, "Открыть письмо", {}, "Письма (*.eml)");
        if (!path.isEmpty())
            importFile(path);
    });
    connect(refresh, &QPushButton::clicked, this, [this] {
        if (section->currentIndex() != Inbox)
            reload();
        else if (imap->ready())
            imap->refresh();
        else if (!connected)
            account();
    });
    connect(section, &QComboBox::currentIndexChanged, this, &MailTab::reload);
    connect(search, &QLineEdit::textChanged, this, &MailTab::filter);
    connect(list, &QListWidget::currentRowChanged, this, &MailTab::select);
    connect(imap, &ImapClient::error, this, [this](const QString &message) {
        listing = false;
        connected = false;
        inbox.clear();
        if (section->currentIndex() == Inbox)
            reload();
        connectButton->setText("Подключить ящик…");
        list->setEnabled(true);
        notice->setText(message);
    });
    connect(imap, &ImapClient::listing, this, [this] {
        listing = true;
        inbox.clear();
        if (section->currentIndex() == Inbox)
            reload();
        notice->setText("Загружаю заголовки последних 50 писем…");
    });
    connect(imap, &ImapClient::header, this, [this](quint32 uid, const QByteArray &raw) {
        inbox.prepend({uid, MailMessage::parse(raw)});
    });
    connect(imap, &ImapClient::message, this, [this](quint32 uid, const QByteArray &raw) {
        if (section->currentIndex() == Inbox && list->currentItem() &&
            list->currentItem()->data(Qt::UserRole).toUInt() == uid)
            display(MailMessage::parse(raw));
    });
    connect(imap, &ImapClient::finished, this, [this] {
        const bool inboxOpen = section->currentIndex() == Inbox;
        if (listing && inboxOpen)
            reload();
        listing = false;
        list->setEnabled(true);
        if (inboxOpen)
            notice->setText(QString("Входящие · %1 писем. Только чтение, без отметки о прочтении.").arg(inbox.size()));
    });

    connect(summary, &QPushButton::clicked, this, [this] {
        emit taskRequested(current, "Дай краткую выжимку письма. Выдели просьбы, сроки, ответственных и вопросы, "
                                    "которые нужно уточнить. Не придумывай недостающие данные.");
    });
    connect(reply, &QPushButton::clicked, this, [this] {
        emit taskRequested(current, "Подготовь вежливый черновик ответа на языке письма. Учти решения из этого чата. "
                                    "Не обещай неподтверждённое. Отдельно укажи, что уточнить. Ничего не отправляй.");
    });
    connect(task, &QPushButton::clicked, this, [this] {
        emit taskRequested(current, MailTask::folder(current).exists("chat.json") ? QString() :
            QString("Сформулируй задачу по письму, ожидаемый результат и план действий. "
                    "Сначала уточни со мной спорные моменты. Пока ничего не выполняй."));
    });
    connect(recap, &QPushButton::clicked, this, [this] {
        emit taskRequested(current, "Напомни, что мы уже сделали по этому письму. Раздели принятые решения, "
                                    "выполненные действия, открытые вопросы и следующий шаг. Опирайся на историю задачи.");
    });
    display({});
}

void MailTab::account() {
    QDialog dialog(this);
    dialog.setWindowTitle("Подключение к почте · IMAP с TLS");
    QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "Listva", "Listva C++");
    auto *form = new QFormLayout(&dialog);
    auto *host = new QLineEdit(prefs.value("mail/host", QStringLiteral(CHANDA_IMAP_HOST)).toString(), &dialog);
    host->setObjectName("imapHost");
    host->setPlaceholderText("imap.example.com");
    auto *port = new QSpinBox(&dialog);
    port->setObjectName("imapPort");
    port->setRange(1, 65535);
    port->setValue(prefs.value("mail/port", 993).toInt());
    auto *login = new QLineEdit(prefs.value("mail/user").toString(), &dialog);
    login->setObjectName("imapLogin");
    login->setPlaceholderText("user@example.com");
    auto *password = new QLineEdit(&dialog);
    password->setObjectName("imapPassword");
    password->setEchoMode(QLineEdit::Password);
    form->addRow("Сервер IMAP", host);
    form->addRow("Порт", port);
    form->addRow("Логин или почта", login);
    form->addRow("Пароль", password);
    auto *hint = label(&dialog);
    hint->setText("Для Kerio Connect укажите полный адрес почты и пароль приложения или разрешённый "
                  "для IMAP пароль ящика. Чанда сохранит только сервер, порт и логин.");
    form->addRow(hint);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    buttons->button(QDialogButtonBox::Ok)->setText("Подключить");
    buttons->button(QDialogButtonBox::Cancel)->setText("Отмена");
    const auto validate = [=] {
        buttons->button(QDialogButtonBox::Ok)->setEnabled(!host->text().trimmed().isEmpty() &&
            !login->text().trimmed().isEmpty() && !password->text().isEmpty());
    };
    for (auto *edit : {host, login, password})
        connect(edit, &QLineEdit::textChanged, &dialog, validate);
    validate();
    if (!host->text().isEmpty())
        (login->text().isEmpty() ? login : password)->setFocus();
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    dialog.resize(480, 310);
    if (dialog.exec() != QDialog::Accepted)
        return;
    prefs.setValue("mail/host", host->text().trimmed());
    prefs.setValue("mail/port", port->value());
    prefs.setValue("mail/user", login->text().trimmed());
    inbox.clear();
    section->setCurrentIndex(Inbox);
    reload();
    notice->setText("Подключаюсь к серверу…");
    connected = true;
    connectButton->setText("Отключить");
    imap->open(host->text().trimmed(), port->value(), login->text().trimmed(), password->text());
}

bool MailTab::importFile(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > MailMessage::maxBytes) {
        notice->setText("Проверьте доступ к файлу и его размер (до 10 МиБ).");
        return false;
    }
    const auto letter = MailMessage::parse(file.read(MailMessage::maxBytes + 1));
    if (letter.body.isEmpty()) {
        notice->setText("Не удалось найти читаемый текст письма.");
        return false;
    }
    files.prepend(letter);
    section->setCurrentIndex(Files);
    search->clear();
    reload();
    list->setCurrentRow(0);
    notice->setText("Открыто локальное письмо. Вложения не загружаются.");
    return true;
}

void MailTab::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    updateActions();
}

void MailTab::addRow(const MailMessage &letter, quint32 uid) {
    auto *row = new QListWidgetItem(subject(letter) + '\n' + letter.sender, list);
    row->setToolTip(letter.date);
    row->setData(Qt::UserRole, uid);
}

void MailTab::loadTasks() {
    const auto root = MailTask::root();
    for (const auto &info : root.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDir::Time)) {
        const auto letter = MailTask::read(QDir(info.absoluteFilePath()));
        if (letter.body.isEmpty())
            continue;
        addRow(letter);
        list->item(list->count() - 1)->setData(Qt::UserRole + 1, info.absoluteFilePath());
    }
    notice->setText(QString("Задачи · %1. Копии писем и чаты хранятся в %2")
                    .arg(list->count()).arg(QDir::toNativeSeparators(root.path())));
}

void MailTab::reload() {
    list->clear();
    list->setEnabled(true);
    display({});
    if (section->currentIndex() == Tasks)
        loadTasks();
    else if (section->currentIndex() == Files) {
        for (const auto &letter : std::as_const(files))
            addRow(letter);
        notice->setText("Письма с компьютера доступны до закрытия вкладки. Задачи сохраняются отдельно.");
    } else {
        for (const auto &record : std::as_const(inbox))
            addRow(record.second, record.first);
        notice->setText(imap->ready() ? "Выберите письмо." : "Подключите ящик IMAP.");
    }
    filter();
}

void MailTab::filter() {
    for (int i = 0; i < list->count(); ++i) {
        auto *item = list->item(i);
        item->setHidden(!item->text().contains(search->text().trimmed(), Qt::CaseInsensitive));
    }
}

void MailTab::select() {
    auto *row = list->currentItem();
    if (!row)
        return;
    if (section->currentIndex() == Tasks)
        display(MailTask::read(QDir(row->data(Qt::UserRole + 1).toString())));
    else if (section->currentIndex() == Files)
        display(files.value(list->currentRow()));
    else if (imap->ready()) {
        display({});
        list->setEnabled(false);
        notice->setText("Загружаю письмо…");
        imap->fetch(row->data(Qt::UserRole).toUInt());
    }
}

void MailTab::display(const MailMessage &letter) {
    current = letter;
    title->setText(letter.body.isEmpty() ? letter.subject : subject(letter));
    details->setText(letter.sender + (letter.date.isEmpty() ? QString() : "   ·   " + letter.date));
    preview->setPlainText(letter.body);
    preview->setPlaceholderText(!letter.subject.isEmpty() || !letter.sender.isEmpty() ?
        "Не удалось извлечь текст письма. Вложения и зашифрованные письма не поддерживаются." :
        "Выберите письмо или задачу слева");
    if (current.body.size() > CodexSource::textLimit)
        current.body.truncate(CodexSource::textLimit);
    updateActions();
}

void MailTab::updateActions() {
    const bool valid = !current.body.trimmed().isEmpty();
    const bool exists = valid && MailTask::folder(current).exists("chat.json");
    task->setText(exists ? "Открыть задачу" : "Создать задачу");
    for (auto *button : {summary, reply, task})
        button->setEnabled(valid);
    recap->setEnabled(exists);
    privacy->setText((preview->document()->characterCount() > CodexSource::textLimit + 1 ?
        QString("В задачу попадут первые 80 000 символов. ") : QString()) +
        "Действия сохраняют текст письма в aiassist и открывают чат. Передача в Codex — по кнопке «Отправить». "
        "Чанда не отправляет почту.");
}
