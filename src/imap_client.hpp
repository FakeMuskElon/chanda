#pragma once

#include <QObject>
#include <QSslSocket>
#include <QTimer>

class ImapClient final : public QObject {
    Q_OBJECT
public:
    explicit ImapClient(QObject *parent);
    ~ImapClient() override;
    void open(const QString &host, quint16 port, const QString &user, const QString &password);
    void refresh();
    void fetch(quint32 uid);
    void close();
    bool ready() const;

signals:
    void error(const QString &text);
    void listing();
    void header(quint32 uid, const QByteArray &raw);
    void message(quint32 uid, const QByteArray &raw);
    void finished();

private:
    enum class Phase { Offline, Greeting, Login, Examine, Headers, Ready, Message };
    void send(Phase next, const QByteArray &command);
    void read();
    void line(const QByteArray &data);
    void fail(const QString &reason);

    QSslSocket socket;
    QTimer timeout;
    Phase phase = Phase::Offline;
    QByteArray login, tag, buffer, fetchLine, literal;
    int serial = 0;
    qsizetype remaining = 0, received = 0;
    quint32 count = 0, requested = 0;
};
