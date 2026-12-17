#pragma once
#include "mail_message.hpp"
#include <QStringList>
#include <QMap>
#include <functional>
class QWidget;

struct MailAccount {
    QString host, user, password, from;
    quint16 port = 587;
};

struct OutgoingMail {
    struct Mention { int position; QString text, email; };
    QString from, to, cc, subject, body, parentId;
    QList<Mention> mentions;
    QStringList recipients;
    QList<MailAttachment> attachments;
    QByteArray bytes;
    QString prepare();
};

namespace Compose {
struct Contacts {
    QMap<QString, QString> names;
    QStringList recent;
    void add(const MailMessage &letter);
    void remember(const QStringList &recipients);
    QStringList suggestions(const QStringList &excluded) const;
};
enum Mode { New, Reply, All, Forward };
QStringList addresses(const QString &header);
QString submit(const MailAccount &account, const OutgoingMail &mail);
void open(QWidget *parent, const MailAccount &account, Mode mode, const MailMessage &letter,
          const QString &answer, std::function<void(const QByteArray &)> sent, Contacts contacts = {});
}
