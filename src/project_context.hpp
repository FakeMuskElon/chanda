#pragma once
#include <QDir>

namespace ProjectContext {
QDir root(const QString &folder);
QString save(const QDir &root, const QString &note, QString &error);
QString read(const QDir &root, const QString &path, QString &error);
}
