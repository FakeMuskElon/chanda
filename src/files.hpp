#pragma once

#include <QDateTime>
#include <QImage>
#include <QHash>
#include <QList>
#include <QStringList>
#include <atomic>
#include <memory>

namespace Files {

struct Location {
    QString path;
    QString archiveFolder;
    bool archive = false;
    bool operator==(const Location &) const = default;
};

struct Entry {
    QString name;
    QString path;
    QString relative;
    QDateTime modified;
    qint64 size = 0;
    bool directory = false;
    bool link = false;
    int zipIndex = -1;
};

struct Filter {
    QStringList types;
    QString from, to, min, max;
    bool active() const;
};

struct Listing {
    QList<Entry> entries;
    QHash<QString, int> available;
    QString error;
    bool limited = false;
    int skipped = 0;
};

struct Preview {
    QString text;
    QImage image;
};

using Cancel = std::shared_ptr<std::atomic_bool>;
QString category(const Entry &entry);
QStringList categories();
bool opensAsText(const QString &path);
bool parseFilter(const Filter &filter, QDate &from, QDate &to, qint64 &min, qint64 &max);
Listing list(const Location &where, const QString &query, bool deep, bool hidden, const Cancel &cancel,
             const Filter &filter = {});
Preview preview(const Location &where, const Entry &entry);
QString extract(const Location &where, const Entry &entry, const QString &destination);
bool validName(const QString &part);
QString createZip(const QStringList &paths, const QString &destination);
QString unpackZip(const QString &archive, const QString &destination);
QString transfer(const QString &source, const QString &destination, bool move, bool replace);
QString collisionFree(const QString &path);
QString terminal(const QString &path);
QByteArray archiveMember(const QString &archive, const QString &member, int maximumBytes);

} // namespace Files
