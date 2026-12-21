#pragma once

#include <QDir>
#include <QUrl>
#include <QVersionNumber>
#include <functional>

class QDialog;
class QWidget;

namespace Updates {
struct Release {
    QVersionNumber version;
    QUrl download;
    QByteArray sha256;
    qint64 size = 0;
};

QString architecture();
Release latest(const QByteArray &json, const QString &arch, QString &error);
bool trustedRedirect(const QUrl &url);
QString prepare(const QString &archive, const QDir &stage, const Release &release);
QString install(const QDir &payload, const QDir &bin, const QDir &backup, const std::function<bool()> &launch);
QWidget *page(QDialog *settings, QWidget *window);
#ifdef Q_OS_WIN
int apply(qint64 parentPid);
void cleanUp(const QString &ticket);
#endif
}
