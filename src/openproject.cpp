#include "openproject.hpp"
#include "mail_task.hpp"
#include <QComboBox>
#include <QCryptographicHash>
#include <QDate>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QSplitter>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>

namespace {
QSettings prefs() { return QSettings(QSettings::IniFormat,QSettings::UserScope,"Listva","OpenProject"); }
QString linkTitle(QJsonObject task,QString field) {
    return task["_links"].toObject()[field].toObject()["title"].toString();
}
QJsonArray elements(QJsonObject data) { return data["_embedded"].toObject()["elements"].toArray(); }
QString id(QJsonObject task) { return QString::number(task["id"].toInteger()); }
QString path(QJsonObject task) { return "/work_packages/"+id(task); }
bool more(QJsonObject data,int page) {
    return !elements(data).isEmpty() && qint64(page)*data["pageSize"].toInt(50)<data["total"].toInteger();
}
}

OpenProjectTab::OpenProjectTab(QWidget *parent) : QWidget(parent) {
    network=new QNetworkAccessManager(this);
    auto *layout=new QVBoxLayout(this);
    auto *loginBar=new QHBoxLayout;
    server=new QLineEdit(prefs().value("url").toString());
    server->setObjectName("opServer");
    server->setPlaceholderText("https://openproject.example.org");
    token=new QLineEdit;
    token->setObjectName("opToken");
    token->setPlaceholderText("Персональный API-токен");
    token->setEchoMode(QLineEdit::Password);
    connectButton=new QPushButton("Подключить");
    connectButton->setObjectName("opConnect");
    loginBar->addWidget(new QLabel("OpenProject"));
    loginBar->addWidget(server,2);
    loginBar->addWidget(token,2);
    loginBar->addWidget(connectButton);
    layout->addLayout(loginBar);
    notice=new QLabel("Создайте токен в настройках учётной записи OpenProject. Он хранится в памяти до отключения.");
    notice->setTextFormat(Qt::PlainText);
    notice->setWordWrap(true);
    notice->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(notice);
    draftButton=new QPushButton("Продолжить создание задачи из почты");
    draftButton->hide();
    layout->addWidget(draftButton);
    panel=new QWidget;
    layout->addWidget(panel,1);
    auto *content=new QVBoxLayout(panel);
    content->setContentsMargins(0,0,0,0);
    auto *bar=new QHBoxLayout;
    projects=new QComboBox;
    projects->setObjectName("opProjects");
    projects->setMinimumContentsLength(16);
    projects->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    query=new QLineEdit;
    query->setPlaceholderText("Тема или #номер");
    query->setClearButtonEnabled(true);
    auto *refresh=new QPushButton("Найти");
    auto *create=new QPushButton("+ Задача");
    create->setObjectName("opNew");
    bar->addWidget(projects,2);
    bar->addWidget(query,2);
    bar->addWidget(refresh);
    bar->addWidget(create);
    content->addLayout(bar);
    auto *split=new QSplitter;
    content->addWidget(split,1);
    auto *left=new QWidget(split);
    auto *rows=new QVBoxLayout(left);
    rows->setContentsMargins(0,0,0,0);
    tasks=new QTreeWidget;
    tasks->setObjectName("opTasks");
    tasks->setRootIsDecorated(false);
    tasks->setHeaderLabels({"№","Задача","Статус","Срок"});
    tasks->header()->setStretchLastSection(false);
    tasks->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    tasks->header()->setSectionResizeMode(1,QHeaderView::Stretch);
    rows->addWidget(tasks,1);
    auto *pager=new QHBoxLayout;
    previous=new QPushButton("← Назад");
    next=new QPushButton("Далее →");
    pager->addWidget(previous);
    pager->addWidget(next);
    rows->addLayout(pager);
    auto *right=new QWidget(split);
    auto *card=new QVBoxLayout(right);
    card->setContentsMargins(0,0,0,0);
    details=new QPlainTextEdit;
    details->setObjectName("opDetails");
    details->setReadOnly(true);
    details->setPlaceholderText("Выберите задачу для просмотра");
    card->addWidget(details,1);
    originButton=new QPushButton("Открыть связанный почтовый чат");
    card->addWidget(originButton);
    auto *actions=new QHBoxLayout;
    change=new QPushButton("Изменить");
    comment=new QPushButton("Комментарий");
    change->setObjectName("opEdit");
    comment->setObjectName("opComment");
    originButton->setObjectName("opOrigin");
    query->setObjectName("opQuery");
    ai=new QToolButton;
    ai->setObjectName("sourceCodexButton");
    ai->setText("Разобрать в Codex");
    actions->addWidget(change);
    actions->addWidget(comment);
    actions->addWidget(ai);
    card->addLayout(actions);
    split->setSizes({530,430});
    connect(connectButton,&QPushButton::clicked,this,&OpenProjectTab::login);
    connect(token,&QLineEdit::returnPressed,this,&OpenProjectTab::login);
    connect(projects,&QComboBox::activated,this,[this]{ tasksPage(1); });
    connect(query,&QLineEdit::returnPressed,this,[this]{ tasksPage(1); });
    connect(refresh,&QPushButton::clicked,this,[this]{ tasksPage(1); });
    connect(previous,&QPushButton::clicked,this,[this]{ tasksPage(page-1); });
    connect(next,&QPushButton::clicked,this,[this]{ tasksPage(page+1); });
    connect(create,&QPushButton::clicked,this,[this]{ edit(true); });
    connect(draftButton,&QPushButton::clicked,this,[this]{ edit(true); });
    connect(change,&QPushButton::clicked,this,[this]{ edit(false); });
    connect(comment,&QPushButton::clicked,this,[this]{ edit(false,true); });
    connect(tasks,&QTreeWidget::currentItemChanged,this,[this](QTreeWidgetItem *item){
        if (item) showTask(item->data(0,Qt::UserRole).toJsonObject());
    });
    connect(ai,&QToolButton::clicked,this,[this] {
        emit analyze({"OpenProject · #"+id(current),base+"/work_packages/"+id(current),
                      current["subject"].toString(),details->toPlainText().left(CodexSource::textLimit),{}});
    });
    connect(originButton,&QPushButton::clicked,this,[this] {
        auto source=prefs().value(key(current["id"].toInteger())).toStringList();
        emit openOrigin(source.value(0),source.value(1),source.value(2));
    });
    reset();
}

QString OpenProjectTab::key(qint64 task) const {
    return "links/"+QString::fromLatin1(QCryptographicHash::hash(base.toUtf8(),QCryptographicHash::Sha256).toHex())+
           "/"+QString::number(task);
}

void OpenProjectTab::reset() {
    connected=false;
    auth.clear();
    token->clear();
    token->show();
    server->setReadOnly(false);
    connectButton->setText("Подключить");
    panel->setEnabled(false);
    projects->clear();
    tasks->clear();
    query->clear();
    draftButton->setEnabled(false);
    showTask({});
}

void OpenProjectTab::request(QString route,Result done,QByteArray method,QJsonObject payload) {
    if (busy) return;
    busy=true;
    notice->setText(method=="GET"?"Загружаю…":"Сохраняю в OpenProject…");
    panel->setEnabled(false);
    connectButton->setEnabled(false);
    draftButton->setEnabled(false);
    QNetworkRequest req(QUrl(base+"/api/v3"+route));
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
    req.setTransferTimeout(25000);
    req.setRawHeader("Accept","application/hal+json");
    req.setRawHeader("Authorization",auth);
    req.setRawHeader("Content-Type","application/json");
    auto *reply=method=="GET"?network->get(req):network->sendCustomRequest(req,method,QJsonDocument(payload).toJson(QJsonDocument::Compact));
    connect(reply,&QNetworkReply::readyRead,reply,[reply] {
        if (reply->bytesAvailable()>16*1024*1024) reply->abort();
    });
    connect(reply,&QNetworkReply::finished,this,[this,reply,done,method] {
        reply->deleteLater();
        int code=reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        auto data=QJsonDocument::fromJson(reply->readAll()).object();
        busy=false;
        connectButton->setEnabled(true);
        draftButton->setEnabled(connected);
        panel->setEnabled(connected);
        QString error;
        if (reply->error()!=QNetworkReply::NoError || code<200 || code>=300 || data.isEmpty()) {
            error=code?QString("OpenProject · HTTP %1. ").arg(code):reply->errorString()+" ";
            if (code==401) error+="Проверьте API-токен.";
            else if (code==403) error+="Нет прав на эту операцию.";
            else if (code>=300 && code<400) error+="Укажите конечный адрес без перенаправления.";
            else if (code>=400) error+=data["message"].toString().left(500);
            else if (method!="GET") error+="Проверьте результат на сервере перед повторной отправкой.";
            else error+="Проверьте адрес и доступность API v3.";
        }
        notice->setText(error);
        done(data,error);
    });
}

void OpenProjectTab::login() {
    if (busy) return;
    if (connected) { reset(); notice->setText("Отключено"); return; }
    QUrl url(server->text().trimmed(),QUrl::StrictMode);
    if (!url.isValid() || url.host().isEmpty() || !url.userInfo().isEmpty() || url.hasQuery() || url.hasFragment() ||
        (url.scheme()!="http" && url.scheme()!="https") || token->text().trimmed().isEmpty()) {
        notice->setText("Введите адрес сервера и персональный API-токен.");
        return;
    }
    base=url.adjusted(QUrl::StripTrailingSlash).toString(QUrl::FullyEncoded);
    if (url.scheme()=="http" && QMessageBox::warning(this,"Незащищённое подключение",
        "HTTP передаёт токен и данные без шифрования. Используйте HTTPS, если он доступен. Продолжить с "+base+"?",
        QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes) return;
    auth="Basic "+("apikey:"+token->text().trimmed().toUtf8()).toBase64();
    token->clear();
    token->hide();
    server->setReadOnly(true);
    projectsPage(1);
}

void OpenProjectTab::projectsPage(int number) {
    request("/projects?pageSize=100&offset="+QString::number(number),[this,number](QJsonObject data,QString error) {
        if (!error.isEmpty() || !data["_embedded"].isObject()) {
            reset();
            if (error.isEmpty()) notice->setText("Сервер не вернул список проектов.");
            return;
        }
        if (number==1) projects->addItem("Все проекты",0);
        for (auto item:elements(data)) {
            auto obj=item.toObject();
            projects->addItem(obj["name"].toString(),obj["id"].toInteger());
        }
        if (more(data,number) && number<100) { projectsPage(number+1); return; }
        connected=true;
        connectButton->setText("Отключить");
        prefs().setValue("url",base);
        panel->setEnabled(true);
        draftButton->setEnabled(true);
        if (pending.valid()) edit(true);
        else tasksPage(1);
    });
}

void OpenProjectTab::tasksPage(int number) {
    tasks->clear();
    showTask({});
    previous->setEnabled(false);
    next->setEnabled(false);
    auto search=query->text().trimmed();
    bool exact=search.startsWith('#') && search.mid(1).toLongLong()>0;
    QJsonArray filters;
    auto project=projects->currentData().toLongLong();
    if (project) filters.append(QJsonObject{{"project",QJsonObject{{"operator","="},{"values",QJsonArray{QString::number(project)}}}}});
    if (!search.isEmpty() && !exact)
        filters.append(QJsonObject{{"subject",QJsonObject{{"operator","**"},{"values",QJsonArray{search}}}}});
    QString route="/work_packages?pageSize=50&offset="+QString::number(number);
    if (!filters.isEmpty()) route+="&filters="+QString::fromLatin1(QUrl::toPercentEncoding(
        QString::fromUtf8(QJsonDocument(filters).toJson(QJsonDocument::Compact))));
    if (exact) route="/work_packages/"+QString::number(search.mid(1).toLongLong());
    request(route,[this,number,exact](QJsonObject data,QString error) {
        if (!error.isEmpty()) return;
        page=number;
        auto list=exact?QJsonArray{data}:elements(data);
        for (auto item:list) {
            auto obj=item.toObject();
            auto *row=new QTreeWidgetItem(tasks,{id(obj),obj["subject"].toString(),linkTitle(obj,"status"),obj["dueDate"].toString()});
            row->setData(0,Qt::UserRole,obj);
            row->setToolTip(1,obj["subject"].toString());
        }
        previous->setEnabled(page>1);
        next->setEnabled(!exact && more(data,page));
        notice->setText(QString("Задач: %1 · Страница %2").arg(exact?1:data["total"].toInt(list.size())).arg(page));
        if (tasks->topLevelItemCount()) tasks->setCurrentItem(tasks->topLevelItem(0));
    });
}

void OpenProjectTab::showTask(QJsonObject task) {
    current=task;
    details->clear();
    const bool ready=task["id"].toInteger()>0;
    originButton->setVisible(ready && prefs().contains(key(task["id"].toInteger())));
    for (auto *button : {change,comment}) button->setEnabled(ready);
    ai->setEnabled(ready);
    if (!ready) return;
    details->setPlainText("#"+id(task)+" · "+task["subject"].toString()+"\n\nПроект: "+linkTitle(task,"project")+
        "\nТип: "+linkTitle(task,"type")+"\nСтатус: "+linkTitle(task,"status")+"\nИсполнитель: "+linkTitle(task,"assignee")+
        "\nСрок: "+task["dueDate"].toString()+"\n\n"+task["description"].toObject()["raw"].toString());
    request(path(task)+"/activities",[this](QJsonObject data,QString error) {
        if (!error.isEmpty()) return;
        for (auto item:elements(data)) {
            auto activity=item.toObject();
            auto text=activity["comment"].toObject()["raw"].toString();
            if (!text.isEmpty()) details->appendPlainText("\n"+linkTitle(activity,"user")+" · "+
                activity["createdAt"].toString().left(10)+"\n"+text);
        }
        notice->setText("Задача #"+id(current)+" · "+base);
    });
}

void OpenProjectTab::fromMail(ProjectOrigin source) {
    if (pending.valid() && QMessageBox::question(this,"OpenProject","Заменить предыдущий черновик из почты?",
        QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes) return;
    pending=std::move(source);
    draftButton->show();
    if (connected && !busy) edit(true);
    else notice->setText("Черновик из почты готов. Подключитесь к OpenProject.");
}

void OpenProjectTab::edit(bool create,bool asComment) {
    if (busy || !connected) return;
    class Editor final : public QDialog {
    public:
        using QDialog::QDialog;
        bool sending=false;
        void reject() override { if (!sending) QDialog::reject(); }
    };
    auto *dialog=new Editor(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    if (create && pending.valid()) connect(dialog,&QDialog::rejected,this,[this] {
        pending={};
        draftButton->hide();
    });
    dialog->setWindowModality(Qt::WindowModal);
    dialog->setWindowTitle(asComment?"Новый комментарий · #"+id(current):create?"Новая задача":"Изменить задачу #"+id(current));
    dialog->resize(580,450);
    auto *form=new QFormLayout(dialog);
    auto *project=new QComboBox(dialog);
    project->setObjectName("opTarget");
    for (int i=1;i<projects->count();++i) project->addItem(projects->itemText(i),projects->itemData(i));
    project->setCurrentIndex(projects->currentIndex()-1);
    project->setPlaceholderText("Выберите проект");
    form->addRow("Проект",project);
    form->setRowVisible(project,create);
    auto *title=new QLineEdit(dialog);
    title->setObjectName("opSubject");
    auto *due=new QLineEdit(dialog);
    due->setPlaceholderText("ГГГГ-ММ-ДД");
    auto *text=new QPlainTextEdit(dialog);
    text->setObjectName("opText");
    if (create) {
        title->setText(pending.letter.subject.left(255));
        text->setPlainText(pending.letter.body.isEmpty()?pending.excerpt:pending.letter.body);
    } else if (!asComment) {
        title->setText(current["subject"].toString());
        due->setText(current["dueDate"].toString());
        text->setPlainText(current["description"].toObject()["raw"].toString());
    }
    form->addRow("Тема",title);
    form->addRow("Срок",due);
    form->setRowVisible(title,!asComment);
    form->setRowVisible(due,!asComment);
    form->addRow(asComment?"Комментарий":"Описание",text);
    auto *info=new QLabel("Проверьте текст перед отправкой. "+base+" может уведомить участников проекта.");
    info->setTextFormat(Qt::PlainText);
    info->setWordWrap(true);
    form->addRow(info);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto *submit=buttons->addButton(asComment?"Опубликовать":create?"Создать в OpenProject":"Сохранить в OpenProject",
                                   QDialogButtonBox::ActionRole);
    submit->setObjectName("opSubmit");
    submit->setAutoDefault(false);
    form->addRow(buttons);
    connect(buttons,&QDialogButtonBox::rejected,dialog,&QDialog::reject);
    connect(submit,&QPushButton::clicked,dialog,[=,this] {
        QJsonObject data;
        auto route=path(current);
        const auto description=text->toPlainText();
        if (asComment) {
            if (description.trimmed().isEmpty()) { info->setText("Введите текст комментария."); return; }
            data["comment"]=QJsonObject{{"raw",description}};
            route+="/activities";
        } else {
            auto date=due->text().trimmed();
            if (title->text().trimmed().isEmpty() || (create && project->currentIndex()<0)) {
                info->setText("Укажите проект и тему задачи.");
                return;
            }
            if (!date.isEmpty() && !QDate::fromString(date,"yyyy-MM-dd").isValid()) {
                info->setText("Укажите срок в формате ГГГГ-ММ-ДД.");
                return;
            }
            data["subject"]=title->text().trimmed();
            data["description"]=QJsonObject{{"format","markdown"},{"raw",description}};
            if (!date.isEmpty()) data["dueDate"]=date;
            else if (!create && current["dueDate"].isString()) data["dueDate"]=QJsonValue::Null;
            if (create) route="/projects/"+QString::number(project->currentData().toLongLong())+"/work_packages";
            else data["lockVersion"]=current["lockVersion"];
        }
        dialog->sending=true;
        dialog->setEnabled(false);
        info->setText("Отправка…");
        request(route,[=,this](QJsonObject result,QString error) {
            dialog->sending=false;
            dialog->setEnabled(true);
            if (!error.isEmpty()) { info->setText(error); return; }
            auto number=asComment?current["id"].toInteger():result["id"].toInteger();
            if (number<=0) { info->setText("Не получен номер задачи. Проверьте проект перед повтором."); return; }
            if (create && pending.valid()) {
                QString letterId;
                if (!pending.letter.body.isEmpty()) {
                    QString reason;
                    if (MailTask::create(pending.letter,reason)) letterId=pending.letter.id();
                    else QMessageBox::warning(dialog,"Задача создана","Не удалось сохранить связь с письмом. "+reason);
                }
                if (!letterId.isEmpty() || !pending.thread.isEmpty())
                    prefs().setValue(key(number),QStringList{letterId,pending.accountKey,pending.thread});
                pending={};
                draftButton->hide();
            }
            dialog->accept();
            query->setText("#"+QString::number(number));
            projects->setCurrentIndex(0);
            tasksPage(1);
        },create || asComment?"POST":"PATCH",data);
    });
    dialog->open();
}
