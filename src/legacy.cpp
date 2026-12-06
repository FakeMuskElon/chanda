#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QTextStream>

namespace {
QStringList lines(const QString &path) {
    QFile file(path);
    QStringList result;
    if (file.open(QIODevice::ReadOnly)) {
        QTextStream stream(&file);
        while (!stream.atEnd()) {
            const QString line = stream.readLine();
            if (!line.isEmpty())
                result.append(line);
        }
    }
    return result;
}

QJsonObject place(const QString &path) {
    const auto separator = path.indexOf("::/");
    return {{"path", QDir::fromNativeSeparators(separator < 0 ? path : path.left(separator))},
            {"archive", separator >= 0}, {"inside", separator < 0 ? QString{} : path.mid(separator + 3)}};
}

QJsonObject convertTab(const QJsonObject &tab, const QJsonObject &session) {
    const QString path = tab["Path"].toString();
    const auto chat = tab["Chat"].toObject();
    if (!chat.isEmpty())
        return {{"kind", "codex"}, {"folder", QDir::fromNativeSeparators(path)},
                {"thread", chat["Id"]}, {"draft", chat["Draft"]}, {"fullAccess", chat["FullAccess"]},
                {"model", chat["Model"]}, {"effort", chat["Effort"]}};
    QJsonArray history;
    const auto back = tab["Back"].toArray();
    for (qsizetype i = back.size(); i > 0; --i)
        history.append(place(back.at(i-1).toString()));
    const auto position = history.size();
    history.append(place(path));
    for (const auto next : tab["Forward"].toArray())
        history.append(place(next.toString()));
    QJsonArray selected;
    for (const auto row : tab["Selected"].toArray()) {
        const auto key = place(row.toString().section(QChar::Null, 0, 0));
        selected.append(key[key["archive"].toBool() ? "inside" : "path"]);
    }
    const QHash<QString, QString> labels{{"Документ", "Документы"}, {"Таблица", "Таблицы"},
        {"Презентация", "Презентации"}, {"Архив", "Архивы"}, {"Файл", "Другое"}};
    const auto oldFilter = tab["Filters"].toObject();
    QJsonArray types;
    for (const auto type : oldFilter["Types"].toArray())
        types.append(labels.value(type.toString(), type.toString()));
    const QJsonObject filter{{"types", types}, {"min", oldFilter["Min"]}, {"max", oldFilter["Max"]},
                             {"from", oldFilter["From"]}, {"to", oldFilter["To"]}};
    const auto sort = tab["Sort"].toString();
    return {{"kind", "files"}, {"history", history}, {"position", position}, {"selected", selected},
        {"hidden", session["Hidden"]}, {"panel", session["FiltersVisible"].toBool() ? 2 :
                                                  session["Preview"].toBool(true) ? 1 : 0},
        {"sort", sort == "Size" ? 1 : sort == "Modified" ? 2 : 0}, {"descending", tab["Descending"]},
        {"query", tab["Query"]}, {"deep", tab["Deep"]}, {"filter", filter}};
}
} // namespace

void importLegacySettings(QSettings &settings, const QDir &folder, const QStringList &defaults) {
    if (!settings.allKeys().isEmpty() || !folder.exists())
        return;
    const auto theme = lines(folder.filePath("theme.txt"));
    if (!theme.isEmpty())
        settings.setValue("dark", theme.first().trimmed() != "light");
    QStringList favorites;
    for (const auto &path : lines(folder.filePath("favorites.txt")))
        favorites.append(QDir::fromNativeSeparators(path));
    if (!favorites.isEmpty())
        settings.setValue("favorites", favorites);

    const QHash<QString, QString> tools{{"NewFile", "Новый файл"}, {"NewFolder", "Новая папка"},
        {"Copy", "Копировать"}, {"Cut", "Вырезать"}, {"Paste", "Вставить"}, {"Cmd", "Командная строка"},
        {"Properties", "Свойства"}, {"TogglePreview", "Просмотр"}, {"ToggleFilters", "Фильтры"},
        {"Codex", "Кодекс"}, {"Rename", "Переименовать"}, {"Delete", "Удалить"}, {"CopyPath", "Копировать путь"}};
    QStringList order, visible;
    for (const auto &line : lines(folder.filePath("toolbar.txt"))) {
        const bool disabled = line.startsWith('-');
        const auto label = tools.value(disabled ? line.mid(1) : line);
        if (!label.isEmpty() && !order.contains(label)) {
            order.append(label);
            if (!disabled)
                visible.append(label);
        }
    }
    if (!order.isEmpty()) {
        for (const auto &label : defaults)
            if (!order.contains(label))
                visible.append(label);
        settings.setValue("toolbar", visible);
        settings.setValue("toolbarOrder", order);
    }

    QFile json(folder.filePath("session.json"));
    if (!json.open(QIODevice::ReadOnly))
        return;
    const auto session = QJsonDocument::fromJson(json.readAll()).object();
    if (session["Version"].toInt() != 1)
        return;
    QJsonArray tabs;
    int index = 0, active = 0;
    for (const auto row : session["Tabs"].toArray()) {
        const auto tab = row.toObject();
        if (!tab["Path"].toString().isEmpty()) {
            if (index == session["ActiveTab"].toInt())
                active = tabs.size();
            tabs.append(convertTab(tab, session));
        }
        ++index;
    }
    if (!tabs.isEmpty()) {
        settings.setValue("tabs", QJsonDocument(tabs).toJson(QJsonDocument::Compact));
        settings.setValue("activeTab", active);
    }
}