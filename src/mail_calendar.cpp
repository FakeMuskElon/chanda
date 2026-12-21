#include "mail_calendar.hpp"
#include "mail_caldav.hpp"
#include <QCalendarWidget>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QSpinBox>
#include <QTimeEdit>
#include <QTimeZone>
#include <QUuid>
#include <QXmlStreamReader>

namespace {
QString stamp(QDateTime date) {
    return date.toUTC().toString("yyyyMMdd'T'HHmmss'Z'");
}

QString escape(QString s) {
    return s.replace("\\","\\\\").replace("\r","").replace("\n","\\n").replace(";","\\;").replace(",","\\,");
}

QByteArray fold(const QStringList &lines) {
    QByteArray result;
    for (const auto &line : lines) {
        const auto data = line.toUtf8();
        qsizetype start = 0;
        while (data.size()-start>74) {
            auto end = start+74;
            while ((uchar(data[end]) & 0xc0)==0x80) --end;
            result.append(data.constData()+start,end-start);
            result += "\r\n ";
            start = end;
        }
        result += data.mid(start) + "\r\n";
    }
    return result;
}

QRegularExpressionMatch find(const QString &text, const QString &pattern) {
    return QRegularExpression(pattern,QRegularExpression::CaseInsensitiveOption |
                                     QRegularExpression::UseUnicodePropertiesOption).match(text);
}
}

Calendar::Meeting Calendar::suggest(const MailMessage &letter,const QString &self,QDateTime now) {
    Meeting m;
    m.subject = letter.subject.simplified().remove(QRegularExpression(
        R"(^(?:(?:re|fw|fwd|ответ|пересылка)(?:\[\d+\])?\s*:\s*)+)",QRegularExpression::CaseInsensitiveOption));
    auto source = letter.body.left(12000);
    source = source.left(source.indexOf(QRegularExpression(R"(\n(?:>|-{3,}|От:|From:|С уважением))",
                                                          QRegularExpression::CaseInsensitiveOption)));
    const auto text = source + "\n" + m.subject;
    auto sent = QDateTime::fromString(letter.date,Qt::RFC2822Date).toLocalTime();
    auto base = sent.isValid() ? sent.date() : now.date();
    auto date = now.date();
    auto time = QTime(now.time().hour(),0).addSecs(3600);
    if (time.hour()==0) date = date.addDays(1);
    auto numeric = find(text,R"(\b([0-3]?\d)[./]([01]?\d)(?:[./](\d{4}|\d{2}))?\b)");
    auto named = find(text,R"(\b([0-3]?\d)\s+(января|февраля|марта|апреля|мая|июня|июля|августа|сентября|октября|ноября|декабря)(?:\s+(\d{4}))?\b)");
    auto iso = find(text,R"(\b(\d{4}-\d\d-\d\d)\b)");
    auto relative = find(text,R"(\b(сегодня|завтра|послезавтра)\b)");
    auto weekday = find(text,R"(\b(понедельник|вторник|сред[ау]|четверг|пятниц[ау]|суббот[ау]|воскресенье)\b)");
    QDate proposed;
    if (iso.hasMatch()) proposed = QDate::fromString(iso.captured(),Qt::ISODate);
    else if (numeric.hasMatch() || named.hasMatch()) {
        auto match = numeric.hasMatch() ? numeric : named;
        int month = match.captured(2).toInt();
        if (!month) month = QString("января февраля марта апреля мая июня июля августа сентября октября ноября декабря")
                                    .split(' ').indexOf(match.captured(2).toLower())+1;
        int year = match.captured(3).isEmpty() ? base.year() : match.captured(3).toInt();
        if (year<100) year += 2000;
        proposed = QDate(year,month,match.captured(1).toInt());
        if (match.captured(3).isEmpty() && proposed<base) proposed = proposed.addYears(1);
    } else if (relative.hasMatch()) {
        auto word = relative.captured().toLower();
        proposed = base.addDays(word=="сегодня" ? 0 : word=="завтра" ? 1 : 2);
    } else if (weekday.hasMatch()) {
        const int day = QString("по вт ср че пя су во").split(' ').indexOf(weekday.captured().left(2).toLower())+1;
        proposed = base.addDays((day-base.dayOfWeek()+7)%7);
    }
    if (proposed.isValid()) { date = proposed; m.foundDate = true; }
    // A quoted reply can contain the agreement, but mail delivery timestamps are not appointments.
    const auto flags = QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption;
    static const QRegularExpression clockPattern(
        R"((?<![\d:./-])\b([01]?\d|2[0-3])\h*[:‐‑–—-]\h*([0-5]\d)(?![./-]\d{4})(?:\h*(?:–|—|-|до)\h*([01]?\d|2[0-3])\h*[:‐‑–—-]\h*([0-5]\d))?\b)",flags);
    static const QRegularExpression zone(R"(^\h*[,()]?\h*(?:по\h+)?(?:мск|msk|москве|московскому\h+времени)\b)",flags);
    static const QRegularExpression header(R"(^(?:от|дата|отправлено|отправлен|кому|копия|from|sent|date|to|cc)\h*:|(?:пишет|написал[аи]?|wrote)\h*:\h*$)",flags);
    static const QRegularExpression agreed(R"((?:согласован[оа]?|договорились|подтверждаю|переносим|встречаемся|давайте|итого|подходит)\D{0,24}$)",flags);
    static const QRegularExpression rejected(R"((?:^|\s)не\h+(?:в\h+)?$)",flags);
    int best=-1;
    QRegularExpressionMatch clock;
    auto scan=[&](QString section,bool quoted) {
        for (auto line : section.split('\n')) {
            line.remove(QRegularExpression(R"(^[\s>]+)"));
            if (header.match(line).hasMatch()) continue;
            for (const auto &match : clockPattern.globalMatch(line)) {
                auto before=line.left(match.capturedStart());
                auto after=line.mid(match.capturedEnd());
                if (rejected.match(before).hasMatch() || find(after,R"(^\s+не\s+(?:подходит|смогу|получится))").hasMatch()) continue;
                const bool msk=zone.match(after).hasMatch() || find(before,R"(\bмск\h*[:—-]?\h*$)").hasMatch();
                const int score=(agreed.match(before).hasMatch()?8:0)+(msk?4:0)+
                    (find(before,R"(\b(?:в|на|с)\h*$)").hasMatch()?2:0);
                if (score<=best) continue;
                best=score;
                clock=match;
                m.moscow=msk;
                m.quotedTime=quoted;
            }
        }
    };
    scan(source,false);
    if (!clock.hasMatch()) {
        clock=find(source,R"(\bв\s+([01]?\d|2[0-3])\s*(?:час\w*|ч\b|мск\b))");
        if (clock.hasMatch()) m.moscow=find(source,R"(\bмск\b)").hasMatch();
    }
    if (!clock.hasMatch()) scan(m.subject,false);
    if (!clock.hasMatch()) scan(letter.body.left(12000).mid(source.size()),true);
    if (clock.hasMatch()) {
        time=QTime(clock.captured(1).toInt(),clock.captured(2).toInt());
        m.foundTime=true;
        if (!m.foundDate) date=now.date();
        if (!clock.captured(3).isEmpty()) {
            int span=time.secsTo(QTime(clock.captured(3).toInt(),clock.captured(4).toInt()))/60;
            if (span>0) m.minutes=span;
        }
    }
    auto duration = find(text,R"(\b(\d{1,3})\s*мин(?:ут\w*)?\b)");
    if (duration.hasMatch() && duration.captured(1).toInt()>0 && clock.captured(3).isEmpty())
        m.minutes = duration.captured(1).toInt();
    m.start = QDateTime(date,time);
    if (m.moscow)
        m.start = QDateTime(date,time,QTimeZone::fromSecondsAheadOfUtc(10800)).toLocalTime();
    m.place = find(text,R"((?:место(?: встречи)?|адрес|переговорная|ссылка|location)\s*:\s*([^\r\n]+))").captured(1).trimmed();
    if (m.place.isEmpty()) m.place = find(text,R"(https://[^\s<>]+)").captured();
    auto people = Compose::addresses(letter.sender+", "+letter.to+", "+letter.cc);
    people.removeIf([&](const QString &email){return email.compare(self,Qt::CaseInsensitive)==0;});
    m.attendees = people.join(", ");
    return m;
}

QByteArray Calendar::Meeting::ics(const QString &uid,const QString &organizer,bool invite) const {
    QStringList lines{"BEGIN:VCALENDAR","VERSION:2.0","PRODID:-//Chanda//Calendar//RU","BEGIN:VEVENT",
        "UID:"+uid,"DTSTAMP:"+stamp(QDateTime::currentDateTimeUtc()),"DTSTART:"+stamp(start),
        "DTEND:"+stamp(start.addSecs(minutes*60)),"SUMMARY:"+escape(subject),"LOCATION:"+escape(place)};
    QString description = notes;
    if (invite) {
        lines << "ORGANIZER:mailto:"+organizer;
        for (const auto &email : Compose::addresses(attendees))
            lines << "ATTENDEE;RSVP=TRUE:mailto:"+email;
    } else if (!attendees.isEmpty()) description += "\nУчастники: "+attendees;
    lines << "DESCRIPTION:"+escape(description.trimmed()) << "END:VEVENT" << "END:VCALENDAR";
    return fold(lines);
}

namespace {
QString davError(int code, const QByteArray &body) {
    if (body.contains("need-privileges")) return "Нет прав на создание встреч. Выберите свой календарь.";
    if (body.contains("valid-calendar-data") || body.contains("valid-calendar-object-resource"))
        return "Сервер отклонил формат события.";
    if (body.contains("valid-organizer") || body.contains("organizer-allowed"))
        return "Сервер не разрешил указанного организатора. Проверьте адрес ящика.";
    switch (code) {
    case 401: return "Сервер не принял учётные данные CalDAV. Проверьте логин почты и доступ к календарю.";
    case 403: return "Доступ запрещён. Проверьте права на выбранный календарь.";
    case 404: return "Адрес календаря не найден. Проверьте полный адрес ящика и нажмите «Подключить».";
    case 405: return "Сервер не поддерживает эту операцию по адресу календаря.";
    case 409: return "Конфликт данных. Обновите календарь перед повтором.";
    case 412: return "Встреча уже может быть записана. Обновите список перед повтором.";
    case 507: return "Недостаточно места в ящике.";
    default: return "Проверьте доступность CalDAV по HTTPS.";
    }
}

QStringList agenda(const QByteArray &data) {
    QStringList rows;
    QXmlStreamReader xml(data);
    while (!xml.atEnd()) {
        xml.readNext();
        if (!xml.isStartElement() || xml.name()!=u"calendar-data") continue;
        auto raw=xml.readElementText().replace("\r","").remove(QRegularExpression("\\n[ \\t]"));
        for (auto event : raw.split("BEGIN:VEVENT").mid(1)) {
            event=event.section("END:VEVENT",0,0);
            auto field=[&](QString key) {
                return find(event,"\n"+key+"(?:;[^:\\n]*)?:([^\\n]*)").captured(1)
                    .replace("\\,",",").replace("\\;",";").replace("\\n"," ");
            };
            auto start=field("DTSTART");
            auto date=QDateTime::fromString(start.left(15),"yyyyMMdd'T'HHmmss");
            if (start.endsWith('Z')) date.setTimeZone(QTimeZone::utc());
            else {
                QTimeZone zone(find(event,R"(\nDTSTART;[^:\n]*TZID=([^:;\n]+))").captured(1).toUtf8());
                if (zone.isValid()) date.setTimeZone(zone);
            }
            auto time = date.isValid()?date.toLocalTime().toString("HH:mm"):QString("Весь день");
            auto place = field("LOCATION");
            rows << time+"  "+field("SUMMARY")+(place.isEmpty()?QString():" · "+place);
        }
    }
    rows.sort();
    return rows;
}

class CalendarDialog : public QDialog {
public:
    using QDialog::QDialog;
    bool saving=false;
    void reject() override { if (!saving) QDialog::reject(); }
};
}

void Calendar::open(QWidget *parent,QString host,MailAccount account,const MailMessage &letter) {
    QNetworkAccessManager net;
    open(parent,host,account,letter,net);
}

void Calendar::open(QWidget *parent,QString host,MailAccount account,const MailMessage &letter,QNetworkAccessManager &net) {
    CalendarDialog dialog(parent);
    dialog.setWindowTitle("Календарь Kerio · "+host);
    dialog.resize(920,580);
    auto *layout=new QVBoxLayout(&dialog);
    auto *bar=new QHBoxLayout;
    layout->addLayout(bar);
    QString self=account.from.trimmed();
    if (!self.contains('@') && host.startsWith("mail.",Qt::CaseInsensitive))
        self += "@"+host.mid(5);
    auto *email=new QLineEdit(self);
    email->setPlaceholderText("Ваш адрес в Kerio");
    auto *load=new QPushButton("Подключить");
    auto *folders=new QComboBox;
    folders->setObjectName("calendarFolders");
    folders->setPlaceholderText("Выберите календарь");
    folders->setMinimumWidth(180);
    auto *refresh=new QPushButton("Обновить");
    bar->addWidget(new QLabel("Ящик"));
    bar->addWidget(email,1);
    bar->addWidget(load);
    bar->addWidget(folders,1);
    bar->addWidget(refresh);
    auto *columns=new QHBoxLayout;
    layout->addLayout(columns,1);
    auto *left=new QVBoxLayout;
    auto *day=new QCalendarWidget;
    day->setFirstDayOfWeek(Qt::Monday);
    day->setVerticalHeaderFormat(QCalendarWidget::NoVerticalHeader);
    auto *events=new QListWidget;
    events->setWordWrap(true);
    left->addWidget(day);
    left->addWidget(new QLabel("Встречи на выбранный день"));
    left->addWidget(events,1);
    columns->addLayout(left,1);
    auto *form=new QFormLayout;
    columns->addLayout(form,1);
    auto draft=suggest(letter,self,QDateTime::currentDateTime());
    day->setSelectedDate(draft.start.date());
    auto *title=new QLineEdit(draft.subject);
    auto *time=new QTimeEdit(draft.start.time());
    time->setDisplayFormat("HH:mm");
    auto *length=new QSpinBox;
    length->setRange(1,1440);
    length->setSuffix(" мин");
    length->setValue(draft.minutes);
    auto *place=new QLineEdit(draft.place);
    auto *people=new QLineEdit(draft.attendees);
    auto *notes=new QPlainTextEdit;
    auto *invite=new QCheckBox("Пригласить участников через Kerio");
    auto *save=new QPushButton("Сохранить в Kerio");
    save->setObjectName("calendarSave");
    auto *dateLabel=new QLabel;
    auto *help=new QLabel;
    help->setWordWrap(true);
    QStringList missing;
    if (!draft.foundDate) missing << "дата";
    if (!draft.foundTime) missing << "время";
    help->setText(letter.body.isEmpty() ? "Выберите день слева." :
        missing.isEmpty() ? "Проверьте данные из письма перед сохранением." :
        "В письме не найдены: "+missing.join(", ")+". Проверьте предложенные значения.");
    if (draft.moscow)
        help->setText(help->text()+" В письме: "+draft.start.toOffsetFromUtc(10800).toString("HH:mm")+" МСК.");
    if (draft.quotedTime) help->setText(help->text()+" Время взято из цитаты.");
    if (!draft.foundTime && !letter.body.isEmpty())
        help->setText(help->text()+" Следующий полный час — пример, укажите время вручную.");
    form->addRow(help);
    form->addRow("Тема",title);
    form->addRow("Дата",dateLabel);
    form->addRow("Начало на ПК",time);
    form->addRow("Длительность",length);
    form->addRow("Место / ссылка",place);
    form->addRow("Участники",people);
    form->addRow("Описание",notes);
    form->addRow(invite);
    auto *policy=new QLabel("Без приглашений адреса сохранятся в описании встречи. Исходное письмо не добавляется.");
    policy->setWordWrap(true);
    form->addRow(policy);
    form->addRow(save);
    auto *status=new QLabel;
    status->setObjectName("calendarStatus");
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    layout->addWidget(status);

    auto writable=[&] { return folders->currentData(Qt::UserRole+1).toBool(); };
    auto busy=[&](bool active) {
        email->setEnabled(!active);
        load->setEnabled(!active);
        folders->setEnabled(!active);
        refresh->setEnabled(!active && folders->count());
        day->setEnabled(!active);
        save->setEnabled(!active && writable());
    };
    busy(false);
    using Done=std::function<void(const QByteArray &,const QUrl &)>;
    using Request=std::function<void(QUrl,QByteArray,QByteArray,Done,int)>;
    QString login=account.user;
    const auto uid=QUuid::createUuid().toString(QUuid::WithoutBraces);
    Request request;
    request=[&](QUrl url,QByteArray method,QByteArray payload,Done done,int attempts) {
        const bool put=method=="PUT";
        busy(true);
        dialog.saving=put;
        status->setText(put?"Сохраняю встречу…":"Загружаю календарь Kerio…");
        QNetworkRequest req(url);
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
        req.setTransferTimeout(20000);
        req.setRawHeader("Authorization","Basic "+(login+":"+account.password).toUtf8().toBase64());
        req.setRawHeader("Content-Type",put?"text/calendar; charset=utf-8":"application/xml; charset=utf-8");
        if (put) req.setRawHeader("If-None-Match","*");
        else req.setRawHeader("Depth","1");
        auto *reply=net.sendCustomRequest(req,method,payload);
        QObject::connect(reply,&QNetworkReply::readyRead,reply,[reply] {
            if (reply->bytesAvailable()>8*1024*1024) reply->abort();
        });
        QObject::connect(reply,&QNetworkReply::finished,&dialog,[&,reply,done,put,url,method,payload,attempts] {
            reply->deleteLater();
            int code=reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const auto location=reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
            auto next=url.resolved(location);
            if (attempts<3 && !location.isEmpty() && Dav::sameServer(next,url) && next!=url &&
                (code==307 || code==308 || (!put && (code==301 || code==302)))) {
                request(next,method,payload,done,attempts+1);
                return;
            }
            if (code==401 && method=="PROPFIND" && attempts<3 && login==account.user &&
                !login.contains('@') && self.section('@',0,0).compare(login,Qt::CaseInsensitive)==0) {
                login=self;
                request(url,method,payload,done,attempts+1);
                return;
            }
            dialog.saving=false;
            busy(false);
            const auto data=reply->readAll();
            if (reply->error()!=QNetworkReply::NoError || (put ? (code!=200 && code!=201 && code!=204) : code!=207) ||
                (put && (data.trimmed().startsWith('<') || reply->rawHeader("Content-Type").contains("text/html")))) {
                auto reason=code ? QString("HTTP %1. ").arg(code)+davError(code,data) : reply->errorString();
                auto message="Kerio · "+QString::fromLatin1(method)+" · "+reason;
                if (put) message+=" Подтверждения записи нет. Проверьте календарь перед повтором.";
                status->setText(message);
                if (put) QMessageBox::warning(&dialog,"Сохранение встречи",message);
                return;
            }
            done(data,url);
        });
    };
    auto updateDay=[&] {
        auto date=day->selectedDate();
        dateLabel->setText(date.toString("dd.MM.yyyy"));
        events->clear();
        if (folders->currentIndex()<0) return;
        auto start=stamp(date.startOfDay());
        auto end=stamp(date.addDays(1).startOfDay());
        auto report=QString(R"(<c:calendar-query xmlns:d="DAV:" xmlns:c="urn:ietf:params:xml:ns:caldav">
<d:prop><c:calendar-data><c:expand start="%1" end="%2"/></c:calendar-data></d:prop>
<c:filter><c:comp-filter name="VCALENDAR"><c:comp-filter name="VEVENT"><c:time-range start="%1" end="%2"/>
</c:comp-filter></c:comp-filter></c:filter></c:calendar-query>)").arg(start,end);
        request(folders->currentData().toUrl(),"REPORT",report.toUtf8(),[&](const QByteArray &data,const QUrl &) {
            events->addItems(agenda(data));
            if (!writable()) {
                status->setText("Календарь только для чтения. Выберите другой календарь.");
                return;
            }
            status->setText(events->count()?QString("Встреч за день: %1").arg(events->count()):
                "Календарь подключён. На этот день встреч нет. Можно создать встречу справа.");
        },0);
    };
    QList<QUrl> pending;
    QSet<QUrl> visited;
    std::function<void()> discoverNext;
    discoverNext=[&] {
        const auto target=pending.takeFirst();
        visited.insert(target);
        request(target,"PROPFIND",R"(<d:propfind xmlns:d="DAV:" xmlns:c="urn:ietf:params:xml:ns:caldav">
<d:prop><d:current-user-principal/><c:calendar-home-set/><d:displayname/><d:resourcetype/>
<d:current-user-privilege-set/><c:supported-calendar-component-set/></d:prop></d:propfind>)",
                [&](const QByteArray &data,const QUrl &actual) {
            visited.insert(actual);
            const auto listing=Dav::parse(data,actual);
            if (!listing.valid) {
                status->setText("Kerio вернул некорректный список календарей CalDAV.");
                return;
            }
            for (const auto &folder : listing.calendars) {
                if (folders->findData(folder.url)>=0) continue;
                const bool canSave=folder.access!=Dav::Access::ReadOnly;
                const int i=folders->count();
                folders->addItem(folder.name+(canSave?"":" (только чтение)"),folder.url);
                folders->setItemData(i,canSave,Qt::UserRole+1);
                if (canSave && (!writable() || folder.name.toLower()=="calendar" ||
                                folder.name.toLower()=="календарь")) folders->setCurrentIndex(i);
            }
            auto enqueue=[&](const QUrl &url) {
                if (!url.isEmpty() && !visited.contains(url) && !pending.contains(url) &&
                    pending.size()+visited.size()<12) pending.append(url);
            };
            for (const auto &home : listing.homes) enqueue(home);
            if (listing.homes.isEmpty() && !folders->count()) enqueue(listing.principal);
            if (!pending.isEmpty()) {
                discoverNext();
                return;
            }
            if (folders->count()) {
                if (folders->currentIndex()<0) folders->setCurrentIndex(0);
                busy(false);
                updateDay();
            } else if (listing.rejectedUrl) {
                status->setText("Kerio указал неподдерживаемый адрес календаря. Проверьте адрес сервера CalDAV.");
            } else if (listing.denied) {
                status->setText("Kerio не разрешил доступ к календарям. Проверьте права CalDAV.");
            } else {
                status->setText("Kerio не вернул календарей для встреч. Проверьте адрес ящика и доступ к CalDAV.");
            }
        },0);
    };
    auto discover=[&] {
        folders->clear();
        events->clear();
        busy(false);
        self=email->text().trimmed();
        if (Compose::addresses(self)!=QStringList{self}) {
            status->setText("Укажите полный адрес своего ящика Kerio.");
            return;
        }
        QUrl base;
        base.setScheme("https");
        base.setHost(host);
        base.setPath("/caldav/users/"+self.section('@',1)+"/"+self.section('@',0,0)+"/");
        pending={base};
        visited.clear();
        discoverNext();
    };
    updateDay();
    QObject::connect(email,&QLineEdit::textEdited,&dialog,[&] { folders->clear(); events->clear(); busy(false); });
    QObject::connect(load,&QPushButton::clicked,&dialog,discover);
    QObject::connect(refresh,&QPushButton::clicked,&dialog,updateDay);
    QObject::connect(day,&QCalendarWidget::selectionChanged,&dialog,updateDay);
    QObject::connect(folders,&QComboBox::activated,&dialog,updateDay);
    QObject::connect(save,&QPushButton::clicked,&dialog,[&] {
        draft.subject=title->text().trimmed();
        draft.start=QDateTime(day->selectedDate(),time->time());
        draft.minutes=length->value();
        draft.place=place->text().trimmed();
        draft.notes=notes->toPlainText();
        draft.attendees=people->text().trimmed();
        if (draft.subject.isEmpty() || !draft.start.isValid()) {
            status->setText("Укажите тему, дату и время.");
            return;
        }
        if (invite->isChecked()) {
            auto addresses=Compose::addresses(draft.attendees);
            if (addresses.isEmpty() || addresses.contains(self,Qt::CaseInsensitive) ||
                draft.attendees.split(QRegularExpression("[,;\\s]+"),Qt::SkipEmptyParts)!=addresses) {
                status->setText("Проверьте участников. Разделяйте адреса запятыми и исключите свой адрес.");
                return;
            }
            draft.attendees=addresses.join(", ");
        }
        auto summary=folders->currentText()+" · "+draft.start.toString("dd.MM.yyyy HH:mm")+
                     " · "+QString::number(draft.minutes)+" мин\n"+draft.subject+"\n"+draft.place;
        if (draft.start<QDateTime::currentDateTime()) summary.prepend("Внимание: встреча в прошлом.\n");
        if (invite->isChecked()) summary+="\nKerio может отправить приглашения: "+draft.attendees;
        QMessageBox confirm(QMessageBox::Question,"Сохранить встречу в Kerio?",{},QMessageBox::Yes|QMessageBox::Cancel,&dialog);
        confirm.setTextFormat(Qt::PlainText);
        confirm.setText(summary);
        confirm.setDefaultButton(QMessageBox::Cancel);
        if (confirm.exec()!=QMessageBox::Yes) return;
        auto url=folders->currentData().toUrl().resolved(QUrl(uid+".ics"));
        request(url,"PUT",draft.ics(uid,self,invite->isChecked()),[&](const QByteArray &,const QUrl &) {
            QMessageBox::information(&dialog,"Календарь Kerio","Сервер подтвердил сохранение встречи.");
            dialog.accept();
        },0);
    });
    discover();
    dialog.exec();
}
