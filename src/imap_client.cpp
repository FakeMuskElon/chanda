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

void ImapClient::refresh() {
    if (!ready())
        return;
    count = 0;
    emit listing();
    send(Phase::Examine, "EXAMINE INBOX");
}

void ImapClient::fetch(quint32 uid) {
    if (!ready() || !uid)
        return;
    requested = uid;
    send(Phase::Message, "UID FETCH " + QByteArray::number(uid) + " (UID BODY.PEEK[])");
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

void ImapClient::line(const QByteArray &data) {
    // A FETCH literal may contain arbitrary text, including apparent IMAP commands.
    // Parse exactly its advertised byte count before looking for tags or UIDs.
    if (!fetchLine.isEmpty()) {
        static const QRegularExpression uidPattern(R"(\bUID\s+(\d+)\b)", QRegularExpression::CaseInsensitiveOption);
        const auto uid = uidPattern.match(QString::fromLatin1(fetchLine + ' ' + data)).captured(1).toUInt();
        fetchLine.clear();
        if (!uid || !data.trimmed().endsWith(')'))
            return fail("Не удалось разобрать письмо IMAP.");
        if (phase == Phase::Headers)
            emit header(uid, literal);
        else if (phase == Phase::Message && uid == requested) {
            requested = 0;
            emit message(uid, literal);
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
    if (phase == Phase::Examine && upper.startsWith("* ") && upper.endsWith(" EXISTS"))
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
    if (upper.split(' ').value(1) != "OK")
        return fail(phase == Phase::Login ? "Не удалось войти. Проверьте логин, пароль и разрешение на вход по IMAP."
                                         : "Сервер отклонил запрос IMAP.");
    timeout.stop();
    tag.clear();
    if (phase == Phase::Login) {
        phase = Phase::Ready;
        refresh();
    } else if (phase == Phase::Examine && count > 0) {
        const auto range = QByteArray::number(count > 50 ? count - 49 : 1) + ':' + QByteArray::number(count);
        send(Phase::Headers, "FETCH " + range + " (UID BODY.PEEK[HEADER.FIELDS (FROM DATE SUBJECT)])");
    } else if (phase == Phase::Message && requested) {
        fail("Письмо недоступно. Переподключитесь к ящику.");
    } else {
        phase = Phase::Ready;
        emit finished();
    }
}
