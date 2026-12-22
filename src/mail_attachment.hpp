#pragma once
#include <QString>

class QWidget;
struct MailAttachment;

namespace MailAttachmentView {
bool external();
void setExternal(bool enabled);
bool canOpen(const QString &name);
void open(QWidget *parent, const MailAttachment &part);
}
