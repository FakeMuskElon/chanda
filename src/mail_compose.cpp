#include "mail_compose.hpp"
#include <QDateTime>
#include <QDialog>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QLabel>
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

QStringList Compose::addresses(const QString &header) {
    QStringList values;
    // Never use an address embedded in a display name as another recipient.
    static const QRegularExpression mailbox(R"rx((?:"(?:\\.|[^"\\])*"|[^",;])+)rx");
    for (const auto &match : mailbox.globalMatch(header)) {
        auto part = match.captured().trimmed();
        const int angle = part.lastIndexOf('<');
        if (angle >= 0 && part.endsWith('>'))
            part = part.mid(angle + 1, part.size() - angle - 2).trimmed();
        if (!part.isEmpty() && address.match(part).captured() == part &&
            !values.contains(part, Qt::CaseInsensitive))
            values.append(part);
    }
    return values;
}

QString OutgoingMail::prepare() {
    bytes.clear();
    recipients.clear();
    auto valid = [](const QString &value) {
        const auto m = address.match(value);
        return m.hasMatch() && m.captured() == value && value.size() <= 254;
    };
    if (!valid(from)) return "Проверьте адрес отправителя.";
    if (subject.contains('\r') || subject.contains('\n') || subject.trimmed().isEmpty() || body.trimmed().isEmpty())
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
    bytes = "From: " + from.toLatin1() + "\r\nTo: " + to.toLatin1() + "\r\n";
    if (!cc.isEmpty()) bytes += "Cc: " + cc.toLatin1() + "\r\n";
    bytes += "Date: " + QDateTime::currentDateTimeUtc().toString(Qt::RFC2822Date).toLatin1() +
             "\r\nMessage-ID: <" + QUuid::createUuid().toByteArray(QUuid::WithoutBraces) + "@" +
             from.section('@',1).toLatin1() + ">\r\n";
    if (QRegularExpression(R"(^<[^<>\s]+@[^<>\s]+>$)").match(parentId).hasMatch())
        bytes += "In-Reply-To: " + parentId.toLatin1() + "\r\nReferences: " + parentId.toLatin1() + "\r\n";
    bytes += "Subject: " + encodedSubject(subject) +
             "\r\nMIME-Version: 1.0\r\nContent-Type: text/plain; charset=UTF-8\r\nContent-Transfer-Encoding: base64\r\n\r\n";
    const auto encoded = QString(body).replace("\r\n","\n").replace("\n","\r\n").toUtf8().toBase64();
    for (qsizetype i=0; i<encoded.size(); i+=76)
        bytes += encoded.mid(i,76) + "\r\n";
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
                   const QString &answer, std::function<void(const QByteArray &)> sent) {
    class Editor : public QDialog {
    public:
        using QDialog::QDialog;
        bool sending = false;
        void reject() override { if (!sending) QDialog::reject(); }
    } dialog(parent);
    dialog.setWindowTitle("Письмо · " + account.from);
    dialog.resize(680,520);
    auto *form = new QFormLayout(&dialog);
    auto *to = new QLineEdit(&dialog);
    auto *cc = new QLineEdit(&dialog);
    auto *subject = new QLineEdit(&dialog);
    auto *body = new QPlainTextEdit(&dialog);
    body->setObjectName("outgoingBody");
    to->setObjectName("outgoingTo");
    to->setPlaceholderText("Адреса через запятую");
    form->addRow("Кому",to);
    form->addRow("Копия",cc);
    form->addRow("Тема",subject);
    form->addRow(body);
    const bool responding = mode == Reply || mode == All;
    if (responding) {
        auto targets = addresses(letter.replyTo.isEmpty() ? letter.sender : letter.replyTo);
        to->setText(targets.join(", "));
        if (mode == All) {
            QStringList copies;
            for (const auto &value : addresses(letter.to + ", " + letter.cc))
                if (!targets.contains(value, Qt::CaseInsensitive) && account.from.compare(value, Qt::CaseInsensitive))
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
    auto *hint = new QLabel("Будет отправлен только текст из этого поля. Вложения не пересылаются.", &dialog);
    hint->setWordWrap(true);
    hint->setTextFormat(Qt::PlainText);
    form->addRow(hint);
    auto *send = new QPushButton("Проверить и отправить…", &dialog);
    form->addRow(send);
    QObject::connect(send,&QPushButton::clicked,&dialog,[&] {
        OutgoingMail mail;
        mail.from = account.from;
        mail.to = to->text();
        mail.cc = cc->text();
        mail.subject = subject->text();
        mail.body = body->toPlainText();
        if (responding) mail.parentId = letter.messageId;
        auto error = mail.prepare();
        if (!error.isEmpty()) { hint->setText(error); return; }
        QDialog confirm(&dialog);
        confirm.setWindowTitle("Подтверждение отправки");
        confirm.resize(620,450);
        auto *layout = new QVBoxLayout(&confirm);
        auto *preview = new QPlainTextEdit(&confirm);
        preview->setReadOnly(true);
        preview->setPlainText("От: " + mail.from + "\nКому: " + mail.to + "\nКопия: " + mail.cc +
                              "\nТема: " + mail.subject + "\n\n" + mail.body);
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
        send->setEnabled(false);
        for (auto *edit : {to,cc,subject}) edit->setReadOnly(true);
        body->setReadOnly(true);
        hint->setText("Отправка…");
        QFutureWatcher<QString> watcher;
        QEventLoop loop;
        QObject::connect(&watcher,&QFutureWatcher<QString>::finished,&loop,&QEventLoop::quit);
        watcher.setFuture(QtConcurrent::run([account,mail]{return submit(account,mail);}));
        loop.exec();
        dialog.sending=false;
        error = watcher.result();
        if (error.isEmpty()) {
            sent(mail.bytes);
            dialog.accept();
        } else {
            hint->setText(error);
            for (auto *edit : {to,cc,subject}) edit->setReadOnly(false);
            body->setReadOnly(false);
            send->setEnabled(true);
        }
    });
    dialog.exec();
}
