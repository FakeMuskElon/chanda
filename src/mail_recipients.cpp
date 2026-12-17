#include "mail_recipients.hpp"

#include <algorithm>
#include <QCompleter>
#include <QDrag>
#include <QDropEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStringListModel>
#include <QSyntaxHighlighter>
#include <QTextBlock>
#include <QToolButton>
#include <QUrl>

namespace Compose {
namespace {
QString display(const QString &email, const QString &name) {
    return name.isEmpty() ? email : name + " <" + email + ">";
}

QStringList entries(const QLineEdit *field) {
    static const QRegularExpression separators("[,;\\s]+");
    return field->text().split(separators, Qt::SkipEmptyParts);
}

void removeAddress(QLineEdit *field, const QString &email) {
    auto values = entries(field);
    if (values.removeIf([&](const QString &value) { return !value.compare(email,Qt::CaseInsensitive); }))
        field->setText(values.join(", "));
}

// Keep unfinished entries for validation in the review step.
bool moveAddress(QLineEdit *dest, QLineEdit *source, const QString &email) {
    if (dest->isReadOnly() || source->isReadOnly() || addresses(email)!=QStringList{email}) return false;
    if (!entries(dest).contains(email,Qt::CaseInsensitive)) {
        const auto text = dest->text().trimmed();
        const auto next = text + (text.isEmpty() || text.endsWith(',') || text.endsWith(';') ? "" : ", ") + email;
        if (next.size()>dest->maxLength()) return false;
        dest->setText(next);
    }
    removeAddress(source,email);
    return true;
}

class ContactList final : public QListWidget {
public:
    QLineEdit *field = nullptr;
    void startDrag(Qt::DropActions) override {
        const auto *item = currentItem();
        if (!item || field->isReadOnly()) return;
        auto *drag = new QDrag(this);
        drag->setMimeData(new RecipientDrag(field,item->data(Qt::UserRole).toString(),
                                           item->data(Qt::UserRole+1).toString()));
        drag->setPixmap(viewport()->grab(visualItemRect(item)));
        drag->exec(Qt::MoveAction | Qt::CopyAction, Qt::MoveAction);
        drag->deleteLater();
    }
    void keyPressEvent(QKeyEvent *event) override {
        if (currentItem() && !field->isReadOnly() &&
            (event->key()==Qt::Key_Delete || event->key()==Qt::Key_Backspace)) {
            removeAddress(field,currentItem()->data(Qt::UserRole).toString());
            return;
        }
        QListWidget::keyPressEvent(event);
    }
};

class RecipientRow final : public QWidget {
public:
    RecipientRow(QLineEdit *edit, QLineEdit *peer, const Contacts &contacts)
        : field(edit), other(peer), book(contacts) {
        auto *row = new QHBoxLayout(this);
        row->setContentsMargins(0,0,0,0);
        row->setSpacing(4);
        row->addWidget(field);
        cards = new ContactList;
        cards->field=field;
        cards->setObjectName(field->objectName()+"Cards");
        cards->setFlow(QListView::LeftToRight);
        cards->setWrapping(false);
        cards->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
        cards->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        cards->setDragEnabled(true);
        cards->viewport()->setCursor(Qt::OpenHandCursor);
        cards->setEditTriggers(QAbstractItemView::NoEditTriggers);
        cards->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        row->addWidget(cards,1);
        add = new QToolButton;
        add->setObjectName(field->objectName()+"Add");
        add->setText("+");
        add->setToolTip("Добавить получателя или изменить список");
        row->addWidget(add);
        setAcceptDrops(true);
        for (auto *w : QList<QWidget*>{this,field,cards->viewport(),add}) {
            w->setAcceptDrops(true);
            w->installEventFilter(this);
        }
        connect(add,&QToolButton::clicked,this,[this]{ editAddress({}); });
        connect(cards,&QListWidget::itemDoubleClicked,this,[this](QListWidgetItem *item) {
            editAddress(item->data(Qt::UserRole).toString());
        });
        connect(field,&QLineEdit::editingFinished,this,[this]{ showCards(); });
        connect(field,&QLineEdit::textChanged,this,[this] {
            // A completer or the review dialog can temporarily own system focus.
            if (field->isHidden() || window()->focusWidget()!=field) showCards();
        });
        if (auto *picker=field->findChild<QCompleter*>())
            connect(picker,qOverload<const QString &>(&QCompleter::activated),this,[this]{ showCards(); });
        connect(cards->horizontalScrollBar(),&QScrollBar::rangeChanged,this,[this]{ fitHeight(); });
        showCards();
    }
private:
    void fitHeight() {
        const int height = qMax(fontMetrics().height()+16, cards->sizeHintForRow(0)+6);
        auto *bar=cards->horizontalScrollBar();
        cards->setFixedHeight(height+(bar->maximum()>0 ? bar->sizeHint().height() : 0));
    }
    void editAddress(const QString &email) {
        if (field->isReadOnly()) return;
        const QSignalBlocker guard(field);
        const auto values=entries(field);
        const auto normalized=values.join(", ");
        if (normalized.size()<=field->maxLength() && field->text()!=normalized)
            field->setText(normalized);
        cards->hide();
        add->hide();
        field->show();
        field->setFocus();
        if (email.isEmpty()) {
            field->setCursorPosition(field->text().size());
            field->insert(", ");
        } else {
            int offset=0;
            for (const auto &value : values) {
                if (value==email) break;
                offset+=value.size()+2;
            }
            field->setSelection(offset,email.size());
        }
    }
    void showCards() {
        const auto values=entries(field);
        const bool valid=!values.isEmpty() && std::all_of(values.cbegin(),values.cend(),[](const QString &s){
            return addresses(s)==QStringList{s};
        });
        cards->clear();
        if (valid) {
            for (const auto &email : values) {
                const auto name=book.names.value(email.toLower());
                auto *item = new QListWidgetItem(display(email,name),cards);
                item->setData(Qt::UserRole,email);
                item->setData(Qt::UserRole+1,name);
                item->setToolTip(Qt::convertFromPlainText(item->text()+"\nПеретащите в другое поле или в письмо. Двойной щелчок — изменить, Delete — убрать."));
            }
            fitHeight();
        }
        field->setVisible(!valid);
        cards->setVisible(valid);
        add->setVisible(valid);
    }
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (watched==field && event->type()==QEvent::KeyPress) {
            const auto key=static_cast<QKeyEvent*>(event)->key();
            if (key==Qt::Key_Enter || key==Qt::Key_Return) {
                showCards();
                if (cards->isVisible()) {
                    if (auto *picker=field->findChild<QCompleter*>()) picker->popup()->hide();
                    cards->setFocus();
                }
                return true;
            }
        }
        if (event->type()==QEvent::DragEnter || event->type()==QEvent::DragMove || event->type()==QEvent::Drop) {
            auto *drop=static_cast<QDropEvent*>(event);
            if (auto *drag=dynamic_cast<const RecipientDrag*>(drop->mimeData())) {
                if (drag->source==other && !field->isReadOnly() && !other->isReadOnly() &&
                    entries(other).contains(drag->email,Qt::CaseInsensitive)) {
                    if (event->type()!=QEvent::Drop || moveAddress(field,other,drag->email)) {
                        drop->setDropAction(Qt::MoveAction);
                        drop->accept();
                        if (event->type()==QEvent::Drop) showCards();
                    }
                } else drop->ignore();
                return true;
            }
        }
        return QWidget::eventFilter(watched,event);
    }
    QLineEdit *field, *other;
    const Contacts &book;
    ContactList *cards;
    QToolButton *add;
};

// Keep the identity in the document (including its undo history). An edited
// name must never remain a link to a different person.
QString intactMention(const QTextFragment &fragment) {
    const auto tag=fragment.charFormat().property(QTextFormat::UserProperty+1).toString();
    if (tag.isEmpty()) return {};
    const auto text=fragment.text();
    if (!text.startsWith(tag)) return {};
    if (text.size()>tag.size() && text.at(tag.size()).isLetterOrNumber()) return {};
    return tag;
}

class MentionStyle final : public QSyntaxHighlighter {
public:
    explicit MentionStyle(QPlainTextEdit *edit) : QSyntaxHighlighter(edit->document()),editor(edit) {
        edit->installEventFilter(this);
    }
private:
    bool eventFilter(QObject *,QEvent *event) override {
        if (event->type()==QEvent::PaletteChange) rehighlight();
        return false;
    }
    void highlightBlock(const QString &) override {
        const auto block=currentBlock();
        QTextCharFormat style;
        style.setFontWeight(QFont::DemiBold);
        style.setForeground(editor->palette().link());
        for (auto it=block.begin();!it.atEnd();++it) {
            const auto fragment=it.fragment();
            const auto label=intactMention(fragment);
            if (!label.isEmpty()) setFormat(fragment.position()-block.position(),label.size(),style);
        }
    }
    QPlainTextEdit *editor;
};
}

RecipientDrag::RecipientDrag(QLineEdit *field, QString address, QString displayName)
    : source(field),email(address),name(displayName) {
    setText(display(email,name));
}

QWidget *recipientRow(QLineEdit *field, QLineEdit *other, const Contacts &book) {
    return new RecipientRow(field,other,book);
}

LetterBody::LetterBody(QWidget *parent,QLineEdit *primary,QLineEdit *copy,QLineEdit *sender,const Contacts &contacts)
    : QPlainTextEdit(parent),to(primary),cc(copy),from(sender),book(contacts),picker(new QCompleter(this)) {
    new MentionStyle(this);
    setPlaceholderText("Текст письма. Введите @ и выберите контакт, чтобы обратиться к нему.");
    picker->setWidget(this);
    picker->setObjectName("mailMentions");
    picker->setModel(new QStringListModel(picker));
    picker->setCaseSensitivity(Qt::CaseInsensitive);
    picker->setFilterMode(Qt::MatchContains);
    picker->setMaxVisibleItems(8);
    connect(picker,qOverload<const QString &>(&QCompleter::activated),this,[this](const QString &row) {
        const int start=mentionStart();
        if (start<0 || isReadOnly()) return;
        const auto email=row.section(' ',0,0);
        auto cursor=textCursor();
        cursor.setPosition(start,QTextCursor::KeepAnchor);
        mention(cursor,email,book.names.value(email.toLower()),false);
    });
}

int LetterBody::mentionStart() const {
    const auto cursor=textCursor();
    if (cursor.hasSelection()) return -1;
    const auto before=cursor.block().text().left(cursor.positionInBlock());
    static const QRegularExpression tag(R"((?:^|[\s(\[«])(@[\p{L}\p{M}\d_.'+\-]*(?: [\p{L}\p{M}\d_.'+\-]*){0,2})$)");
    const auto match=tag.match(before);
    if (!match.hasMatch()) return -1;
    const auto start=cursor.block().position()+match.capturedStart(1);
    QTextCursor token(document());
    token.setPosition(start+1);
    if (token.charFormat().hasProperty(QTextFormat::UserProperty+1)) return -1;
    return int(start);
}

void LetterBody::suggest() {
    const int start=mentionStart();
    if (start<0 || isReadOnly()) { picker->popup()->hide(); return; }
    auto cursor=textCursor();
    cursor.setPosition(start+1,QTextCursor::KeepAnchor);
    auto candidates=book;
    candidates.remember(entries(cc)+entries(to));
    auto *model=static_cast<QStringListModel*>(picker->model());
    model->setStringList(candidates.suggestions({from->text().trimmed()}));
    picker->setCompletionPrefix(cursor.selectedText());
    if (!picker->completionCount()) { picker->popup()->hide(); return; }
    auto rect=cursorRect();
    rect.setWidth(qMin(450,viewport()->width()));
    picker->complete(rect);
    picker->popup()->setCurrentIndex(picker->completionModel()->index(0,0));
}

void LetterBody::keyPressEvent(QKeyEvent *event) {
    if (picker->popup()->isVisible() && (event->key()==Qt::Key_Return || event->key()==Qt::Key_Enter ||
        event->key()==Qt::Key_Tab || event->key()==Qt::Key_Escape)) {
        event->ignore();
        return;
    }
    QPlainTextEdit::keyPressEvent(event);
    if (event->key()==Qt::Key_Backspace || (!event->text().isEmpty() && event->text().front().isPrint()))
        suggest();
    else picker->popup()->hide();
}

void LetterBody::inputMethodEvent(QInputMethodEvent *event) {
    QPlainTextEdit::inputMethodEvent(event);
    if (!event->commitString().isEmpty()) suggest();
}

void LetterBody::mention(QTextCursor cursor,const QString &email,const QString &name,bool withAddress) {
    if (!moveAddress(to,cc,email)) return;
    const QString label="@"+(withAddress ? display(email,name) : name.isEmpty() ? email : name);
    QTextCharFormat format;
    format.setProperty(QTextFormat::UserProperty,email);
    format.setProperty(QTextFormat::UserProperty+1,label);
    cursor.beginEditBlock();
    cursor.insertText(label,format);
    const auto after=document()->characterAt(cursor.position());
    if (cursor.atBlockEnd() || (!after.isSpace() && !after.isPunct()))
        cursor.insertText(" ",QTextCharFormat());
    else cursor.setCharFormat(QTextCharFormat());
    cursor.endEditBlock();
    setTextCursor(cursor);
    setFocus();
}

QList<OutgoingMail::Mention> LetterBody::mentions() const {
    QList<OutgoingMail::Mention> result;
    for (auto block=document()->begin();block.isValid();block=block.next()) {
        for (auto it=block.begin();!it.atEnd();++it) {
            auto fragment=it.fragment();
            const auto format=fragment.charFormat();
            const auto label=intactMention(fragment);
            if (!label.isEmpty())
                result.append({fragment.position(),label,format.property(QTextFormat::UserProperty).toString()});
        }
    }
    return result;
}

void LetterBody::dropEvent(QDropEvent *event) {
    if (auto *drag=dynamic_cast<const RecipientDrag*>(event->mimeData())) {
        if (isReadOnly() || (drag->source!=to && drag->source!=cc)) { event->ignore(); return; }
        mention(cursorForPosition(event->position().toPoint()),drag->email,drag->name,true);
        event->setDropAction(Qt::CopyAction);
        event->accept();
    } else QPlainTextEdit::dropEvent(event);
}

bool LetterBody::canInsertFromMimeData(const QMimeData *mime) const {
    return mime->hasUrls() || QPlainTextEdit::canInsertFromMimeData(mime);
}

void LetterBody::insertFromMimeData(const QMimeData *mime) {
    QStringList paths;
    for (const auto &url : mime->urls())
        if (url.isLocalFile()) paths.append(url.toLocalFile());
    if (!paths.isEmpty() && attach && !isReadOnly()) attach(paths);
    else QPlainTextEdit::insertFromMimeData(mime);
}
}
