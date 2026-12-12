#pragma once

#include <QString>

class QTextBrowser;

namespace CodexLinks {
QString toHtml(const QString &message, const QString &folder);
void installStyle(QTextBrowser *view);
}
