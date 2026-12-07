#pragma once

#include <QStringList>

class QWidget;

namespace MediaRuntime {
const QStringList &extensions();
QWidget *open(const QString &path, QWidget *parent, QString &error);
}
