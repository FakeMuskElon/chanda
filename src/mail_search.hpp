#pragma once
#include <QJsonObject>
#include <QMap>

namespace MailSearch {
struct Session {
    QString host,user,password;
    quint16 port;
    QMap<QString,QByteArray> folders;
};
QJsonObject spec();
QJsonObject run(const Session &session,const QJsonObject &args);
QJsonObject response(const QJsonObject &data);
}
