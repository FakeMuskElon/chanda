#pragma once

#include <QList>
#include <QUrl>

namespace Calendar::Dav {
enum class Access { Unknown, ReadOnly, Create };
struct Collection {
    QString name;
    QUrl url;
    Access access;
};
struct Listing {
    QList<Collection> calendars;
    QList<QUrl> homes;
    QUrl principal;
    bool valid = false;
    bool denied = false;
    bool rejectedUrl = false;
};

bool sameServer(const QUrl &url, const QUrl &base);
Listing parse(const QByteArray &data, const QUrl &base);
}
