#include "mail_caldav.hpp"
#include <QXmlStreamReader>

namespace Calendar::Dav {
bool sameServer(const QUrl &url, const QUrl &base) {
    const auto path = url.path();
    return url.isValid() && url.scheme() == "https" && !url.host().isEmpty() && url.host() == base.host()
        && url.port(443) == base.port(443) && url.userInfo().isEmpty() && !url.hasFragment() && !url.hasQuery()
        && (path.startsWith("/caldav/") || path.startsWith("/full-calendars/"))
        && !path.contains('\\') && !path.split('/').contains("..");
}

namespace {
struct Properties {
    QString name, principal;
    QStringList homes;
    bool calendar = false, components = false, events = false, privileges = false, create = false;
};

// Each propstat has its own HTTP status. Kerio may deny individual optional
// properties while returning the calendar type or home URL successfully.
void readProperties(QXmlStreamReader &xml, Properties &props) {
    while (xml.readNextStartElement()) {
        const auto key = xml.name().toString();
        if (key == "displayname") {
            props.name = xml.readElementText().trimmed();
        } else if (key == "calendar-home-set" || key == "current-user-principal") {
            while (xml.readNextStartElement()) {
                if (xml.name() != u"href") xml.skipCurrentElement();
                else if (key == "calendar-home-set") props.homes.append(xml.readElementText().trimmed());
                else props.principal = xml.readElementText().trimmed();
            }
        } else if (key == "resourcetype") {
            while (xml.readNextStartElement()) {
                props.calendar |= xml.name() == u"calendar";
                xml.skipCurrentElement();
            }
        } else if (key == "supported-calendar-component-set") {
            while (xml.readNextStartElement()) {
                if (xml.name() == u"comp") {
                    props.components = true;
                    props.events |= xml.attributes().value("name").compare(u"VEVENT", Qt::CaseInsensitive) == 0;
                }
                xml.skipCurrentElement();
            }
        } else if (key == "current-user-privilege-set") {
            while (xml.readNextStartElement()) {
                if (xml.name() != u"privilege") {
                    xml.skipCurrentElement();
                    continue;
                }
                while (xml.readNextStartElement()) {
                    props.privileges = true;
                    props.create |= xml.name() == u"bind" || xml.name() == u"write" || xml.name() == u"all";
                    xml.skipCurrentElement();
                }
            }
        } else xml.skipCurrentElement();
    }
}

int status(QXmlStreamReader &xml) {
    return xml.readElementText().simplified().section(' ', 1, 1).toInt();
}

void readResponse(QXmlStreamReader &xml, const QUrl &base, Listing &result) {
    QString href;
    Properties props;
    while (xml.readNextStartElement()) {
        if (xml.name() == u"href") {
            href = xml.readElementText().trimmed();
        } else if (xml.name() == u"propstat") {
            auto candidate = props;
            int code = 0;
            while (xml.readNextStartElement()) {
                if (xml.name() == u"prop") readProperties(xml, candidate);
                else if (xml.name() == u"status") code = status(xml);
                else xml.skipCurrentElement();
            }
            if (code >= 200 && code < 300) props = candidate;
        } else if (xml.name() == u"status") {
            const auto code = status(xml);
            result.denied |= code == 403 || code == 401;
        } else xml.skipCurrentElement();
    }

    auto resolve = [&](const QString &value) -> QUrl {
        if (value.isEmpty()) return {};
        auto url = base.resolved(QUrl(value));
        if (!sameServer(url, base)) {
            result.rejectedUrl = true;
            return {};
        }
        if (!url.path().endsWith('/'))
            url.setPath(url.path(QUrl::FullyEncoded) + '/', QUrl::StrictMode);
        return url;
    };
    const auto url = resolve(href);
    if (url.isEmpty()) return;
    if (url.matches(base, QUrl::StripTrailingSlash)) {
        for (const auto &home : props.homes) {
            const auto next = resolve(home);
            if (!next.isEmpty() && !result.homes.contains(next)) result.homes.append(next);
        }
        result.principal = resolve(props.principal);
    }
    if (!props.calendar || (props.components && !props.events)) return;
    const auto access = !props.privileges ? Access::Unknown : props.create ? Access::Create : Access::ReadOnly;
    result.calendars.append({props.name.isEmpty() ? url.path().section('/', -2, -2) : props.name, url, access});
}
}

Listing parse(const QByteArray &data, const QUrl &base) {
    Listing result;
    QXmlStreamReader xml(data);
    if (!xml.readNextStartElement() || xml.name() != u"multistatus") return {};
    while (xml.readNextStartElement()) {
        if (xml.name() == u"response") readResponse(xml, base, result);
        else xml.skipCurrentElement();
    }
    while (!xml.atEnd()) xml.readNext();
    if (xml.hasError()) return {};
    result.valid = true;
    return result;
}
}
