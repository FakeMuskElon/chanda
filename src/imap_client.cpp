#include "imap_client.hpp"
#include "mail_message.hpp"
#include <QRegularExpression>

namespace {
QByteArray quote(const QString &value) {
    auto bytes = value.toUtf8();
    bytes.replace("\\", "\\\\").replace("\"", "\\\"");
    return '"' + bytes + '"';
}
}

ImapClient::ImapClient(QObject *parent) : QObject(parent) {
    timeout.setSingleShot(true);
    timeout.setInterval(45000);
    connect(&timeout, &QTimer::timeout, this, [this] { fail("Почтовый сервер не отвечает."); });
    socket.setPeerVerifyMode(QSslSocket::VerifyPeer);
    socket.setReadBufferSize(256 * 1024);
    connect(&socket, &QSslSocket::readyRead, this, &ImapClient::read);
    connect(&socket, &QSslSocket::errorOccurred, this, [this] { fail(socket.errorString()); });
    connect(&socket, &QSslSocket::disconnected, this, [this] { fail("Соединение с почтой закрыто."); });
}

ImapClient::~ImapClient() { close(); }

void ImapClient::open(const QString &host, quint16 port, const QString &user, const QString &password) {
    close();
    const QRegularExpression invalid("[\\x00-\\x1f\\x7f]");
    if (host.isEmpty() || user.isEmpty() || password.isEmpty() || !port ||
        host.contains(invalid) || user.contains(invalid) || password.contains(invalid)) {
        emit error("Проверьте сервер, логин и пароль.");
        return;
    }
    phase = Phase::Greeting;
    login = "LOGIN " + quote(user) + ' ' + quote(password);
    timeout.start();
    socket.connectToHostEncrypted(host, port);
}

void ImapClient::close() {
    phase = Phase::Offline;
    timeout.stop();
    socket.abort();
    tag.clear();
    outgoing.clear();
    buffer.clear();
    login.clear();
    fetchLine.clear();
    literal.clear();
    remaining = received = 0;
}

bool ImapClient::ready() const { return phase == Phase::Ready; }

void ImapClient::fail(const QString &reason) {
    if (phase == Phase::Offline)
        return;
    close();
    emit error(reason);
}

QString ImapClient::decodeFolder(const QByteArray &wire) {
    QString result;
    for (qsizetype i = 0; i < wire.size();) {
        auto amp = wire.indexOf('&', i);
        if (amp < 0) amp = wire.size();
        result += QString::fromUtf8(wire.mid(i, amp - i));
        if (amp == wire.size()) break;
        auto end = wire.indexOf('-', amp);
        if (end < 0) return QString::fromUtf8(wire);
        if (end == amp + 1) result += '&';
        else {
            const auto raw = QByteArray::fromBase64(wire.mid(amp + 1, end - amp - 1).replace(',', '/'));
            for (qsizetype n = 0; n + 1 < raw.size(); n += 2)
                result += QChar(ushort((uchar(raw[n]) << 8) | uchar(raw[n+1])));
        }
        i = end + 1;
    }
    return result;
}

void ImapClient::appendSent(const QByteArray &folder, const QByteArray &mail) {
    if (!ready() || folder.isEmpty() || mail.isEmpty()) {
        emit copyFinished(false);
        return;
    }
    outgoing = mail;
    send(Phase::Append, "APPEND " + quote(QString::fromUtf8(folder)) + " (\\Seen) {" +
                        QByteArray::number(mail.size()) + '}');
}

void ImapClient::refresh(const QByteArray &folder, int requestedLimit) {
    if (!ready())
        return;
    if (!folder.isEmpty()) mailbox = folder;
    limit = qBound(1, requestedLimit, 2000);
    count = 0;
    emit listing();
    send(Phase::Status, "STATUS INBOX (UIDNEXT UNSEEN)");
}

void ImapClient::fetch(quint32 uid) {
    if (!ready() || !uid)
        return;
    opened = 0;
    requested = uid;
    send(Phase::Message, "UID FETCH " + QByteArray::number(uid) + " (UID BODY.PEEK[])");
}

void ImapClient::markOpened(quint32 uid) {
    if (phase == Phase::Message && uid == requested)
        opened = uid;
}

void ImapClient::send(Phase next, const QByteArray &command) {
    phase = next;
    received = 0;
    tag = "C" + QByteArray::number(++serial);
    timeout.start();
    socket.write(tag + ' ' + command + "\r\n");
}

void ImapClient::read() {
    if (!socket.isEncrypted() || phase == Phase::Offline)
        return;
    buffer += socket.readAll();
    while (!buffer.isEmpty() && phase != Phase::Offline) {
        if (remaining > 0) {
            const auto chunk = qMin(remaining, buffer.size());
            literal += buffer.left(chunk);
            buffer.remove(0, chunk);
            remaining -= chunk;
            continue;
        }
        const auto end = buffer.indexOf("\r\n");
        if (end > 65536 || (end < 0 && buffer.size() > 65536))
            return fail("Слишком длинная строка IMAP.");
        if (end < 0)
            return;
        const auto data = buffer.left(end);
        buffer.remove(0, end + 2);
        received += end + 2;
        if (received > MailMessage::maxBytes + 1024 * 1024)
            return fail("Превышен размер ответа IMAP.");
        line(data);
    }
}

QDateTime ImapClient::internalDate(const QString &fetch) {
    static const QRegularExpression pattern(R"rx(\bINTERNALDATE\s+" *([^"]+)")rx",
                                            QRegularExpression::CaseInsensitiveOption);
    return QDateTime::fromString(pattern.match(fetch).captured(1), "d-MMM-yyyy HH:mm:ss tt");
}

void ImapClient::line(const QByteArray &data) {
    // A FETCH literal may contain arbitrary text, including apparent IMAP commands.
    // Parse exactly its advertised byte count before looking for tags or UIDs.
    if (!fetchLine.isEmpty()) {
        static const QRegularExpression uidPattern(R"(\bUID\s+(\d+)\b)", QRegularExpression::CaseInsensitiveOption);
        const auto attributes = QString::fromLatin1(fetchLine + ' ' + data);
        const auto uid = uidPattern.match(attributes).captured(1).toUInt();
        const bool unread = !attributes.contains("\\Seen", Qt::CaseInsensitive);
        fetchLine.clear();
        if (!uid || !data.trimmed().endsWith(')'))
            return fail("Не удалось разобрать письмо IMAP.");
        if (phase == Phase::Headers)
            emit header(uid, literal, unread, internalDate(attributes));
        else if (phase == Phase::Message && uid == requested) {
            emit message(uid, literal);
            requested = 0;
        }
        literal.clear();
        return;
    }
    const auto upper = data.toUpper();
    if (upper.startsWith("* BYE"))
        return fail("Почтовый сервер закрыл соединение.");
    if (phase == Phase::Greeting) {
        if (!upper.startsWith("* OK"))
            return fail("Сервер не подтвердил готовность IMAP.");
        send(Phase::Login, login);
        login.clear();
        return;
    }
    if (phase == Phase::Folders && upper.startsWith("* LIST ")) {
        static const QRegularExpression pattern(R"rx(^\* LIST \(([^)]*)\) (?:"(.)"|NIL) (.+)$)rx",
                                                QRegularExpression::CaseInsensitiveOption);
        auto m = pattern.match(QString::fromUtf8(data));
        if (m.hasMatch()) {
            auto wire = m.captured(3).toUtf8();
            if (wire.startsWith('"') && wire.endsWith('"'))
                wire = wire.mid(1, wire.size()-2).replace("\\\"", "\"").replace("\\\\", "\\");
            if (!wire.contains('\r') && !wire.contains('\n') && !wire.contains('\0'))
                emit folderFound(wire, m.captured(2), m.captured(1).toUpper().toLatin1());
        }
    }
    if (phase == Phase::Status && upper.startsWith("* STATUS ")) {
        const auto text = QString::fromLatin1(upper);
        emit inboxStatus(QRegularExpression("UIDNEXT (\\d+)").match(text).captured(1).toUInt(),
                         QRegularExpression("UNSEEN (\\d+)").match(text).captured(1).toInt());
    }
    if (phase == Phase::Append && data.startsWith('+') && !outgoing.isEmpty()) {
        socket.write(outgoing + "\r\n");
        outgoing.clear();
        return;
    }
    if (phase == Phase::Select && upper.startsWith("* ") && upper.endsWith(" EXISTS"))
        count = data.split(' ').value(1).toUInt();
    if ((phase == Phase::Headers || phase == Phase::Message) && upper.startsWith("* ") &&
        upper.contains(" FETCH ") && upper.endsWith('}')) {
        const auto pos = data.lastIndexOf('{');
        bool valid = false;
        const auto size = data.mid(pos + 1, data.size() - pos - 2).toLongLong(&valid);
        if (!valid || pos < 0 || size < 0 || size > MailMessage::maxBytes ||
            (phase == Phase::Headers && size > 128 * 1024) ||
            received + size > MailMessage::maxBytes + 1024 * 1024)
            return fail("Слишком большое письмо или заголовок. Предел для письма — 10 МиБ.");
        remaining = size;
        received += size;
        fetchLine = data;
        return;
    }
    if (tag.isEmpty() || !data.startsWith(tag + ' '))
        return;
    if (phase == Phase::Append) {
        timeout.stop();
        tag.clear();
        outgoing.clear();
        phase = Phase::Ready;
        emit copyFinished(upper.split(' ').value(1) == "OK");
        return;
    }
    if (phase == Phase::MarkRead) {
        timeout.stop();
        tag.clear();
        phase = Phase::Ready;
        emit readStatus(opened, upper.split(' ').value(1) == "OK");
        emit finished();
        return;
    }
    if (phase != Phase::Status && upper.split(' ').value(1) != "OK")
        return fail(phase == Phase::Login ? "Не удалось войти. Проверьте логин, пароль и разрешение на вход по IMAP."
                                         : "Сервер отклонил запрос IMAP.");
    timeout.stop();
    tag.clear();
    if (phase == Phase::Login) {
        emit authenticated();
        send(Phase::Folders, "LIST \"\" \"*\"");
    } else if (phase == Phase::Status) {
        send(Phase::Select, "SELECT " + quote(QString::fromUtf8(mailbox)));
    } else if (phase == Phase::Folders) {
        mailbox = "INBOX";
        phase = Phase::Ready;
        refresh();
    } else if (phase == Phase::Select && count > 0) {
        const auto range = QByteArray::number(count > quint32(limit) ? count - limit + 1 : 1) + ':' + QByteArray::number(count);
        send(Phase::Headers, "FETCH " + range + " (UID FLAGS INTERNALDATE BODY.PEEK[HEADER.FIELDS (FROM DATE SUBJECT TO CC REPLY-TO MESSAGE-ID)])");
    } else if (phase == Phase::Message && opened) {
        send(Phase::MarkRead, "UID STORE " + QByteArray::number(opened) + " +FLAGS.SILENT (\\Seen)");
    } else if (phase == Phase::Message && requested) {
        fail("Письмо недоступно. Переподключитесь к ящику.");
    } else {
        phase = Phase::Ready;
        emit finished();
    }
}
