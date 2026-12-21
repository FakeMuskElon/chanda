#pragma once
#include "mail_compose.hpp"
#include <QDateTime>
#include <QUrl>

class QNetworkAccessManager;

namespace Calendar {
struct Meeting {
    QString subject, place, notes, attendees;
    QDateTime start;
    int minutes = 60;
    bool foundDate = false, foundTime = false, moscow = false, quotedTime = false;
    QByteArray ics(const QString &uid, const QString &organizer, bool invite) const;
};
Meeting suggest(const MailMessage &letter, const QString &self, QDateTime now);
void open(QWidget *parent, QString host, MailAccount account, const MailMessage &letter);
void open(QWidget *parent, QString host, MailAccount account, const MailMessage &letter, QNetworkAccessManager &net);
}
