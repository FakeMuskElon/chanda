#pragma once

#include <QImage>
#include <QString>

struct CodexSource {
    static constexpr int textLimit = 80000;

    QString title;
    QString location;
    QString note;
    QString text;
    QImage image;
};
