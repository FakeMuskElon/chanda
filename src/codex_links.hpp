#pragma once

#include <QString>
#include <functional>

class QTextBrowser;
class QPlainTextEdit;
class QUrl;

namespace CodexLinks {
using ImageRenderer = std::function<QString(const QUrl &, const QString &)>;
QString toHtml(const QString &message, const QString &folder, const ImageRenderer &image = {});
void installStyle(QTextBrowser *view);
void installQuoteStyle(QPlainTextEdit *editor);
}
