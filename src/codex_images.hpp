#pragma once

#include <QCache>
#include <QImage>
#include <QJsonArray>
#include <QTextBrowser>

namespace CodexImages {
QJsonArray fromItem(const QJsonObject &item, const QString &thread);
QUrl file(const QJsonObject &message);
}

class CodexTranscript final : public QTextBrowser {
public:
    using QTextBrowser::QTextBrowser;
    QString imageHtml(const QUrl &file, const QString &label);

protected:
    QVariant loadResource(int type, const QUrl &url) override;

private:
    QImage preview(const QUrl &file);
    QCache<QString, QImage> previews{16 * 1024}; // Cost in KiB.
};
