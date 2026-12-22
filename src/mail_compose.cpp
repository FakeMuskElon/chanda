#include "mail_compose.hpp"
#include "mail_attachment.hpp"
#include "mail_recipients.hpp"
#include <QDateTime>
#include <QCompleter>
#include <QAbstractItemView>
#include <QStringListModel>
#include <QStyle>
#include <QAction>
#include <QToolTip>
#include <QToolButton>
#include <QSet>
#include <QDialog>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QLabel>
#include <QFileDialog>
#include <QFile>
#include <QListWidget>
#include <QMimeDatabase>
#include <QUrl>
#include <QMessageBox>
#include <QLineEdit>
#include <QDialogButtonBox>
#include <QVBoxLayout>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSslSocket>
#include <QUuid>
#include <QtConcurrentRun>

namespace {
const QRegularExpression address(R"([a-zA-Z0-9._%+'-]+@[a-zA-Z0-9.-]+\.[a-zA-Z]{2,})");

constexpr int attachmentLimit = 98;
const QString sizeError = "Письмо с вложениями после кодирования превышает 10 МиБ. Уберите часть файлов.";

QString checkAttachment(const MailAttachment &part) {
    static const QRegularExpression unsafe(R"([/\\\p{Cc}\p{Cf}])");
    if (part.name.isEmpty() || part.name=="." || part.name==".." || part.name.toUtf8().size()>200 ||
        unsafe.match(part.name).hasMatch())
        return "Недопустимое или слишком длинное имя вложения. Переименуйте файл.";
    return {};
}

QString fileLabel(const MailAttachment &part) {
    return part.name + "  ·  " + QLocale().formattedDataSize(part.bytes.size());
}

void appendBase64(QByteArray &output, const QByteArray &data) {
    const auto encoded = data.toBase64();
    for (qsizetype i=0; i<encoded.size(); i+=76) {
        output.append(encoded.constData()+i,qMin<qsizetype>(76,encoded.size()-i));
        output += "\r\n";
    }
    if (encoded.isEmpty()) output += "\r\n";
}

QByteArray mentionHtml(const OutgoingMail &mail) {
    QString html;
    qsizetype start=0;
    for (const auto &tag : mail.mentions) {
        if (tag.position<start || tag.position>mail.body.size() || !tag.text.startsWith('@') ||
            !mail.recipients.contains(tag.email,Qt::CaseInsensitive) ||
            QStringView(mail.body).mid(tag.position,tag.text.size())!=tag.text) continue;
        html+=QStringView(mail.body).mid(start,tag.position-start).toString().toHtmlEscaped();
        html+="<a style=\"color:#155a98;background:#e6f1fc;font-weight:600;text-decoration:none\" href=\"mailto:";
        html+=QString::fromLatin1(QUrl::toPercentEncoding(tag.email,"@.+-"))+"\">"+tag.text.toHtmlEscaped()+"</a>";
        start=tag.position+tag.text.size();
    }
    if (!start) return {};
    html+=mail.body.mid(start).toHtmlEscaped();
    return ("<html><body><div style=\"white-space:pre-wrap\">" + html.replace("\r\n","\n").replace("\n","<br>") +
            "</div></body></html>").toUtf8();
}

QByteArray encodedSubject(const QString &subject) {
    QByteArray result, chunk;
    auto flush = [&] {
        if (!result.isEmpty()) result += "\r\n ";
        result += "=?UTF-8?B?" + chunk.toBase64() + "?=";
        chunk.clear();
    };
    for (char32_t cp : subject.toUcs4()) {
        chunk += QString::fromUcs4(&cp, 1).toUtf8();
        if (chunk.size() >= 39) flush();
    }
    if (!chunk.isEmpty()) flush();
    return result;
}
}

namespace {
using Mailboxes = QList<QPair<QString,QString>>;
Mailboxes parseAddresses(const QString &header) {
    Mailboxes values;
    // Never use an address embedded in a display name as another recipient.
    static const QRegularExpression mailbox(R"rx((?:"(?:\\.|[^"\\])*"|[^",;])+)rx");
    for (const auto &match : mailbox.globalMatch(header)) {
        auto part = match.captured().trimmed();
        QString name;
        const int angle = part.lastIndexOf('<');
        if (angle >= 0 && part.endsWith('>')) {
            name = part.left(angle).simplified();
            name.remove(QRegularExpression(R"(["<>\p{Cf}\p{Cc}])"));
            if (name.contains('@')) name.clear();
            part = part.mid(angle + 1, part.size() - angle - 2).trimmed();
        }
        if (!part.isEmpty() && part.size() <= 254 && address.match(part).captured() == part)
            values.append({part,name.left(80)});
    }
    return values;
}

void recipientPicker(QLineEdit *field, QLineEdit *other, const Compose::Contacts &book, QLineEdit *self) {
    field->setPlaceholderText("Имя или адрес через запятую · Enter для подтверждения");
    auto *picker = new QCompleter(field);
    picker->setWidget(field);
    picker->setCaseSensitivity(Qt::CaseInsensitive);
    picker->setFilterMode(Qt::MatchContains);
    picker->setMaxVisibleItems(10);
    auto *model = new QStringListModel(picker);
    picker->setModel(model);
    auto *browse = field->addAction(field->style()->standardIcon(QStyle::SP_ArrowDown),QLineEdit::TrailingPosition);
    browse->setToolTip("Контакты из переписки");
    const auto show = [=,&book](bool all) {
        if (field->isReadOnly()) return;
        const auto text = field->text();
        const int cursor = field->cursorPosition();
        const auto before = text.left(cursor);
        int start = int(qMax(before.lastIndexOf(','),before.lastIndexOf(';'))) + 1;
        while (start < cursor && text.at(start).isSpace()) ++start;
        int end = cursor;
        while (end < text.size() && text.at(end)!=',' && text.at(end)!=';') ++end;
        const bool append = all && !Compose::addresses(text.mid(start,end-start)).isEmpty();
        if (append) start = end = int(text.size());
        const auto query = all ? QString() : text.mid(start,cursor-start).trimmed();
        if (!all && query.isEmpty()) {
            picker->popup()->hide();
            return;
        }
        const auto excluded = Compose::addresses(text.left(start) + "," + text.mid(end) + "," + other->text() + "," + self->text());
        const auto options = book.suggestions(excluded);
        if (all && options.isEmpty()) {
            QToolTip::showText(field->mapToGlobal(field->rect().bottomLeft()),"Нет других контактов из переписки",field);
            return;
        }
        picker->setProperty("start",start);
        picker->setProperty("end",end);
        picker->setProperty("append",append);
        model->setStringList(options);
        picker->setCompletionPrefix(query);
        picker->complete();
    };
    QObject::connect(field,&QLineEdit::textEdited,field,[show]{show(false);});
    QObject::connect(browse,&QAction::triggered,field,[field,show] {
        field->setFocus();
        show(true);
    });
    QObject::connect(picker,qOverload<const QString &>(&QCompleter::activated),field,[=](const QString &row) {
        const auto selected = Compose::addresses(row.section(' ',0,0));
        if (selected.size()!=1 || field->isReadOnly()) return;
        const int start = picker->property("start").toInt();
        const int end = picker->property("end").toInt();
        const auto text = field->text();
        const QString prefix = picker->property("append").toBool() ? ", " : "";
        field->setText(text.left(start) + prefix + selected.first() + text.mid(end));
        field->setCursorPosition(start + prefix.size() + selected.first().size());
    });
}
}

QStringList Compose::addresses(const QString &header) {
    QStringList values;
    for (const auto &entry : parseAddresses(header))
        if (!values.contains(entry.first, Qt::CaseInsensitive)) values.append(entry.first);
    return values;
}

void Compose::Contacts::add(const MailMessage &letter) {
    for (const auto &header : {letter.sender,letter.replyTo,letter.to,letter.cc}) {
        for (const auto &[email,name] : parseAddresses(header)) {
            const auto key = email.toLower();
            if (names.contains(key)) {
                if (names.value(key).isEmpty()) names[key] = name;
            } else if (names.size()<5000) names.insert(key,name);
        }
    }
}

void Compose::Contacts::remember(const QStringList &recipients) {
    for (auto it=recipients.crbegin(); it!=recipients.crend(); ++it) {
        const auto key = it->toLower();
        if (key.isEmpty() || address.match(key).captured()!=key) continue;
        recent.removeAll(key);
        recent.prepend(key);
        if (recent.size()>100) recent.removeLast();
    }
}

QStringList Compose::Contacts::suggestions(const QStringList &excluded) const {
    QSet<QString> seen;
    for (const auto &email : excluded) seen.insert(email.toLower());
    QStringList rows;
    auto append = [&](const QString &email) {
        if (seen.contains(email)) return;
        seen.insert(email);
        const auto name = names.value(email);
        rows.append(name.isEmpty() ? email : email + "   ·   " + name);
    };
    for (const auto &email : recent) append(email);
    for (auto it=names.cbegin(); it!=names.cend(); ++it) append(it.key());
    return rows;
}

QString OutgoingMail::prepare() {
    bytes.clear();
    recipients.clear();
    auto valid = [](const QString &value) {
        const auto m = address.match(value);
        return m.hasMatch() && m.captured() == value && value.size() <= 254;
    };
    if (!valid(from)) return "В поле «От кого» укажите полный адрес своей почты, например name@example.org. Одного логина недостаточно.";
    if (subject.contains('\r') || subject.contains('\n') || subject.trimmed().isEmpty() ||
        (body.trimmed().isEmpty() && attachments.isEmpty()))
        return "Заполните тему и текст письма.";
    for (auto field : {&to, &cc}) {
        QStringList normalized;
        for (const auto &value : field->split(QRegularExpression("[,;\\s]+"), Qt::SkipEmptyParts)) {
            if (!valid(value)) return "Проверьте адрес: " + value;
            if (!recipients.contains(value, Qt::CaseInsensitive)) {
                recipients.append(value);
                normalized.append(value);
            }
        }
        *field = normalized.join(", ");
        if (field->size() > 970) return "Слишком длинный список адресов.";
    }
    if (to.isEmpty()) return "Укажите адрес получателя.";
    if (body.toUtf8().size() > 5 * 1024 * 1024) return "Слишком большой текст письма.";
    if (attachments.size()>attachmentLimit) return "Можно прикрепить не более 98 файлов.";
    qint64 total = 0;
    for (const auto &part : attachments) {
        const auto error = checkAttachment(part);
        if (!error.isEmpty()) return error;
        total += part.bytes.size();
        if (total > MailMessage::maxBytes) return sizeError;
    }
    bytes = "From: " + from.toLatin1() + "\r\nTo: " + to.toLatin1() + "\r\n";
    if (!cc.isEmpty()) bytes += "Cc: " + cc.toLatin1() + "\r\n";
    bytes += "Date: " + QDateTime::currentDateTimeUtc().toString(Qt::RFC2822Date).toLatin1() +
             "\r\nMessage-ID: <" + QUuid::createUuid().toByteArray(QUuid::WithoutBraces) + "@" +
             from.section('@',1).toLatin1() + ">\r\n";
    if (QRegularExpression(R"(^<[^<>\s]+@[^<>\s]+>$)").match(parentId).hasMatch())
        bytes += "In-Reply-To: " + parentId.toLatin1() + "\r\nReferences: " + parentId.toLatin1() + "\r\n";
    bytes += "Subject: " + encodedSubject(subject) + "\r\nMIME-Version: 1.0\r\n";
    QByteArray boundary;
    if (!attachments.isEmpty()) {
        boundary = "chanda-" + QUuid::createUuid().toByteArray(QUuid::WithoutBraces);
        bytes += "Content-Type: multipart/mixed; boundary=\"" + boundary + "\"\r\n\r\n--" + boundary + "\r\n";
    }
    const auto html=mentionHtml(*this);
    QByteArray alternative;
    if (!html.isEmpty()) {
        alternative="chanda-alt-"+QUuid::createUuid().toByteArray(QUuid::WithoutBraces);
        bytes+="Content-Type: multipart/alternative; boundary=\""+alternative+"\"\r\n\r\n--"+alternative+"\r\n";
    }
    bytes += "Content-Type: text/plain; charset=UTF-8\r\nContent-Transfer-Encoding: base64\r\n\r\n";
    appendBase64(bytes, QString(body).replace("\r\n","\n").replace("\n","\r\n").toUtf8());
    if (!html.isEmpty()) {
        bytes+="--"+alternative+"\r\nContent-Type: text/html; charset=UTF-8\r\nContent-Transfer-Encoding: base64\r\n\r\n";
        appendBase64(bytes,html);
        bytes+="--"+alternative+"--\r\n";
    }
    for (const auto &part : attachments) {
        const auto type = QMimeDatabase().mimeTypeForFile(part.name,QMimeDatabase::MatchExtension).name().toLatin1();
        bytes += "--" + boundary + "\r\nContent-Type: " + type + "\r\n";
        bytes += "Content-Disposition: attachment;\r\n filename*=UTF-8''" + QUrl::toPercentEncoding(part.name) +
                 "\r\nContent-Transfer-Encoding: base64\r\n\r\n";
        appendBase64(bytes,part.bytes);
    }
    if (!boundary.isEmpty()) bytes += "--" + boundary + "--\r\n";
    if (bytes.size()>MailMessage::maxBytes) {
        bytes.clear();
        return sizeError;
    }
    return {};
}

// Runs on a worker thread. Never send credentials until the TLS handshake succeeds.
QString Compose::submit(const MailAccount &account, const OutgoingMail &mail) {
    QSslSocket socket;
    socket.setPeerVerifyMode(QSslSocket::VerifyPeer);
    auto command = [&](const QByteArray &line, int expected) {
        if (!line.isEmpty() && socket.write(line + "\r\n") < 0) return false;
        for (int i=0; i<100; ++i) {
            while (!socket.canReadLine())
                if (socket.bytesAvailable() > 65536 || !socket.waitForReadyRead(20000)) return false;
            const auto response = socket.readLine();
            if (response.left(3).toInt() != expected) return false;
            if (response.mid(3,1) != "-") return true;
        }
        return false;
    };
    if (account.port == 465)
        socket.connectToHostEncrypted(account.host, account.port);
    else {
        socket.connectToHost(account.host, account.port);
        if (!socket.waitForConnected(15000) || !command({},220) || !command("EHLO chanda.local",250) ||
            !command("STARTTLS",220)) return "SMTP не подтвердил STARTTLS.";
        socket.startClientEncryption();
    }
    if ((!socket.isEncrypted() && !socket.waitForEncrypted(20000)) || !socket.isEncrypted())
        return "SMTP TLS · " + socket.errorString();
    if ((account.port == 465 && !command({},220)) || !command("EHLO chanda.local",250))
        return "Сервер SMTP не отвечает.";
    if (!command("AUTH LOGIN",334) || !command(account.user.toUtf8().toBase64(),334) ||
        !command(account.password.toUtf8().toBase64(),235)) return "Проверьте логин и пароль SMTP.";
    if (!command("MAIL FROM:<" + mail.from.toLatin1() + ">",250)) return "Сервер отклонил отправителя.";
    for (const auto &recipient : mail.recipients)
        if (!command("RCPT TO:<" + recipient.toLatin1() + ">",250))
            return "Письмо не отправлено. Сервер отклонил " + recipient;
    if (!command("DATA",354)) return "Сервер не принял письмо.";
    if (!command(mail.bytes + ".",250)) return "Нет подтверждения SMTP. Проверьте доставку перед повтором.";
    socket.write("QUIT\r\n");
    socket.disconnectFromHost();
    return {};
}

void Compose::open(QWidget *parent, const MailAccount &account, Mode mode, const MailMessage &letter,
                   const QString &answer, std::function<void(const QByteArray &)> sent, Contacts contacts) {
    class Editor : public QDialog {
    public:
        using QDialog::QDialog;
        bool sending = false;
        void reject() override { if (!sending) QDialog::reject(); }
    } dialog(parent);
    dialog.setWindowTitle("Письмо · " + account.user);
    dialog.resize(760,560);
    auto *form = new QFormLayout(&dialog);
    auto *from = new QLineEdit(&dialog);
    from->setObjectName("outgoingFrom");
    from->setPlaceholderText("Ваш полный адрес, например name@example.org");
    bool suggested = false;
    auto sender = account.from.trimmed();
    if (sender.isEmpty()) sender = account.user.trimmed();
    if (!sender.contains('@') && sender == account.user &&
        QRegularExpression(R"(^[a-zA-Z0-9._%+'-]+$)").match(sender).hasMatch() &&
        account.host.startsWith("mail.",Qt::CaseInsensitive) && account.host.count('.') >= 2) {
        const auto candidate = sender + "@" + account.host.mid(5);
        if (address.match(candidate).captured() == candidate) {
            sender = candidate;
            suggested = true;
            auto *note = new QLabel("Проверьте «От кого». Адрес предложен по логину и имени почтового сервера.",&dialog);
            note->setWordWrap(true);
            form->addRow(note);
        }
    }
    from->setText(sender);
    form->addRow("От кого",from);
    auto *to = new QLineEdit(&dialog);
    auto *cc = new QLineEdit(&dialog);
    auto *subject = new QLineEdit(&dialog);
    to->setObjectName("outgoingTo");
    cc->setObjectName("outgoingCc");
    contacts.add(letter);
    recipientPicker(to,cc,contacts,from);
    recipientPicker(cc,to,contacts,from);
    auto *body = new LetterBody(&dialog,to,cc,from,contacts);
    body->setObjectName("outgoingBody");
    form->addRow("Кому",recipientRow(to,cc,contacts));
    auto *copyRow = new QHBoxLayout;
    copyRow->addWidget(recipientRow(cc,to,contacts),1);
    auto *showSender = new QToolButton(&dialog);
    showSender->setObjectName("showMailSender");
    showSender->setText("От кого");
    showSender->setToolTip("Изменить адрес отправителя");
    copyRow->addWidget(showSender);
    form->addRow("Копия",copyRow);
    auto revealSender = [=] {
        form->setRowVisible(from,true);
        showSender->hide();
        from->setFocus();
        from->selectAll();
    };
    QObject::connect(showSender,&QToolButton::clicked,&dialog,revealSender);
    const bool showFrom = suggested || sender.isEmpty() || sender.size()>254 || address.match(sender).captured()!=sender;
    form->setRowVisible(from,showFrom);
    showSender->setVisible(!showFrom);
    form->addRow("Тема",subject);
    form->addRow(body);
    const bool responding = mode == Reply || mode == All;
    if (responding) {
        auto targets = addresses(letter.replyTo.isEmpty() ? letter.sender : letter.replyTo);
        to->setText(targets.join(", "));
        if (mode == All) {
            QStringList copies;
            for (const auto &value : addresses(letter.to + ", " + letter.cc))
                if (!targets.contains(value, Qt::CaseInsensitive) && sender.compare(value, Qt::CaseInsensitive))
                    copies << value;
            cc->setText(copies.join(", "));
        }
        subject->setText(letter.subject.startsWith("Re:",Qt::CaseInsensitive) ? letter.subject : "Re: " + letter.subject);
        body->setPlainText(answer);
    } else if (mode == Forward) {
        subject->setText("Fwd: " + letter.subject);
        body->setPlainText("\n\n---------- Пересланное письмо ----------\n" + letter.sender + "\n" +
                           letter.date + "\n" + letter.subject + "\n\n" + letter.body);
    }
    QList<MailAttachment> parts;
    auto *files = new QListWidget(&dialog);
    files->setObjectName("outgoingFiles");
    files->setMaximumHeight(96);
    files->setToolTip("Двойной щелчок открывает временную копию прикреплённого файла");
    QObject::connect(files,&QListWidget::itemDoubleClicked,&dialog,[&](QListWidgetItem *item) {
        const int row = files->row(item);
        if (row >= 0 && row < parts.size()) MailAttachmentView::open(&dialog,parts.at(row));
    });
    files->hide();
    auto *tools = new QHBoxLayout;
    auto *add = new QPushButton("Прикрепить файлы…",&dialog);
    auto *original = new QPushButton("Из исходного письма",&dialog);
    auto *remove = new QPushButton("Убрать",&dialog);
    remove->setObjectName("removeAttachment");
    for (auto *button : {add,original,remove}) {
        button->setAutoDefault(false);
        tools->addWidget(button);
    }
    original->setObjectName("attachOriginal");
    original->setVisible(!letter.attachments.isEmpty() && mode==Forward);
    remove->setEnabled(false);
    tools->addStretch();
    auto *help = new QToolButton(&dialog);
    help->setObjectName("mailComposeHelp");
    help->setText("?");
    help->setAccessibleName("Подсказки по написанию письма");
    help->setToolTip("Перетащите контакт между «Кому» и «Копия» или в текст письма.\n"
                     "Введите @ и выберите контакт, чтобы добавить его в «Кому».\n"
                     "Перетащите файлы в текст письма, чтобы прикрепить их.\n"
                     "Размер письма после кодирования — до 10 МиБ.");
    QObject::connect(help, &QToolButton::clicked, help, [help] {
        QToolTip::showText(help->mapToGlobal(help->rect().bottomLeft()), help->toolTip(), help);
    });
    tools->addWidget(help);
    form->addRow(tools);
    form->addRow(files);
    auto *status = new QLabel(&dialog);
    status->setObjectName("mailComposeStatus");
    status->setWordWrap(true);
    status->setTextFormat(Qt::PlainText);
    status->hide();
    form->addRow(status);
    const auto setStatus = [status](const QString &text) {
        status->setText(text);
        status->setVisible(!text.isEmpty());
    };
    auto *send = new QPushButton("Проверить и отправить…", &dialog);
    send->setObjectName("reviewMail");
    send->setAutoDefault(false);
    form->addRow(send);
    auto report = [&](const QString &error) {
        setStatus(error);
        QMessageBox message(QMessageBox::Warning,"Отправка письма",{},QMessageBox::Ok,&dialog);
        message.setTextFormat(Qt::PlainText);
        message.setText(error);
        message.exec();
    };
    auto alreadyAdded = [files](const QString &key) {
        for (int i=0; i<files->count(); ++i)
            if (files->item(i)->data(Qt::UserRole).toString()==key) return true;
        return false;
    };
    auto append = [&](const MailAttachment &part, const QString &source) {
        const auto error = checkAttachment(part);
        if (!error.isEmpty()) { report(error); return false; }
        if (parts.size()>=attachmentLimit) { report("Можно прикрепить не более 98 файлов."); return false; }
        qint64 total = part.bytes.size();
        for (const auto &other : std::as_const(parts)) total += other.bytes.size();
        if (total*4/3 > MailMessage::maxBytes) { report(sizeError); return false; }
        parts.append(part);
        auto *item = new QListWidgetItem(fileLabel(part),files);
        item->setData(Qt::UserRole,source);
        files->show();
        files->setCurrentItem(item);
        remove->setEnabled(true);
        setStatus(QString("Прикреплено файлов: %1. При отправке используется копия на момент добавления.").arg(parts.size()));
        return true;
    };
    body->attach = [&](const QStringList &paths) {
        for (const auto &path : paths) {
            const QFileInfo info(path);
            const auto key = info.absoluteFilePath();
            if (alreadyAdded(key)) continue;
            QFile file(path);
            if (!info.isFile() || !file.open(QIODevice::ReadOnly)) {
                report("Не удалось открыть файл: " + info.fileName());
                break;
            }
            if (file.size()>MailMessage::maxBytes) { report(sizeError); break; }
            auto data = file.read(MailMessage::maxBytes+1);
            if (file.error()!=QFile::NoError || data.size()!=file.size()) {
                report("Не удалось полностью прочитать файл: " + info.fileName());
                break;
            }
            if (!append({info.fileName(),data,0},key)) break;
        }
    };
    QObject::connect(add,&QPushButton::clicked,&dialog,[&] {
        body->attach(QFileDialog::getOpenFileNames(&dialog,"Прикрепить файлы"));
    });
    QObject::connect(original,&QPushButton::clicked,&dialog,[&] {
        for (const auto &part : letter.attachments) {
            const auto key = "mail:" + QString::number(part.number);
            if (!alreadyAdded(key) && !append(part,key)) break;
        }
    });
    QObject::connect(remove,&QPushButton::clicked,&dialog,[&] {
        const int row = files->currentRow();
        if (row<0) return;
        parts.removeAt(row);
        delete files->takeItem(row);
        files->setVisible(!parts.isEmpty());
        remove->setEnabled(!parts.isEmpty());
        setStatus(parts.isEmpty() ? QString{} : QString("Прикреплено файлов: %1").arg(parts.size()));
    });
    QObject::connect(send,&QPushButton::clicked,&dialog,[&] {
        OutgoingMail mail;
        mail.from = from->text().trimmed();
        mail.to = to->text();
        mail.cc = cc->text();
        mail.subject = subject->text();
        mail.body = body->toPlainText();
        mail.mentions = body->mentions();
        mail.attachments = parts;
        if (responding) mail.parentId = letter.messageId;
        auto error = mail.prepare();
        if (!error.isEmpty()) {
            report(error);
            if (mail.from.isEmpty() || mail.from.size()>254 || address.match(mail.from).captured()!=mail.from) {
                revealSender();
            }
            return;
        }
        QDialog confirm(&dialog);
        confirm.setObjectName("mailConfirmation");
        confirm.setWindowTitle("Подтверждение отправки");
        confirm.resize(620,450);
        auto *layout = new QVBoxLayout(&confirm);
        auto *preview = new QPlainTextEdit(&confirm);
        preview->setReadOnly(true);
        QString summary;
        if (!parts.isEmpty()) {
            summary = QString("\nВложения (%1):").arg(parts.size());
            for (const auto &part : std::as_const(parts)) summary += "\n  " + fileLabel(part);
        }
        const auto header="От: " + mail.from + "\nКому: " + mail.to + "\nКопия: " + mail.cc +
                          "\nТема: " + mail.subject + summary + "\n\n";
        preview->setPlainText(header+mail.body);
        QList<QTextEdit::ExtraSelection> tags;
        for (const auto &tag : mail.mentions) {
            if (!mail.recipients.contains(tag.email,Qt::CaseInsensitive)) continue;
            QTextEdit::ExtraSelection highlight;
            highlight.cursor=QTextCursor(preview->document());
            highlight.cursor.setPosition(header.size()+tag.position);
            highlight.cursor.setPosition(header.size()+tag.position+tag.text.size(),QTextCursor::KeepAnchor);
            highlight.format.setForeground(preview->palette().link());
            highlight.format.setFontWeight(QFont::DemiBold);
            tags.append(highlight);
        }
        preview->setExtraSelections(tags);
        layout->addWidget(preview);
        auto *buttons = new QDialogButtonBox(&confirm);
        auto *back = buttons->addButton("Вернуться",QDialogButtonBox::RejectRole);
        back->setDefault(true);
        buttons->addButton("Отправить",QDialogButtonBox::AcceptRole)->setAutoDefault(false);
        layout->addWidget(buttons);
        QObject::connect(buttons,&QDialogButtonBox::accepted,&confirm,&QDialog::accept);
        QObject::connect(buttons,&QDialogButtonBox::rejected,&confirm,&QDialog::reject);
        if (confirm.exec()!=QDialog::Accepted) return;
        dialog.sending=true;
        showSender->setEnabled(false);
        for (auto *button : {send,add,original,remove}) button->setEnabled(false);
        for (auto *edit : {from,to,cc,subject}) edit->setReadOnly(true);
        body->setReadOnly(true);
        setStatus("Отправка…");
        QFutureWatcher<QString> watcher;
        QEventLoop loop;
        QObject::connect(&watcher,&QFutureWatcher<QString>::finished,&loop,&QEventLoop::quit);
        watcher.setFuture(QtConcurrent::run([account,mail]{return submit(account,mail);}));
        loop.exec();
        dialog.sending=false;
        showSender->setEnabled(true);
        error = watcher.result();
        if (error.isEmpty()) {
            sent(mail.bytes);
            dialog.accept();
        } else {
            report(error);
            for (auto *edit : {from,to,cc,subject}) edit->setReadOnly(false);
            body->setReadOnly(false);
            for (auto *button : {send,add,original}) button->setEnabled(true);
            remove->setEnabled(!parts.isEmpty());
        }
    });
    if (responding && !to->text().isEmpty())
        body->setFocus();
    else
        to->setFocus();
    dialog.exec();
}
