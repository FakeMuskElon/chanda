#pragma once

#include <QDateTime>
#include <QObject>
#include <QSslSocket>
#include <QTimer>

class ImapClient final : public QObject {
    Q_OBJECT
public:
    explicit ImapClient(QObject *parent);
    ~ImapClient() override;
    void open(const QString &host, quint16 port, const QString &user, const QString &password);
    void refresh(const QByteArray &folder = {}, int limit = 100);
    void appendSent(const QByteArray &folder, const QByteArray &mail);
    static QString decodeFolder(const QByteArray &wire);
    static QDateTime internalDate(const QString &fetch);
    void fetch(quint32 uid);
    void markOpened(quint32 uid);
    void close();
    bool ready() const;

signals:
    void authenticated();
    void error(const QString &text);
    void listing();
    void folderFound(const QByteArray &wire, const QString &separator, const QByteArray &flags);
    void inboxStatus(quint32 next, int unread);
    void header(quint32 uid, const QByteArray &raw, bool unread, const QDateTime &receivedAt);
    void copyFinished(bool success);
    void message(quint32 uid, const QByteArray &raw);
    void readStatus(quint32 uid, bool success);
    void finished();

private:
    enum class Phase { Offline, Greeting, Login, Folders, Status, Append, Select, MarkRead, Headers, Ready, Message };
    void send(Phase next, const QByteArray &command);
    void read();
    void line(const QByteArray &data);
    void fail(const QString &reason);

    QSslSocket socket;
    QTimer timeout;
    Phase phase = Phase::Offline;
    QByteArray login, tag, buffer, fetchLine, literal;
    QByteArray mailbox = "INBOX", outgoing;
    int limit = 100;
    int serial = 0;
    qsizetype remaining = 0, received = 0;
    quint32 count = 0, requested = 0, opened = 0;
};
