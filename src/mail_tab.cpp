#include "mail_tab.hpp"
#include "codex.hpp"
#include <QTextBrowser>
#include <QStackedLayout>
#include <QTreeWidgetItemIterator>
#include "mail_calendar.hpp"
#include "mail_credentials.hpp"
#include "codex_source.hpp"
#include "imap_client.hpp"
#include "mail_task.hpp"
#include "files.hpp"
#include <QSaveFile>
#include "mail_attachment.hpp"

#include <QApplication>
#include <QComboBox>
#include <QTreeWidget>
#include <QToolButton>
#include <QTimer>
#include <QCheckBox>
#include <QMessageBox>
#include <QSignalBlocker>
#include <QDateTime>
#include <QGridLayout>
#include <QStyledItemDelegate>
#include <QPainter>
#include <QTextDocument>
#include <algorithm>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QTextEdit>
#include <QBuffer>
#include <QImageReader>
#include <QTextImageFormat>
#include <QPushButton>
#include <QSettings>
#include <QFile>
#include <utility>
#include <QSpinBox>
#include <QSplitter>
#include <QVBoxLayout>

namespace {
enum Section { Inbox, LocalLetters, Tasks };
enum MailRole { DateRole = Qt::UserRole + 4, UnreadRole, CountRole };

class MailCard final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem &opt, const QModelIndex &) const override {
        return {120, opt.fontMetrics.height() * 2 + 26};
    }
    void paint(QPainter *p, const QStyleOptionViewItem &opt, const QModelIndex &index) const override {
        p->save();
        const auto rect=opt.rect.adjusted(0,1,0,-1);
        const auto selected=opt.state.testFlag(QStyle::State_Selected);
        const bool unread=index.data(UnreadRole).toBool();
        const auto palette=opt.palette;
        const QColor ink=selected ? palette.highlightedText().color() : palette.text().color();
        p->setPen(Qt::NoPen);
        p->setBrush(selected ? palette.highlight() : palette.base());
        p->drawRoundedRect(rect,5,5);
        if (unread) {
            p->setBrush(QColor("#42b883"));
            p->drawEllipse(QPoint(rect.left()+8,rect.top()+17),3,3);
        }
        const int half=rect.height()/2;
        QRect line=rect.adjusted(16,3,-8,-half);
        auto date=index.data(DateRole).toString();
        auto count=index.data(CountRole).toInt();
        if (count>1) date=QString("×%1   ").arg(count)+date;
        p->setPen(ink);
        p->setFont(opt.font);
        p->drawText(line,Qt::AlignVCenter|Qt::AlignRight,date);
        const auto text=index.data().toString();
        auto sender=text.section('\n',1).section('<',0,0).trimmed();
        if (sender.isEmpty()) sender=text.section('\n',1);
        auto font=opt.font;
        font.setBold(unread);
        p->setFont(font);
        auto width=line.width()-opt.fontMetrics.horizontalAdvance(date)-8;
        p->drawText(line,Qt::AlignVCenter,p->fontMetrics().elidedText(sender,Qt::ElideRight,qMax(0,width)));
        p->setFont(opt.font);
        p->setOpacity(0.82);
        line.translate(0,half-4);
        p->drawText(line,Qt::AlignVCenter,opt.fontMetrics.elidedText(text.section('\n',0,0),Qt::ElideRight,line.width()));
        p->restore();
    }
};

QLabel *label(QWidget *parent) {
    auto *result = new QLabel(parent);
    result->setTextFormat(Qt::PlainText);
    result->setWordWrap(true);
    result->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return result;
}

QString subject(const MailMessage &letter) {
    return letter.subject.isEmpty() ? QString("Без темы") : letter.subject;
}

QDateTime listDate(const MailMessage &letter) {
    return letter.receivedAt.isValid() ? letter.receivedAt : QDateTime::fromString(letter.date, Qt::RFC2822Date);
}
}

MailTab::MailTab(QWidget *parent) : QWidget(parent), imap(new ImapClient(this)) {
    setObjectName("mailTab");
    auto *layout = new QVBoxLayout(this);
    auto *toolbar = new QHBoxLayout;
    connectButton = new QPushButton("Подключить ящик…", this);
    connectButton->setObjectName("mailConnect");
    refresh = new QPushButton("Обновить", this);
    auto *load = new QPushButton("Открыть .eml…", this);
    auto *write = new QPushButton("Написать",this);
    toolbar->addWidget(write);
    auto *calendar = new QPushButton("Календарь",this);
    toolbar->addWidget(calendar);
    chatButton = new QPushButton("ИИ по почте",this);
    chatButton->setObjectName("mailboxChat");
    chatButton->setToolTip("Искать и обобщать письма из всех папок в Codex");
    toolbar->addWidget(chatButton);
    projectButton=new QPushButton("+ OpenProject",this);
    projectButton->setObjectName("mailToProject");
    projectButton->setToolTip("Создать задачу из письма или выделенного текста почтового чата");
    projectButton->hide();
    toolbar->addWidget(projectButton);
    connect(projectButton,&QPushButton::clicked,this,[this] {
        ProjectOrigin source;
        if (pages->currentIndex()!=0 && mailChat) {
            source.thread=mailChat->threadId();
            if (source.thread.isEmpty()) { notice->setText("Сначала отправьте запрос в почтовый чат."); return; }
            source.accountKey=chatAccount;
            if (auto *log=mailChat->findChild<QTextBrowser*>("codexTranscript"))
                source.excerpt=log->textCursor().selectedText().replace(QChar::ParagraphSeparator,'\n');
        } else {
            if (current.body.isEmpty()) { notice->setText("Сначала выберите письмо."); return; }
            source.letter=current;
            source.letter.attachments.clear();
            source.letter.body.truncate(CodexSource::textLimit);
        }
        emit createProjectTask(source);
    });
    chatButton->hide();
    connect(chatButton,&QPushButton::clicked,this,[this] {
        if (pages->currentIndex()!=0) {
            pages->setCurrentIndex(0);
            chatButton->setText("ИИ по почте");
            return;
        }
        if (!connected) account();
        if (connected) emit mailboxChatRequested();
    });
    const auto schedule = [this](MailMessage letter) {
        if (!connected) account();
        if (!connected) return;
        Calendar::open(this,imapHost,accountData,letter);
    };
    connect(calendar,&QPushButton::clicked,this,[schedule]{ schedule({}); });
    connect(write,&QPushButton::clicked,this,[this]{ compose(Compose::New,{}); });
    toolbar->addWidget(connectButton);
    forgetButton = new QPushButton("Забыть пароль",this);
    forgetButton->setObjectName("forgetMailPassword");
    forgetButton->hide();
    toolbar->addWidget(forgetButton);
    saveButton = new QPushButton("Сохранить вход",this);
    saveButton->setObjectName("saveMailLogin");
    saveButton->hide();
    toolbar->addWidget(saveButton);
    connect(saveButton,&QPushButton::clicked,this,[this] { persistAccount(true); });
    connect(forgetButton,&QPushButton::clicked,this,&MailTab::forgetPassword);
    toolbar->addWidget(refresh);
    toolbar->addWidget(load);
    auto *automatic = new QCheckBox("Каждую минуту",this);
    automatic->setChecked(true);
    toolbar->addWidget(automatic);
    auto *timer = new QTimer(this);
    connect(timer,&QTimer::timeout,this,[this,automatic] {
        if (automatic->isChecked() && imap->ready() && !composing)
            imap->refresh(mailbox,limit);
    });
    timer->start(60000);
    toolbar->addStretch();
    layout->addLayout(toolbar);
    notice = label(this);
    notice->setText("Подключите IMAP или откройте письмо с компьютера. Сохранённые задачи доступны без входа.");
    layout->addWidget(notice);

    auto *split = new QSplitter(this);
    folders = new QTreeWidget(split);
    folders->setObjectName("mailFolders");
    folders->setHeaderHidden(true);
    folders->setStyleSheet("QTreeView::item { min-height: 28px; }");
    folders->setIndentation(13);
    folders->setMinimumWidth(110);
    folders->setTextElideMode(Qt::ElideRight);
    resetFolders();
    connect(folders,&QTreeWidget::currentItemChanged,this,&MailTab::changeFolder);
    auto *left = new QWidget(split);
    auto *side = new QVBoxLayout(left);
    side->setContentsMargins(0, 0, 4, 0);
    order = new QComboBox(left);
    order->setObjectName("mailOrder");
    order->addItems({"Сначала новые","Сначала старые","По отправителю","Цепочки по теме","Отправитель + тема"});
    auto *listHeader = new QHBoxLayout;
    auto *folderToggle = new QToolButton(left);
    folderToggle->setObjectName("mailFolderToggle");
    folderToggle->setText("Папки");
    folderToggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    folderToggle->setCheckable(true);
    listHeader->addWidget(folderToggle);
    listHeader->addWidget(order,1);
    side->addLayout(listHeader);
    connect(order,&QComboBox::currentIndexChanged,this,&MailTab::reload);
    search = new QLineEdit(left);
    search->setPlaceholderText("Тема или отправитель");
    search->setClearButtonEnabled(true);
    side->addWidget(search);
    list = new QListWidget(left);
    list->setObjectName("mailList");
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setTextElideMode(Qt::ElideRight);
    list->setSpacing(2);
    list->setItemDelegate(new MailCard(list));
    side->addWidget(list, 1);
    more = new QPushButton("Показать ещё 100",left);
    more->hide();
    side->addWidget(more);
    connect(more,&QPushButton::clicked,this,[this] {
        if (imap->ready()) imap->refresh(mailbox,limit+=100);
    });

    auto *right = new QWidget(split);
    auto *reader = new QVBoxLayout(right);
    reader->setContentsMargins(6, 0, 0, 0);
    auto *commands = new QHBoxLayout;
    for (auto mode : {Compose::Reply, Compose::All, Compose::Forward}) {
        auto *button = new QPushButton(mode == Compose::Reply ? "Ответить" :
            mode == Compose::All ? "Ответить всем" : "Переслать",right);
        commands->addWidget(button);
        responseButtons << button;
        connect(button,&QPushButton::clicked,this,[this,mode]{ compose(mode,current); });
    }
    auto *meeting = new QPushButton("Встреча",right);
    meeting->setToolTip("Назначить встречу по письму в Kerio");
    commands->addWidget(meeting);
    responseButtons << meeting;
    connect(meeting,&QPushButton::clicked,this,[this,schedule]{ schedule(current); });
    reader->addLayout(commands);
    members = new QComboBox(right);
    members->setObjectName("mailMembers");
    members->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    members->hide();
    reader->addWidget(members);
    connect(members,&QComboBox::currentIndexChanged,this,&MailTab::showMember);
    title = label(right);
    auto font = title->font();
    font.setBold(true);
    title->setFont(font);
    details = label(right);
    reader->addWidget(title);
    reader->addWidget(details);
    preview = new QTextEdit(right);
    preview->setObjectName("mailPreview");
    preview->setReadOnly(true);
    preview->setPlaceholderText("Выберите письмо или задачу слева");
    reader->addWidget(preview, 1);
    attachmentPanel = new QWidget(right);
    auto *panel = new QGridLayout(attachmentPanel);
    panel->setContentsMargins(0,0,0,0);
    panel->addWidget(new QLabel("Вложения · отмеченные файлы будут доступны ИИ"),0,0,1,2);
    attachments = new QListWidget(attachmentPanel);
    attachments->setObjectName("mailAttachments");
    attachments->setMaximumHeight(96);
    panel->addWidget(attachments,1,0,2,1);
    auto *view = new QPushButton;
    auto *external = new QCheckBox("Открывать в программе по умолчанию", attachmentPanel);
    external->setObjectName("mailExternalAttachments");
    external->setToolTip("Для просмотра вложений используется временная копия. Для правок сохраните файл отдельно.");
    panel->addWidget(external,3,0,1,2);
    external->setChecked(MailAttachmentView::external());
    const auto updateView = [view](bool enabled) {
        view->setText(enabled ? "Открыть" : "Посмотреть");
    };
    updateView(external->isChecked());
    connect(external,&QCheckBox::toggled,this,[updateView](bool enabled) {
        MailAttachmentView::setExternal(enabled);
        updateView(enabled);
    });
    view->setObjectName("mailViewAttachment");
    auto *save = new QPushButton("Сохранить…");
    save->setObjectName("mailSaveAttachment");
    panel->addWidget(view,1,1);
    panel->addWidget(save,2,1);
    connect(view,&QPushButton::clicked,this,[this] { showAttachment(false); });
    connect(save,&QPushButton::clicked,this,[this] { showAttachment(true); });
    connect(attachments,&QListWidget::itemDoubleClicked,this,[this] { showAttachment(false); });
    attachmentPanel->hide();
    reader->addWidget(attachmentPanel);
    auto *actions = new QGridLayout;
    summary = new QPushButton("Выжимка", right);
    reply = new QPushButton("Черновик ответа", right);
    task = new QPushButton("Создать задачу", right);
    recap = new QPushButton("Что сделали?", right);
    summary->setObjectName("mailSummary");
    reply->setObjectName("mailReply");
    task->setObjectName("mailTask");
    recap->setObjectName("mailRecap");
    actions->addWidget(summary,0,0);
    actions->addWidget(reply,0,1);
    actions->addWidget(task,1,0);
    actions->addWidget(recap,1,1);
    reader->addLayout(actions);
    privacy = label(right);
    reader->addWidget(privacy);
    split->setSizes({180, 290, 480});
    split->setChildrenCollapsible(false);
    const auto showFolders = [this,folderToggle](bool visible) {
        folders->setVisible(visible);
        folderToggle->setArrowType(visible ? Qt::LeftArrow : Qt::RightArrow);
        folderToggle->setToolTip(visible ? "Скрыть папки" : "Показать папки");
    };
    QSettings mailPrefs(QSettings::IniFormat,QSettings::UserScope,"Listva","Listva C++");
    folderToggle->setChecked(mailPrefs.value("mail/foldersVisible",true).toBool());
    showFolders(folderToggle->isChecked());
    connect(folderToggle,&QToolButton::toggled,this,[showFolders](bool visible) {
        showFolders(visible);
        QSettings(QSettings::IniFormat,QSettings::UserScope,"Listva","Listva C++")
            .setValue("mail/foldersVisible",visible);
    });
    pages = new QStackedLayout;
    pages->addWidget(split);
    layout->addLayout(pages,1);

    connect(connectButton, &QPushButton::clicked, this, [this] {
        if (connected) {
            closeMailboxChat();
            imap->close();
            pendingCompose = {};
            saveButton->hide();
            accountData = {};
            contacts = {};
            resetFolders();
            list->setEnabled(true);
            order->setEnabled(true);
            members->setEnabled(true);
            listing = false;
            inbox.clear();
            connected = false;
            connectButton->setText("Подключить ящик…");
            notice->setText("Ящик отключён.");
            if (section == Inbox)
                reload();
        } else {
            account();
        }
    });
    connect(load, &QPushButton::clicked, this, [this] {
        const auto path = QFileDialog::getOpenFileName(this, "Открыть письмо", {}, "Письма (*.eml)");
        if (!path.isEmpty())
            importFile(path);
    });
    connect(refresh, &QPushButton::clicked, this, [this] {
        if (section != Inbox)
            reload();
        else if (imap->ready())
            imap->refresh(mailbox,limit);
        else if (!connected)
            account();
    });
    connect(search, &QLineEdit::textChanged, this, &MailTab::filter);
    connect(list, &QListWidget::currentRowChanged, this, &MailTab::select);
    connect(imap, &ImapClient::authenticated, this, [this] {
        if (std::exchange(manualLogin,false))
            persistAccount(std::exchange(rememberAfterLogin, false));
    });
    connect(imap, &ImapClient::error, this, [this](const QString &message) {
        listing = false;
        connected = false;
        saveButton->hide();
        pendingCompose = {};
        accountData = {};
        contacts = {};
        folders->setEnabled(true);
        members->setEnabled(true);
        order->setEnabled(true);
        inbox.clear();
        if (section == Inbox)
            reload();
        connectButton->setText("Подключить ящик…");
        list->setEnabled(true);
        notice->setText(message);
    });
    connect(imap,&ImapClient::folderFound,this,&MailTab::addFolder);
    connect(imap,&ImapClient::inboxStatus,this,[this](quint32 next,int unread) {
        unreadInbox = unread;
        inboxItem->setText(0,QString("Входящие  %1").arg(unread));
        if (nextUid && next > nextUid) {
            QApplication::alert(window());
            emit newMail();
        }
        nextUid = next;
    });
    connect(imap,&ImapClient::copyFinished,this,[this](bool ok) {
        folders->setEnabled(true);
        list->setEnabled(true);
        if (pendingCompose) QTimer::singleShot(0,this,std::exchange(pendingCompose,{}));
        notice->setText(ok ? "Отправлено. Копия сохранена в отправленных." :
                             "Отправлено. Не удалось сохранить копию на сервере.");
    });
    connect(imap,&ImapClient::listing,this,[this] {
        mailboxReady = true;
        listing = true;
        pending.clear();
        folders->setEnabled(false);
        order->setEnabled(false);
        members->setEnabled(false);
        if (section==Inbox) list->setEnabled(false);
    });
    connect(imap,&ImapClient::header,this,[this](quint32 uid,const QByteArray &raw,bool unread,const QDateTime &receivedAt) {
        auto letter = MailMessage::parse(raw);
        if (mailbox.compare("INBOX", Qt::CaseInsensitive)==0)
            letter.receivedAt = receivedAt;
        letter.unread = unread;
        pending.prepend({uid,letter});
    });
    connect(imap,&ImapClient::message,this,[this](quint32 uid,const QByteArray &raw) {
        if (section==Inbox && selectedUid==uid) {
            display(MailMessage::parse(raw));
            notice->setText("Письмо открыто.");
            for (const auto &row : std::as_const(inbox))
                if (row.first == uid && row.second.unread && !current.body.isEmpty())
                    imap->markOpened(uid);
        }
    });
    connect(imap,&ImapClient::readStatus,this,[this](quint32 uid,bool ok) {
        if (!ok) {
            notice->setText("Письмо открыто, но сервер не разрешил отметить его прочитанным.");
            return;
        }
        for (auto &row : inbox) {
            if (row.first != uid || !row.second.unread) continue;
            row.second.unread = false;
            if (mailbox.toUpper()=="INBOX" && unreadInbox>0)
                inboxItem->setText(0,QString("Входящие  %1").arg(--unreadInbox));
            break;
        }
        if (section != Inbox) return;
        for (int i=0; i<list->count(); ++i) {
            auto *item = list->item(i);
            bool unread = false;
            for (const auto &index : item->data(Qt::UserRole+2).toList())
                unread |= inbox.at(index.toInt()).second.unread;
            item->setData(UnreadRole,unread);
        }
    });
    connect(imap,&ImapClient::finished,this,[this] {
        folders->setEnabled(true);
        list->setEnabled(true);
        members->setEnabled(true);
        order->setEnabled(true);
        if (!listing && pendingCompose) QTimer::singleShot(0,this,std::exchange(pendingCompose,{}));
        if (listing) {
            listing = false;
            inbox = std::move(pending);
            for (const auto &row : std::as_const(inbox))
                contacts.add(row.second);
            if (pendingCompose)
                QTimer::singleShot(0,this,std::exchange(pendingCompose,{}));
            if (section==Inbox) reload();
        }
    });

    connect(summary, &QPushButton::clicked, this, [this] {
        emit taskRequested(taskLetter(), "Дай краткую выжимку письма. Выдели просьбы, сроки, ответственных и вопросы, "
                                    "которые нужно уточнить. Не придумывай недостающие данные.");
    });
    connect(reply, &QPushButton::clicked, this, [this] {
        emit taskRequested(taskLetter(), "Подготовь вежливый черновик ответа на языке письма. Учти решения из этого чата. "
                                    "Не обещай неподтверждённое. Верни только готовый текст письма без пояснений и переписки. Ничего не отправляй.");
    });
    connect(task, &QPushButton::clicked, this, [this] {
        emit taskRequested(taskLetter(), MailTask::folder(taskLetter()).exists("chat.json") ? QString() :
            QString("Сформулируй задачу по письму, ожидаемый результат и план действий. "
                    "Сначала уточни со мной спорные моменты. Пока ничего не выполняй."));
    });
    connect(recap, &QPushButton::clicked, this, [this] {
        emit taskRequested(taskLetter(), "Напомни, что мы уже сделали по этому письму. Раздели принятые решения, "
                                    "выполненные действия, открытые вопросы и следующий шаг. Опирайся на историю задачи.");
    });
    display({});
    restoreAccount();
}

void MailTab::closeMailboxChat() {
    if (!mailChat) return;
    auto *page=pages->widget(1);
    pages->setCurrentIndex(0);
    pages->removeWidget(page);
    mailChat->mailbox={};
    mailChat=nullptr;
    page->deleteLater();
    chatButton->setText("ИИ по почте");
}

void MailTab::enableProjects(bool enabled) { projectButton->setVisible(enabled); }

void MailTab::showLinkedThread(const QString &key,const QString &thread) {
    if (!connected) account();
    if (!connected || credentialTarget!=key) {
        notice->setText("Для связанного чата подключите исходный ящик.");
        return;
    }
    openMailboxChat(thread);
}

void MailTab::enableMailboxChat(bool enabled) {
    chatButton->setVisible(enabled);
    if (!enabled) closeMailboxChat();
}

void MailTab::openMailboxChat(QString thread) {
    if (!connected || chatButton->isHidden()) return;
    const auto key=credentialTarget+"/chatThread";
    QSettings prefs(QSettings::IniFormat,QSettings::UserScope,"Listva","Listva C++");
    if (thread.isNull() && mailChat) {
        pages->setCurrentIndex(1);
        chatButton->setText("К письмам");
        return;
    }
    if (mailChat && (mailChat->isWorking() || !mailChat->state()["draft"].toString().isEmpty())) {
        QMessageBox::information(this,"Почта","Завершите запрос и сохраните черновик перед сменой чата.");
        return;
    }
    const auto dir=QDir(MailTask::root().filePath("chats/"+credentialTarget.section('/',-1)));
    if (!dir.mkpath(".")) {
        notice->setText("Не удалось создать папку почтового чата.");
        return;
    }
    closeMailboxChat();
    if (thread.isNull()) thread=prefs.value(key).toString();
    else prefs.setValue(key,thread);
    chatAccount=credentialTarget;
    auto *page=new QWidget(this);
    auto *layout=new QVBoxLayout(page);
    layout->setContentsMargins(0,0,0,0);
    auto *info=new QLabel("ИИ по почте · Все папки · Только чтение. Результаты поиска и запрошенные письма "
                          "передаются в Codex и могут остаться в истории чата.",page);
    info->setWordWrap(true);
    layout->addWidget(info);
    mailChat=new Codex(dir.absolutePath(),{{"mailboxChat",true},{"thread",thread},{"treeVisible",false}},page);
    mailChat->setObjectName("mailboxCodex");
    mailChat->mailbox=[this] {
        MailSearch::Session session{imapHost,accountData.user,accountData.password,imapPort,{}};
        if (!connected || chatAccount!=credentialTarget || !mailboxReady) return session;
        for (QTreeWidgetItemIterator it(folders); *it; ++it) {
            auto wire=(*it)->data(0,Qt::UserRole).toByteArray();
            if (!wire.isEmpty()) session.folders.insert(ImapClient::decodeFolder(wire),wire);
        }
        return session;
    };
    connect(mailChat,&Codex::threadIdentified,this,[this,key,chat=mailChat] {
        if (chat==mailChat) QSettings(QSettings::IniFormat,QSettings::UserScope,"Listva","Listva C++")
            .setValue(key,chat->threadId());
    });
    connect(mailChat,&Codex::openConversation,this,[this,dir](const QString &path,const QString &id) {
        if (QDir(path)==dir) openMailboxChat(id.isEmpty()?QStringLiteral(""):id);
    },Qt::QueuedConnection);
    layout->addWidget(mailChat,1);
    pages->addWidget(page);
    pages->setCurrentWidget(page);
    chatButton->setText("К письмам");
    mailChat->activate();
}

void MailTab::persistAccount(bool remember) {
    if (!connected || accountData.password.isEmpty()) return;
    QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "Listva", "Listva C++");
#ifdef Q_OS_WIN
    saveButton->show();
    if (remember && (!MailCredentials::save(credentialTarget, accountData.user, accountData.password) ||
                     MailCredentials::load(credentialTarget) != accountData.password)) {
        QMessageBox::warning(this,"Почта","Вход выполнен. Windows не подтвердила сохранение пароля. "
                             "Нажмите «Сохранить вход», чтобы повторить.");
        return;
    }
#endif
    prefs.setValue("mail/host", imapHost);
    prefs.setValue("mail/port", imapPort);
    prefs.setValue("mail/user", accountData.user);
    prefs.setValue("mail/smtp", accountData.host);
    prefs.setValue("mail/smtpPort", accountData.port);
    prefs.setValue("mail/from", accountData.from);
    prefs.setValue("mail/remember", remember);
    prefs.sync();
    if (prefs.status() != QSettings::NoError) {
        QMessageBox::warning(this,"Почта","Не удалось записать настройки входа. Проверьте доступ к файлу настроек.");
        return;
    }
    if (!savedTarget.isEmpty() && (!remember || savedTarget != credentialTarget) &&
        !MailCredentials::forget(savedTarget))
        QMessageBox::warning(this,"Почта","Windows не удалось удалить предыдущую запись пароля.");
    savedTarget = remember ? credentialTarget : QString();
    forgetButton->setVisible(remember);
    if (remember) {
        saveButton->hide();
        notice->setText("Вход сохранён. При открытии почты Чанда подключится автоматически.");
    }
}

void MailTab::restoreAccount() {
#ifdef Q_OS_WIN
    QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "Listva", "Listva C++");
    if (!prefs.value("mail/remember").toBool())
        return;
    const auto host = prefs.value("mail/host").toString();
    const auto port = prefs.value("mail/port").toUInt();
    const auto login = prefs.value("mail/user").toString();
    auto smtp = prefs.value("mail/smtp").toString();
    if (smtp.isEmpty()) smtp = host;
    const auto smtpPort = prefs.value("mail/smtpPort").toUInt();
    auto from = prefs.value("mail/from").toString();
    if (from.isEmpty()) from = login;
    credentialTarget = MailCredentials::target(prefs.fileName(),login,host,port,smtp,smtpPort);
    savedTarget = credentialTarget;
    forgetButton->show();
    const auto password = MailCredentials::load(credentialTarget);
    if (password.isEmpty()) {
        notice->setText("Сохранённый пароль недоступен. Подключите ящик заново.");
        return;
    }
    accountData = {smtp,login,password,from,quint16(smtpPort)};
    startAccount(host,port);
#endif
}

void MailTab::forgetPassword() {
    if (!MailCredentials::forget(savedTarget)) {
        QMessageBox::warning(this,"Почта","Windows не удалось удалить сохранённый пароль.");
        return;
    }
    QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "Listva", "Listva C++");
    prefs.remove("mail/remember");
    prefs.sync();
    savedTarget.clear();
    rememberAfterLogin = false;
    forgetButton->hide();
    if (connected && imap->ready()) saveButton->show();
    notice->setText("Пароль удалён. При следующем входе введите его заново.");
}

void MailTab::account() {
    QDialog dialog(this);
    dialog.setWindowTitle("Подключение к почте · IMAP с TLS");
    QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "Listva", "Listva C++");
    auto *form = new QFormLayout(&dialog);
    auto *host = new QLineEdit(prefs.value("mail/host", QStringLiteral(CHANDA_IMAP_HOST)).toString(), &dialog);
    host->setObjectName("imapHost");
    host->setPlaceholderText("imap.example.com");
    auto *port = new QSpinBox(&dialog);
    port->setObjectName("imapPort");
    port->setRange(1, 65535);
    port->setValue(prefs.value("mail/port", 993).toInt());
    auto *login = new QLineEdit(prefs.value("mail/user").toString(), &dialog);
    login->setObjectName("imapLogin");
    login->setPlaceholderText("user@example.com");
    auto *smtp = new QLineEdit(prefs.value("mail/smtp").toString(), &dialog);
    smtp->setPlaceholderText("Как сервер IMAP");
    auto *smtpPort = new QSpinBox(&dialog);
    smtpPort->setRange(1,65535);
    smtpPort->setValue(prefs.value("mail/smtpPort",587).toInt());
    auto *from = new QLineEdit(prefs.value("mail/from").toString(),&dialog);
    from->setPlaceholderText("Полный адрес почты, если логин без @");
    auto *password = new QLineEdit(&dialog);
    password->setObjectName("imapPassword");
    password->setEchoMode(QLineEdit::Password);
    form->addRow("Сервер IMAP", host);
    form->addRow("Порт", port);
    form->addRow("Логин или почта", login);

    form->addRow("Сервер SMTP",smtp);
    form->addRow("465 TLS / 587 STARTTLS",smtpPort);
    form->addRow("Отправитель",from);
    auto *passwordRow = new QHBoxLayout;
    passwordRow->addWidget(password);
    form->insertRow(3,"Пароль",passwordRow);
    auto *remember = new QCheckBox("Сохранить", &dialog);
    remember->setObjectName("rememberMailPassword");
#ifdef Q_OS_WIN
    remember->setChecked(prefs.value("mail/remember").toBool());
    remember->setToolTip("Пароль будет сохранён в диспетчере учётных данных Windows на этом ПК.");
    passwordRow->addWidget(remember);
#else
    remember->hide();
#endif
    auto *hint = label(&dialog);
    hint->setText("Для Kerio Connect укажите полный адрес почты и пароль приложения или разрешённый "
                  "для IMAP пароль ящика. SMTP использует тот же логин и пароль. Проверьте оба сервера.");
    form->addRow(hint);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    buttons->button(QDialogButtonBox::Ok)->setText("Подключить");
    buttons->button(QDialogButtonBox::Cancel)->setText("Отмена");
    const auto savedPassword = savedTarget.isEmpty() ? QString() : MailCredentials::load(savedTarget);
    const auto canReuse = [=,this,profile=prefs.fileName()] {
        const auto server = host->text().trimmed();
        const auto outgoing = smtp->text().trimmed();
        return !savedPassword.isEmpty() && savedTarget == MailCredentials::target(
            profile,login->text().trimmed(),server,port->value(),outgoing.isEmpty() ? server : outgoing,smtpPort->value());
    };
    const auto validate = [=] {
        const bool reuse = canReuse();
        password->setPlaceholderText(reuse ? "Сохранён в Windows" : "Введите пароль");
        buttons->button(QDialogButtonBox::Ok)->setEnabled(!host->text().trimmed().isEmpty() &&
            !login->text().trimmed().isEmpty() && (reuse || !password->text().isEmpty()));
    };
    for (auto *spin : {port,smtpPort})
        connect(spin,&QSpinBox::valueChanged,&dialog,validate);
    for (auto *edit : {host, login, password,smtp})
        connect(edit, &QLineEdit::textChanged, &dialog, validate);
    validate();
    if (!host->text().isEmpty())
        (login->text().isEmpty() ? login : password)->setFocus();
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    dialog.resize(490, 430);
    if (dialog.exec() != QDialog::Accepted)
        return;
    const auto smtpHost = smtp->text().trimmed().isEmpty() ? host->text().trimmed() : smtp->text().trimmed();
    const auto target = MailCredentials::target(prefs.fileName(), login->text().trimmed(), host->text().trimmed(),
                                               port->value(), smtpHost, smtpPort->value());
    credentialTarget = target;
    manualLogin = true;
    rememberAfterLogin = remember->isChecked();
    accountData = {smtpHost,
                   login->text().trimmed(),password->text().isEmpty() && canReuse() ? savedPassword : password->text(),
                   from->text().trimmed().isEmpty() ? login->text().trimmed() : from->text().trimmed(),
                   quint16(smtpPort->value())};
    startAccount(host->text().trimmed(),port->value());
}

void MailTab::startAccount(const QString &host, quint16 port) {
    if (chatAccount!=credentialTarget) closeMailboxChat();
    imapHost = host;
    imapPort = port;
    resetFolders();
    contacts = {};
    QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "Listva", "Listva C++");
    contacts.remember(prefs.value(credentialTarget + "/recentRecipients").toStringList());
    inbox.clear();
    section = Inbox;
    reload();
    notice->setText("Подключаюсь к серверу…");
    connected = true;
    connectButton->setText("Отключить");
    folders->setEnabled(false);
    imap->open(host, port, accountData.user, accountData.password);
}

bool MailTab::importFile(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > MailMessage::maxBytes) {
        notice->setText("Проверьте доступ к файлу и его размер (до 10 МиБ).");
        return false;
    }
    const auto letter = MailMessage::parse(file.read(MailMessage::maxBytes + 1));
    if (letter.body.isEmpty()) {
        notice->setText("Не удалось найти читаемый текст письма.");
        return false;
    }
    pages->setCurrentIndex(0);
    chatButton->setText("ИИ по почте");
    files.prepend(letter);
    folders->setCurrentItem(folders->topLevelItem(1));
    section = LocalLetters;
    search->clear();
    reload();
    for (int row = 0; row < list->count(); ++row) {
        const auto ids = list->item(row)->data(Qt::UserRole+2).toList();
        const auto index = ids.indexOf(0);
        if (index >= 0) {
            list->setCurrentRow(row);
            members->setCurrentIndex(index);
            break;
        }
    }
    notice->setText("Открыто локальное письмо.");
    return true;
}

void MailTab::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    updateActions();
}

void MailTab::addRow(const MailMessage &letter, quint32 uid) {
    auto *row = new QListWidgetItem(subject(letter) + '\n' + letter.sender, list);
    row->setToolTip(Qt::convertFromPlainText(letter.sender + "\n" + subject(letter) + "\n" + letter.date));
    row->setData(DateRole, listDate(letter).toLocalTime().toString("dd.MM.yy HH:mm"));
    row->setData(UnreadRole,letter.unread);
    row->setData(Qt::UserRole, uid);
}

void MailTab::loadTasks() {
    const auto root = MailTask::root();
    for (const auto &info : root.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDir::Time)) {
        const auto letter = MailTask::read(QDir(info.absoluteFilePath()));
        if (letter.body.isEmpty())
            continue;
        addRow(letter);
        list->item(list->count() - 1)->setData(Qt::UserRole + 1, info.absoluteFilePath());
    }
    notice->setText(QString("Задачи · %1. Копии писем и чаты хранятся в %2")
                    .arg(list->count()).arg(QDir::toNativeSeparators(root.path())));
}

void MailTab::resetFolders() {
    QSignalBlocker block(folders);
    folders->clear();
    folders->setEnabled(true);
    mailboxReady = false;
    mailbox = "INBOX";
    nextUid = selectedUid = 0;
    limit = 100;
    sentFolder.clear();
    inboxItem = new QTreeWidgetItem(folders,{"Входящие"});
    inboxItem->setData(0,Qt::UserRole,mailbox);
    new QTreeWidgetItem(folders,{"Файлы .eml"});
    new QTreeWidgetItem(folders,{"Задачи Codex"});
    folders->setCurrentItem(inboxItem);
}

void MailTab::addFolder(const QByteArray &wire, const QString &separator, const QByteArray &flags) {
    if (wire.isEmpty()) return;
    auto parts = separator.isEmpty() ? QStringList{ImapClient::decodeFolder(wire)} :
                                       ImapClient::decodeFolder(wire).split(separator,Qt::SkipEmptyParts);
    auto *parent = folders->invisibleRootItem();
    static const QHash<QString,QString> names{{"inbox","Входящие"},{"sent","Отправленные"},
        {"sent items","Отправленные"},{"drafts","Черновики"},{"trash","Корзина"},{"deleted items","Корзина"},
        {"junk","Спам"},{"junk e-mail","Спам"},{"spam","Спам"},{"outbox","Исходящие"},{"archive","Архив"}};
    for (auto part : parts) {
        QTreeWidgetItem *item = nullptr;
        if (parent == folders->invisibleRootItem() && part.toUpper()=="INBOX") item = inboxItem;
        for (int i=0; !item && i<parent->childCount(); ++i)
            if (parent->child(i)->data(0,Qt::UserRole+1).toString()==part) item=parent->child(i);
        if (!item) {
            item = new QTreeWidgetItem(parent,{names.value(part.toLower(),part)});
            item->setData(0,Qt::UserRole+1,part);
            item->setToolTip(0,part);
            item->setFlags(item->flags() & ~Qt::ItemIsSelectable);
        }
        parent=item;
    }
    if (parts.isEmpty() || flags.contains("\\NOSELECT")) return;
    parent->setFlags(parent->flags() | Qt::ItemIsSelectable);
    parent->setData(0,Qt::UserRole,wire);
    if (flags.contains("\\SENT") || (sentFolder.isEmpty() && parent->text(0)=="Отправленные"))
        sentFolder=wire;
    inboxItem->setExpanded(true);
}

void MailTab::changeFolder() {
    auto *item=folders->currentItem();
    if (!item) return;
    const auto index=folders->indexOfTopLevelItem(item);
    const auto wire=item->data(0,Qt::UserRole).toByteArray();
    search->clear();
    selectedUid=0;
    if (index==LocalLetters || index==Tasks) {
        section = index;
        reload();
        return;
    }
    if (wire.isEmpty()) return;
    mailbox=wire;
    limit=100;
    inbox.clear();
    section = Inbox;
    reload();
    if (imap->ready()) imap->refresh(mailbox,limit);
}

void MailTab::reload() {
    const QSignalBlocker guard(list);
    list->clear();
    members->hide();
    more->hide();
    const auto mode=section;
    if (mode!=Inbox) selectedUid=0;
    list->setEnabled(mode!=Inbox || !listing);
    if (!selectedUid) display({});
    order->setVisible(mode!=Tasks);
    if (mode==Tasks) {
        loadTasks();
        filter();
        return;
    }
    QList<int> indices;
    for (int i=0; i<(mode==LocalLetters ? files.size() : inbox.size()); ++i) indices.append(i);
    const auto letterAt=[&](int i) -> const MailMessage & {
        return mode==LocalLetters ? files.at(i) : inbox.at(i).second;
    };
    const int sort=order->currentIndex();
    std::stable_sort(indices.begin(),indices.end(),[&](int a,int b) {
        const auto &x=letterAt(a), &y=letterAt(b);
        if (sort==2 && x.sender!=y.sender) return QString::localeAwareCompare(x.sender,y.sender)<0;
        return sort==1 ? listDate(x)<listDate(y) : listDate(x)>listDate(y);
    });
    QHash<QString,QListWidgetItem *> groups;
    bool restored=false;
    for (int i : indices) {
        const auto &letter=letterAt(i);
        auto key=letter.topic();
        if (sort==4) key += '\n' + Compose::addresses(letter.sender).value(0,letter.sender).toCaseFolded();
        auto *item=sort>=3 && !letter.topic().isEmpty() ? groups.value(key) : nullptr;
        if (!item) {
            addRow(letter);
            item=list->item(list->count()-1);
            groups.insert(key,item);
        }
        auto ids=item->data(Qt::UserRole+2).toList();
        ids.append(i);
        item->setData(Qt::UserRole+2,ids);
        item->setData(Qt::UserRole+3,item->data(Qt::UserRole+3).toString()+"\n"+letter.sender+" "+letter.subject);
        if (letter.unread) {
            item->setData(UnreadRole,true);
        }
        if (mode==Inbox && selectedUid && inbox.at(i).first==selectedUid) {
            list->setCurrentItem(item);
            restored=true;
        }
    }
    for (auto *item : groups) {
        const auto size=item->data(Qt::UserRole+2).toList().size();
        if (size>1) item->setData(CountRole,size);
    }
    if (restored) select();
    else { selectedUid=0; display({}); }
    more->setVisible(mode==Inbox && inbox.size()>=limit && limit<2000);
    notice->setText(mode==LocalLetters ? "Файлы на этом ПК" : connected ?
        QString("Писем: %1   ·   Обновлено в %2").arg(inbox.size()).arg(QTime::currentTime().toString("hh:mm")) :
        "Подключите ящик IMAP или откройте файл .eml.");
    filter();
}

void MailTab::filter() {
    for (int i=0; i<list->count(); ++i) {
        auto *item=list->item(i);
        item->setHidden(!(item->text()+item->data(Qt::UserRole+3).toString()).contains(search->text().trimmed(),Qt::CaseInsensitive));
    }
}

void MailTab::select() {
    auto *row=list->currentItem();
    if (!row) return;
    if (section==Tasks) {
        display(MailTask::read(QDir(row->data(Qt::UserRole+1).toString())));
        return;
    }
    const QSignalBlocker guard(members);
    members->clear();
    int currentIndex=0;
    for (const auto &value : row->data(Qt::UserRole+2).toList()) {
        const int i=value.toInt();
        const auto &letter=section==LocalLetters ? files.at(i) : inbox.at(i).second;
        if (section==Inbox && selectedUid==inbox.at(i).first) currentIndex=members->count();
        members->addItem(letter.date+" · "+letter.sender,i);
    }
    members->setVisible(members->count()>1);
    members->setCurrentIndex(currentIndex);
    showMember();
}

void MailTab::showMember() {
    if (members->currentIndex()<0) return;
    int i=members->currentData().toInt();
    if (section==LocalLetters) display(files.value(i));
    else if (imap->ready() && section==Inbox && i<inbox.size()) {
        auto uid=inbox.at(i).first;
        if (selectedUid==uid && !current.body.isEmpty()) return;
        selectedUid=uid;
        display({});
        for (QWidget *widget : QList<QWidget*>{list,folders,members,order}) widget->setEnabled(false);
        notice->setText("Загружаю письмо…");
        imap->fetch(uid);
    }
}

void MailTab::answerTask(const MailMessage &letter,const QString &answer) {
    compose(Compose::Reply,letter,answer);
}

void MailTab::compose(Compose::Mode mode,MailMessage letter,QString answer) {
    if (!connected) account();
    if (!connected) return;
    if (!imap->ready()) {
        pendingCompose = [this,mode,letter,answer]{ compose(mode,letter,answer); };
        notice->setText("После обновления почты откроется редактор.");
        return;
    }
    composing=true;
    const auto account = accountData;
    const auto target = credentialTarget;
    Compose::open(this,account,mode,letter,answer,[this,target](const QByteArray &data) {
        const auto sent = MailMessage::parse(data);
        if (!sent.sender.isEmpty() && connected && credentialTarget == target)
            accountData.from = sent.sender;
        contacts.remember(Compose::addresses(sent.to + ", " + sent.cc));
        QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "Listva", "Listva C++");
        prefs.setValue(target + "/recentRecipients", contacts.recent);
        if (!sent.sender.isEmpty() && target == MailCredentials::target(
                prefs.fileName(),prefs.value("mail/user").toString(),prefs.value("mail/host").toString(),
                prefs.value("mail/port").toUInt(),prefs.value("mail/smtp").toString(),prefs.value("mail/smtpPort").toUInt()))
            prefs.setValue("mail/from",sent.sender);
        notice->setText("Отправлено. Сохраняю копию…");
        folders->setEnabled(false);
        list->setEnabled(false);
        imap->appendSent(sentFolder,data);
    },contacts);
    composing=false;
}

void MailTab::showAttachment(bool save) {
    const int row = attachments->currentRow();
    if (row < 0 || row >= current.attachments.size()) return;
    const auto part = current.attachments.at(row);
    if (!::Files::validName(part.name)) return;
    if (!save) {
        MailAttachmentView::open(this,part);
        return;
    }
    const auto path = QFileDialog::getSaveFileName(this, "Сохранить вложение", part.name);
    if (path.isEmpty()) return;
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(part.bytes) != part.bytes.size() || !file.commit()) {
        QMessageBox::warning(this, "Вложения", file.errorString());
        return;
    }
    notice->setText("Сохранено: " + QDir::toNativeSeparators(path));
}

static void showMailBody(QTextEdit *view, const MailMessage &letter) {
    // Drop cached resources from the previous letter. Never render sender HTML directly.
    auto *doc = new QTextDocument(view);
    view->setDocument(doc);
    if (letter.inlineImages.isEmpty()) {
        doc->setPlainText(letter.body);
        return;
    }
    QTextCursor cursor(doc);
    int start = 0;
    qint64 remaining = 20'000'000;
    int shown = 0;
    for (auto it = letter.inlineImages.cbegin(); it != letter.inlineImages.cend(); ++it) {
        QBuffer buffer;
        buffer.setData(it.value());
        buffer.open(QIODevice::ReadOnly);
        const auto format = QImageReader::imageFormat(&buffer);
        if (format != "png" && format != "jpeg" && format != "gif" && format != "webp" && format != "bmp")
            continue;
        QImageReader reader(&buffer,format);
        const auto size = reader.size();
        const auto pixels = qint64(size.width()) * size.height();
        if (size.isEmpty() || pixels > remaining) continue;
        remaining -= pixels;
        reader.setAutoTransform(true);
        const auto picture = reader.read();
        if (picture.isNull()) continue;
        cursor.insertText(letter.inlineText.mid(start,it.key()-start).remove(QChar::ObjectReplacementCharacter));
        const QString url = QString("chanda-inline:/%1").arg(++shown);
        doc->addResource(QTextDocument::ImageResource,QUrl(url),picture);
        QTextImageFormat image;
        image.setName(url);
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
        image.setMaximumWidth(QTextLength(QTextLength::PercentageLength,100));
#else
        if (picture.width() > view->viewport()->width()-12)
            image.setWidth(qMax(32,view->viewport()->width()-12));
#endif
        cursor.insertImage(image);
        start = it.key()+1;
    }
    if (shown) cursor.insertText(letter.inlineText.mid(start).remove(QChar::ObjectReplacementCharacter));
    else doc->setPlainText(letter.body);
    view->moveCursor(QTextCursor::Start);
}

void MailTab::display(const MailMessage &letter) {
    current = letter;
    title->setText(letter.body.isEmpty() ? letter.subject : subject(letter));
    details->setText(letter.sender + "   ·   " + letter.date +
                     (letter.to.isEmpty() ? QString() : "\nКому: " + letter.to.left(180)) +
                     (letter.cc.isEmpty() ? QString() : "\nКопия: " + letter.cc.left(140)));
    attachments->clear();
    for (const auto &part : letter.attachments) {
        auto *item = new QListWidgetItem(part.name + "  ·  " + QLocale().formattedDataSize(part.bytes.size()), attachments);
        item->setCheckState(Qt::Checked);
        item->setToolTip("Снимите галочку, чтобы исключить файл из запроса. Ранее сохранённые копии останутся в папке задачи.");
    }
    attachments->setCurrentRow(0);
    attachmentPanel->setVisible(!letter.attachments.isEmpty());
    showMailBody(preview,letter);
    preview->setPlaceholderText(!letter.subject.isEmpty() || !letter.sender.isEmpty() ?
        "Не удалось извлечь текст письма. Возможно, оно зашифровано." :
        "Выберите письмо или задачу слева");

    updateActions();
}

MailMessage MailTab::taskLetter() const {
    auto value=current;
    value.body.truncate(CodexSource::textLimit);
    value.attachmentSelectionMade = !current.attachments.isEmpty();
    value.attachments.clear();
    for (int i = 0; i < attachments->count(); ++i)
        if (attachments->item(i)->checkState() == Qt::Checked)
            value.attachments.append(current.attachments.at(i));
    return value;
}

void MailTab::updateActions() {
    const bool valid = !current.body.trimmed().isEmpty();
    const bool exists = valid && MailTask::folder(taskLetter()).exists("chat.json");
    for (auto *button : responseButtons) button->setEnabled(valid);
    task->setText(exists ? "Открыть задачу" : "Создать задачу");
    for (auto *button : {summary, reply, task})
        button->setEnabled(valid);
    recap->setEnabled(exists);
    privacy->setText((current.body.size() > CodexSource::textLimit ?
        QString("В задачу попадут первые 80 000 символов. ") : QString()) +
        "Действия сохраняют письмо и отмеченные вложения в aiassist и открывают чат. Передача в Codex — по кнопке «Отправить». "
        "Для отправки письма используйте отдельный редактор.");
}
