#pragma once

#include <QStringList>

class QWidget;
class MediaPage;

namespace MediaRuntime {
const QStringList &extensions();
MediaPage *open(QWidget *parent, QString &error);
}
