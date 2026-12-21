#pragma once

#include "mail_compose.hpp"
#include <QMimeData>
#include <QPlainTextEdit>
#include <QPointer>

class QLineEdit;
class QCompleter;

namespace Compose {
// Only an explicit drag inside this editor can change its delivery list.
struct RecipientDrag final : QMimeData {
    RecipientDrag(QLineEdit *field, QString address, QString displayName);
    QPointer<QLineEdit> source;
    QString email, name;
};

QWidget *recipientRow(QLineEdit *field, QLineEdit *other, const Contacts &book);

class LetterBody final : public QPlainTextEdit {
public:
    LetterBody(QWidget *parent, QLineEdit *to, QLineEdit *cc, QLineEdit *from, const Contacts &book);
    QList<OutgoingMail::Mention> mentions() const;
    std::function<void(const QStringList &)> attach;
protected:
    void keyPressEvent(QKeyEvent *event) override;
    void inputMethodEvent(QInputMethodEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    bool canInsertFromMimeData(const QMimeData *data) const override;
    void insertFromMimeData(const QMimeData *data) override;
private:
    void suggest();
    int mentionStart() const;
    void mention(QTextCursor cursor, const QString &email, const QString &name, bool withAddress);
    QLineEdit *to, *cc, *from;
    const Contacts &book;
    QCompleter *picker;
};
}
