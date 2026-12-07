#pragma once

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

namespace Portable {
inline QString dataDirectory() {
    const QDir application(QCoreApplication::applicationDirPath());
    if (QFileInfo(application.filePath("Chanda.portable")).isFile())
        return application.filePath("data");
    return {};
}
}
