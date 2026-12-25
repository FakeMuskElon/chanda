#include "appearance.hpp"
#include "ai_farm.hpp"
#include "ai_provider.hpp"
#include "project_context.hpp"
#include "context_dialog.hpp"
#include "mail_tab.hpp"
#include "mail_attachment.hpp"
#include "mail_calendar.hpp"
#include "mail_recipients.hpp"
#include "mail_caldav.hpp"
#include "openproject.hpp"
#include "mail_credentials.hpp"
#include "mail_task.hpp"
#include "imap_client.hpp"
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include "assistant.hpp"
#include "assistant_mascot.hpp"
#include "bentwire_character.hpp"
#include "browser.hpp"
#include "codex.hpp"
#include "editor.hpp"
#include "extension_package.hpp"
#include "files.hpp"
#include "window.hpp"
#include "updates.hpp"
#include "miniz.h"

#include <QAction>
#include <QApplication>
#include <QBuffer>
#include <QTextEdit>
#include <QCheckBox>
#include <QContextMenuEvent>
#include <QCryptographicHash>
#include <QClipboard>
#include <QDropEvent>
#include <QDialog>
#include <QDesktopServices>
#include <QDataStream>
#include <QDateTime>
#include <QMimeData>
#include <QToolButton>
#include <QToolTip>
#include <QComboBox>
#include <QFile>
#include <QFileDialog>
#include <QFontDatabase>
#include <QInputDialog>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QCompleter>
#include <QAbstractItemView>
#include <QListWidget>
#include <QDialogButtonBox>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPdfWriter>
#include <QPushButton>
#include <QScopeGuard>
#include <QScrollBar>
#include <QSettings>
#include <QSplitter>
#include <QSpinBox>
#include <QStatusBar>
#include <QStandardPaths>
#include <QTabBar>
#include <QTabWidget>
#include <QTableView>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QTextBlock>
#include <QTextLayout>
#include <QTimer>
#include <QToolBar>
#include <QTreeWidget>
#include <QtTest>
#include <algorithm>
#include <iostream>
#include <QTcpServer>
#include <QTcpSocket>

namespace {
bool put(const QString &path, const QByteArray &data) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}
QByteArray get(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}

bool triggerContextAction(QWidget *widget, const QPoint &point, const QString &label) {
    bool triggered = false;
    QTimer choose;
    choose.setSingleShot(true);
    QObject::connect(&choose, &QTimer::timeout, widget, [&] {
        for (auto *top : QApplication::topLevelWidgets()) {
            auto *menu = qobject_cast<QMenu *>(top);
            if (!menu || !menu->isVisible())
                continue;
            for (auto *action : menu->actions()) {
                if (action->text() == label) {
                    action->trigger();
                    triggered = true;
                    break;
                }
            }
            menu->close();
        }
    });
    choose.start(0);
    widget->customContextMenuRequested(point);
    return triggered;
}

int mockServer() {
    const auto emitPacket = [](const QJsonObject &obj) {
        std::cout << QJsonDocument(obj).toJson(QJsonDocument::Compact).constData() << std::endl;
    };
    const bool assistant = QDir::current().dirName() == "assistant-fixture";
    const bool holdTurn = QDir::current().dirName() == "indicator-fixture";
    const bool followups = QDir::current().dirName() == "followup-fixture";
    int turnNumber = 0;
    int limitsRead = 0;
    QString activeTurn;
    QJsonArray calls;
    const bool imageFixture = QDir::current().dirName() == "generated-image-fixture";
    const auto imageItems = [](bool history) {
        const auto path = QDir::current().filePath("рисунок (1).png");
        const QString data = QString::fromLatin1(get("inline.png").toBase64());
        QJsonObject inlineItem{{"type", "imageGeneration"}, {"id", "inline"}, {"status", "completed"}};
        if (history)
            inlineItem["fileId"] = "remote-copy";
        else
            inlineItem["result"] = data;
        const QJsonObject toolImage{{"type", "image"}, {"mimeType", "image/png"}, {"data", data}};
        const QString url = "data:image/png;base64," + data;
        return QJsonArray{
            QJsonObject{{"type", "imageGeneration"}, {"id", "saved"}, {"status", "completed"},
                        {"fileId", "remote-id"}, {"savedPath", path}},
            inlineItem,
            QJsonObject{{"type", "mcpToolCall"}, {"id", "tool"},
                        {"result", QJsonObject{{"content", QJsonArray{toolImage}}}}},
            QJsonObject{{"type", "dynamicToolCall"}, {"id", "dynamic"},
                        {"contentItems", QJsonArray{QJsonObject{{"type", "inputImage"}, {"imageUrl", url}}}}},
            QJsonObject{{"type", "functionCallOutput"}, {"id", "function"},
                        {"output", QJsonArray{QJsonObject{{"type", "input_image"}, {"image_url", url}}}}},
            QJsonObject{{"type", "imageGeneration"}, {"id", "missing"}, {"status", "completed"}, {"fileId", "unknown"}}
        };
    };
    const auto rollout = QDir::current().filePath("mock-rollout.jsonl");
    const auto sourceCapture = qEnvironmentVariable("CHANDA_TEST_CONTEXT_CAPTURE");
    QString threadName;
    bool sourceInstructions = false;
    for (std::string line; std::getline(std::cin, line);) {
        const auto packet = QJsonDocument::fromJson(QByteArray::fromStdString(line)).object();
        const auto id = packet.value("id");
        const auto method = packet["method"].toString();
        const auto params = packet["params"].toObject();
        QJsonObject result;
        if (qEnvironmentVariableIsSet("CHANDA_TEST_CHOICES")) {
            if (method=="turn/start") {
                emitPacket({{"id",id},{"result",QJsonObject{{"turn",QJsonObject{{"id","fixture-turn"}}}}}});
                const QJsonArray options{QJsonObject{{"label","PDF"},{"description","Документ"}},QJsonObject{{"label","CSV"}}};
                const QJsonArray questions{QJsonObject{{"id","format"},{"question","Формат?"},{"options",options}},
                                           QJsonObject{{"id","title"},{"question","Название?"}}};
                emitPacket({{"method","item/tool/requestUserInput"},{"id","ask"},{"params",QJsonObject{
                    {"threadId","fixture-thread"},{"questions",questions}}}});
                continue;
            }
            if (id=="ask") {
                if (!put(sourceCapture,QJsonDocument(packet["result"].toObject()).toJson())) return 24;
                emitPacket({{"method","turn/completed"},{"params",QJsonObject{{"threadId","fixture-thread"},
                    {"turn",QJsonObject{{"id","fixture-turn"},{"status","completed"}}}}}});
                continue;
            }
        }
        if (qEnvironmentVariableIsSet("CHANDA_TEST_MAILBOX")) {
            if (method=="thread/start") {
                const auto tools=params["dynamicTools"].toArray();
                if (tools.size()!=1 || tools.first().toObject()["name"]!="chanda_mail" ||
                    !params["developerInstructions"].toString().contains("недоверенные данные")) return 21;
            }
            if (method=="turn/start") {
                emitPacket({{"id",id},{"result",QJsonObject{{"turn",QJsonObject{{"id","fixture-turn"}}}}}});
                emitPacket({{"method","item/tool/call"},{"id","mail-query"},{"params",QJsonObject{
                    {"threadId","fixture-thread"},{"tool","chanda_mail"},{"arguments",QJsonObject{{"action","folders"}}}}}});
                continue;
            }
            if (id=="mail-query") {
                const auto data=packet["result"].toObject();
                if (!data["success"].toBool() || !QJsonDocument(data).toJson().contains("INBOX") ||
                    QJsonDocument(data).toJson().contains("dummy-secret")) return 22;
                emitPacket({{"method","turn/completed"},{"params",QJsonObject{{"threadId","fixture-thread"},
                    {"turn",QJsonObject{{"id","fixture-turn"},{"status","completed"}}}}}});
                if (!put(sourceCapture,"ok")) return 23;
                continue;
            }
        }
        if (followups && method.startsWith("turn/")) {
            const auto input = params["input"].toArray();
            const auto prompt = input.at(0).toObject()["text"].toString();
            if (method == "turn/start" && !activeTurn.isEmpty())
                return 12;
            if (method == "turn/steer" && (activeTurn.isEmpty() || params["expectedTurnId"] != activeTurn))
                return 13;
            if (params["threadId"] != "fixture-thread")
                return 14;
            if (input.size() > 1) {
                const auto image = input.last().toObject();
                const auto url = image["url"].toString();
                const auto png = method == "turn/start" ? get(image["path"].toString()) :
                    QByteArray::fromBase64(url.section(',', 1).toLatin1());
                if (QImage::fromData(png).size() != QSize(40, 20))
                    return 15;
            }
            calls.append(method + " " + prompt);
            if (!put("calls.json", QJsonDocument(calls).toJson()))
                return 16;
            if (prompt == "reject") {
                emitPacket({{"id", id}, {"error", QJsonObject{{"code", -32000}, {"message", "Fixture rejection"}}}});
                continue;
            }
            if (method == "turn/start") {
                activeTurn = QString::number(++turnNumber);
                result["turn"] = QJsonObject{{"id", activeTurn}};
            } else if (method == "turn/steer") {
                result["turnId"] = activeTurn;
            }
            emitPacket({{"id", id}, {"result", result}});
            if (prompt == "finish" || prompt == "automatic" || method == "turn/interrupt") {
                const QJsonObject finished{{"id", activeTurn}, {"status", method == "turn/interrupt" ? "interrupted" : "completed"}};
                emitPacket({{"method", "turn/completed"}, {"params", QJsonObject{{"threadId", "fixture-thread"}, {"turn", finished}}}});
                activeTurn.clear();
            }
            continue;
        }
        if (method == "initialized")
            continue;
        if (method == "account/read")
            result["account"] = QJsonObject{{"type", "chatgpt"}};
        if (method == "account/rateLimits/read") {
            ++limitsRead;
            const QJsonObject weekly{{"usedPercent", 37}, {"windowDurationMins", 10080}, {"resetsAt", 1800000000}};
            const QJsonObject hourly{{"usedPercent", 11}, {"windowDurationMins", 300}};
            const QJsonObject codex{{"limitId", "codex"}, {"primary", hourly}, {"secondary", weekly}};
            if (limitsRead == 1) {
                const QJsonObject other{{"limitName", "Review"}, {"primary", QJsonObject{{"usedPercent", 0}}}};
                result["rateLimits"] = codex;
                result["rateLimitsByLimitId"] = QJsonObject{{"codex", codex}, {"review", other}};
            } else if (limitsRead == 2) {
                result["rateLimits"] = QJsonObject{{"primary", QJsonObject{{"usedPercent", 100}, {"windowDurationMins", 10080}}}};
            } else if (limitsRead == 3) {
                result["rateLimits"] = QJsonObject{{"primary", QJsonObject{{"windowDurationMins", 10080}}}};
            } else if (limitsRead == 4) {
                emitPacket({{"id", id}, {"error", QJsonObject{{"code", -32000}, {"message", "unavailable"}}}});
                continue;
            } else {
                result["rateLimits"] = QJsonObject{{"primary", hourly}};
            }
        }
        if (method == "model/list")
            result["data"] = QJsonArray{QJsonObject{{"model", "fixture"}, {"isDefault", true}}};
        if (method == "thread/read") {
            result["thread"] = QJsonObject{{"id", params["threadId"]}, {"cwd", QDir::currentPath()},
                {"historyMode", "paginated"}, {"name", threadName}};
            if (assistant && QFile::exists(rollout))
                result["thread"] = QJsonObject{{"id", params["threadId"]}, {"cwd", QDir::currentPath()},
                    {"historyMode", "paginated"}, {"path", rollout}};
        }
        if (method == "thread/list") {
            const auto other = QString::fromUtf8(qgetenv("CHANDA_TEST_OTHER_CHAT"));
            const bool archived = params["archived"].toBool();
            const bool next = params.contains("cursor") || params.contains("searchTerm");
            const QJsonObject row = archived ? QJsonObject{{"id", "archived-chat"}, {"cwd", other}, {"name", "Архивный чат"}} :
                next ? QJsonObject{{"id", "other-chat"}, {"cwd", other}, {"name", "Другой проект"}} :
                       QJsonObject{{"id", "first-chat"}, {"cwd", other}, {"name", "Первый чат"}};
            if (row["name"].toString().contains(params["searchTerm"].toString(), Qt::CaseInsensitive))
                result["data"] = QJsonArray{row};
            if (!next && !archived && !params.contains("searchTerm"))
                result["nextCursor"] = "page-2";
        }
        if (method == "thread/name/set") {
            threadName = params["name"].toString();
            if (params["threadId"] != "other-chat" || threadName != "Новое название")
                return 7;
        }
        if (method == "thread/turns/list" && imageFixture) {
            auto items = imageItems(true);
            items.append(QJsonObject{{"type", "agentMessage"}, {"id", "final"},
                {"text", "Итог ![готово](<рисунок (1).png>) ![](<эскиз (2).png>) и ![ссылка](https://example.test/preview.png)"}});
            result["data"] = QJsonArray{QJsonObject{{"items", items}}};
        } else if (method == "thread/turns/list") {
            const bool first = !packet["params"].toObject().contains("cursor");
            auto message = first ? QStringLiteral("Начало") : QStringLiteral("Конец");
            if (params["threadId"] == "long-history")
                message.prepend(QStringLiteral("Строка длинного ответа\n").repeated(150));
            const auto item = QJsonObject{{"type", "agentMessage"}, {"id", first ? "start-id" : "a"},
                                          {"text", message}};
            result["data"] = QJsonArray{QJsonObject{{"items", QJsonArray{item}}}};
            if (first)
                result["nextCursor"] = "page-2";
        }
        if (method == "thread/start" || method == "thread/resume") {
            const bool mail = qEnvironmentVariableIsSet("CHANDA_TEST_MAIL");
            if (params["sandbox"] != (mail ? "workspace-write" : "danger-full-access") ||
                params["approvalPolicy"] != (mail ? "on-request" : "never"))
                return 3;
            if (assistant && (!params["developerInstructions"].toString().contains("чанда") ||
                             (method == "thread/resume" && params["threadId"] != "assistant-thread")))
                return 8;
            sourceInstructions = params["developerInstructions"].toString().contains("недоверенные исходные материалы");
            result["thread"] = QJsonObject{{"id", assistant ? "assistant-thread" : "fixture-thread"}};
        }
        if (method == "turn/start" && (holdTurn || imageFixture)) {
            result["turn"] = QJsonObject{{"id", "fixture-turn"}};
        } else if (method == "turn/start" && assistant) {
            const auto content = params["input"].toArray();
            if (params["threadId"] != "assistant-thread" || content.size() != 1 ||
                    !content.first().toObject()["text"].toString().startsWith("Вопрос"))
                return 9;
            if (!put(rollout, "{\"fixture\":true}\n"))
                return 10;
            result["turn"] = QJsonObject{{"id", "fixture-turn"}};
        } else if (method == "turn/start" && !sourceCapture.isEmpty()) {
            if (qEnvironmentVariableIsSet("CHANDA_TEST_MAIL") &&
                (params["sandboxPolicy"].toObject()["type"] != "workspaceWrite" || params["approvalPolicy"] != "on-request"))
                return 17;
            const auto content = params["input"].toArray();
            bool loadedImage = false;
            for (const auto item : content) {
                const auto part = item.toObject();
                if (part["type"] == "localImage")
                    loadedImage = !QImage(part["path"].toString()).isNull();
            }
            const QJsonObject capture{{"input", content}, {"rules", sourceInstructions}, {"image", loadedImage}};
            if (!put(sourceCapture, QJsonDocument(capture).toJson()))
                return 11;
            result["turn"] = QJsonObject{{"id", "fixture-turn"}};
        } else if (method == "turn/start") {
            const auto content = params["input"].toArray();
            const auto first = content.at(0).toObject();
            const bool imageOnly = first["type"] == "localImage";
            const auto policy = params["sandboxPolicy"].toObject()["type"].toString();
            if (policy != (imageOnly ? "workspaceWrite" : "dangerFullAccess") ||
                    params["approvalPolicy"] != (imageOnly ? "on-request" : "never"))
                return 4;
            if (imageOnly ? content.size() != 1
                          : (content.size() != 2 || first["text"] != "Привет"))
                return 5;
            const auto imageItem = content.last().toObject();
            const QImage image(imageItem["path"].toString());
            if (imageItem["type"] != "localImage" || image.size() != QSize(40, 20) ||
                    image.pixelColor(0, 0) != QColor(Qt::blue))
                return 6;
            result["turn"] = QJsonObject{{"id", "fixture-turn"}};
        }
        if (!id.isUndefined())
            emitPacket({{"id", id}, {"result", result}});
        const auto notify = [&](const QString &event, QJsonObject params) {
            params["threadId"] = assistant ? "assistant-thread" : "fixture-thread";
            emitPacket({{"method", event}, {"params", params}});
        };
        if (imageFixture && method == "turn/start") {
            const auto items = imageItems(false);
            for (const auto item : items)
                notify("item/completed", {{"item", item}});
            notify("item/completed", {{"item", items.first()}});
        } else if ((holdTurn || imageFixture) && method == "turn/interrupt") {
            notify("turn/completed", {{"turn", QJsonObject{{"id", "fixture-turn"}, {"status", "interrupted"}}}});
        } else if (method == "turn/start" && !holdTurn) {
            notify("item/agentMessage/delta", {{"itemId", "a"}, {"delta", "Проверка"}});
            notify("item/completed", {{"item", QJsonObject{{"type", "agentMessage"}, {"id", "a"},
                                                            {"text", "Проверка связи"}}}});
            notify("turn/completed", {{"turn", QJsonObject{{"id", "fixture-turn"}, {"status", "completed"}}}});
        }
    }
    return 0;
}
} // namespace

class Checks final : public QObject {
    Q_OBJECT
    QTemporaryDir tmp;
    QUrl externalUrl;
    Q_INVOKABLE void captureUrl(const QUrl &url) { externalUrl = url; }

    void submitSource(Codex *chat, const QString &capture) {
        QVERIFY(chat);
        auto *bar = chat->findChild<QWidget *>("codexSource");
        auto *input = chat->findChild<QPlainTextEdit *>("codexInput");
        auto *transcript = chat->findChild<QTextBrowser *>("codexTranscript");
        QVERIFY(bar && bar->isVisible() && input && transcript);
        QVERIFY(!QFileInfo::exists(capture));
        QTRY_COMPARE(chat->currentStatus(), "Codex готов.");
        input->setPlainText("Вопрос по источнику");
        QTest::keyClick(input, Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(transcript->toPlainText().contains("Проверка связи"), 10000);
        QVERIFY(bar->isHidden());
    }

private slots:
    void initTestCase() {
        QVERIFY(tmp.isValid());
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, tmp.filePath("config"));
        QSettings(QSettings::IniFormat, QSettings::UserScope, "Listva", "Listva C++").setValue("dark", true);
    }
    void tabMenusAndCodexPanel() {
        Window window(tmp.path());
        window.show();
        auto *tabs = window.findChild<QTabWidget *>("mainTabs");
        auto *bar = tabs->tabBar();
        auto *plus = qobject_cast<QToolButton *>(tabs->cornerWidget());
        QVERIFY(plus);
        for (int i = 0; i < 3; ++i)
            plus->click();
        QVERIFY(tabs->count() >= 4);
        auto *first = tabs->widget(0);
        auto *second = tabs->widget(1);
        QVERIFY(triggerContextAction(bar, bar->tabRect(1).center(), "Закрыть вкладки справа"));
        QCOMPARE(tabs->count(), 2);
        QCOMPARE(tabs->widget(0), first);
        QCOMPARE(tabs->widget(1), second);
        QVERIFY(triggerContextAction(bar, bar->tabRect(1).center(), "Закрыть остальные вкладки"));
        QCOMPARE(tabs->count(), 1);
        QCOMPARE(tabs->widget(0), second);
        QVERIFY(triggerContextAction(bar, bar->tabRect(0).center(), "Закрыть все вкладки"));
        QCOMPARE(tabs->count(), 1);
        QVERIFY(tabs->widget(0) != second);

        const auto path = tmp.filePath("bulk-close.txt");
        QVERIFY(put(path, "original"));
        window.openTextFile(path);
        auto *edit = tabs->currentWidget()->findChild<QPlainTextEdit *>("editorText");
        QVERIFY(edit);
        edit->insertPlainText("draft");
        QTimer cancel;
        connect(&cancel, &QTimer::timeout, &window, [&cancel] {
            if (auto *prompt = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                cancel.stop();
                prompt->reject();
            }
        });
        cancel.start(10);
        QVERIFY(triggerContextAction(bar, bar->tabRect(0).center(), "Закрыть все вкладки"));
        QCOMPARE(tabs->count(), 2);
        QVERIFY(edit->document()->isModified());
        QCOMPARE(get(path), QByteArray("original"));

        Codex chat(tmp.path(), {});
        auto *toggle = chat.findChild<QToolButton *>("codexTreeToggle");
        auto *tree = chat.findChild<QWidget *>("codexFileTree");
        QVERIFY(toggle && tree && tree->isVisibleTo(&chat));
        toggle->click();
        QVERIFY(!tree->isVisibleTo(&chat));
        Codex restored(tmp.path(), chat.state());
        QVERIFY(!restored.findChild<QWidget *>("codexFileTree")->isVisibleTo(&restored));
        restored.findChild<QToolButton *>("codexTreeToggle")->click();
        QVERIFY(restored.findChild<QWidget *>("codexFileTree")->isVisibleTo(&restored));
    }

    void codexChatLinks() {
        const QString subdir = tmp.filePath("Каталог ссылок");
        QVERIFY(QDir().mkpath(subdir));
        const QString file = QDir(subdir).filePath("текст (1).txt");
        QVERIFY(put(file, "linked file"));
        const QString web = "https://example.test/a_(b)?x=1&y=two";
        const QString message = "[Документ](<Каталог ссылок/текст (1).txt:12>)\n"
            "[Папка](Каталог ссылок)\n" + web + ".\n" + QUrl::fromLocalFile(file).toString(QUrl::FullyEncoded) +
            "\n`" + QDir::toNativeSeparators(file) + "`\n[Недоступная схема](javascript:alert(1)) <b>текст</b>";
        const QJsonObject tab{{"kind", "codex"}, {"folder", tmp.path()},
                              {"messages", QJsonArray{QJsonObject{{"role", "Кодекс"}, {"text", message}}}}};
        QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "Listva", "Listva C++");
        prefs.setValue("tabs", QJsonDocument(QJsonArray{tab}).toJson());
        prefs.setValue("extensions/codex/enabled", true);
        prefs.setValue("web/enabled", false);
        qputenv("LISTVA_CODEX_EXE", tmp.filePath("offline").toUtf8());
        QDesktopServices::setUrlHandler("https", this, "captureUrl");
        const auto cleanup = qScopeGuard([&] {
            QDesktopServices::unsetUrlHandler("https");
            qunsetenv("LISTVA_CODEX_EXE");
            prefs.remove("tabs");
            prefs.remove("web/enabled");
            prefs.remove("extensions/codex/enabled");
        });
        Window window({});
        window.show();
        auto *tabs = window.findChild<QTabWidget *>("mainTabs");
        auto *chat = qobject_cast<Codex *>(tabs->currentWidget());
        QVERIFY(chat);
        auto *log = chat->findChild<QTextBrowser *>("codexTranscript");
        auto point = [log](const QString &label) {
            QTextCursor cursor = log->document()->find(label);
            cursor.setPosition(cursor.selectionStart() + 1);
            return log->cursorRect(cursor).center();
        };
        QCOMPARE(QUrl(log->anchorAt(point("Документ"))).toLocalFile(), file);
        QCOMPARE(QUrl(log->anchorAt(point(QDir::toNativeSeparators(file)))).toLocalFile(), file);
        QCOMPARE(QUrl(log->anchorAt(point("file:///"))).toLocalFile(), file);
        const auto label = log->document()->find("Документ");
        const auto linkColor = [&](bool background) {
            for (const auto &range : label.block().layout()->formats()) {
                const int offset = label.selectionStart() - label.block().position();
                if (range.start <= offset && offset < range.start + range.length)
                    return (background ? range.format.background() : range.format.foreground()).color();
            }
            return QColor{};
        };
        const auto hover = [&](const QString &label) {
            const auto local = point(label);
            QMouseEvent move(QEvent::MouseMove, local, log->viewport()->mapToGlobal(local),
                             Qt::NoButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(log->viewport(), &move);
        };
        hover("Документ");
        QTRY_COMPARE(linkColor(true), log->palette().highlight().color());
        hover("Недоступная схема");
        QTRY_COMPARE(linkColor(false), log->palette().link().color());
        auto palette = log->palette();
        palette.setColor(QPalette::Link, QColor("#e6bc42"));
        log->setPalette(palette);
        QTRY_COMPARE(linkColor(false), palette.link().color());
        QVERIFY(log->toPlainText().contains("<b>текст</b>"));
        QVERIFY(log->anchorAt(point("Недоступная схема")).isEmpty());
        QTest::mouseClick(log->viewport(), Qt::LeftButton, Qt::NoModifier, point(web));
        QCOMPARE(externalUrl, QUrl(web));
        QCOMPARE(tabs->currentWidget(), chat);
        QTest::mouseClick(log->viewport(), Qt::LeftButton, Qt::NoModifier, point("Документ"));
        auto *editor = qobject_cast<TextEditor *>(tabs->currentWidget());
        QVERIFY(editor);
        QCOMPARE(editor->path(), QFileInfo(file).canonicalFilePath());
        tabs->tabCloseRequested(tabs->currentIndex());
        QCOMPARE(tabs->currentWidget(), chat);
        QVERIFY(triggerContextAction(log, point("Документ"), "Открыть директорию расположения"));
        auto *folder = qobject_cast<Browser *>(tabs->currentWidget());
        QVERIFY(folder);
        QCOMPARE(folder->folder(), subdir);
        QTRY_VERIFY(folder->state()["selected"].toArray().contains(file));
        tabs->tabCloseRequested(tabs->currentIndex());
        QTest::mouseClick(log->viewport(), Qt::LeftButton, Qt::NoModifier, point("Папка"));
        folder = qobject_cast<Browser *>(tabs->currentWidget());
        QVERIFY(folder);
        QCOMPARE(folder->folder(), subdir);
    }

    void codexOpensAtLastMessage_data() {
        QTest::addColumn<bool>("scrollUp");
        QTest::newRow("follow last page") << false;
        QTest::newRow("read first page") << true;
    }
    void codexOpensAtLastMessage() {
        QFETCH(bool, scrollUp);
        QTabWidget tabs;
        tabs.resize(1140, 620);
        tabs.addTab(new QWidget(&tabs), "Файлы");
        QJsonArray messages;
        for (int i = 0; i < 80; ++i)
            messages.append(QJsonObject{{"role", "Кодекс"}, {"text", QStringLiteral("Сохранённый длинный ответ ").repeated(16)}});
        auto *chat = new Codex(tmp.path(), {{"thread", "long-history"}, {"messages", messages}}, &tabs);
        tabs.addTab(chat, "Codex");
        auto *log = chat->findChild<QTextBrowser *>("codexTranscript");
        QVERIFY(log);
        auto *scroll = log->verticalScrollBar();
        tabs.show();
        tabs.setCurrentWidget(chat);
        QTRY_VERIFY(log->isVisible() && scroll->maximum() > 0);
        QTRY_COMPARE(scroll->value(), scroll->maximum());

        qputenv("LISTVA_CODEX_EXE", QApplication::applicationFilePath().toUtf8());
        const auto reset = qScopeGuard([] { qunsetenv("LISTVA_CODEX_EXE"); });
        if (scrollUp)
            connect(chat, &Codex::stateChanged, chat, [=] {
                if (chat->readingHistory() && log->toPlainText().endsWith("Начало"))
                    scroll->setValue(50);
            });
        chat->activate();
        QTRY_VERIFY(log->toPlainText().endsWith("Конец") && !chat->readingHistory());
        QCOMPARE(scroll->value(), scrollUp ? 50 : scroll->maximum());
        scroll->setValue(scroll->maximum() / 3);
        const int position = scroll->value();
        tabs.setCurrentIndex(0);
        tabs.setCurrentWidget(chat);
        QCoreApplication::processEvents();
        QCOMPARE(scroll->value(), position);
    }

    void codexChoices() {
        QTemporaryDir root;
        const QJsonArray messages{QJsonObject{{"role","Кодекс"},{"text","Формат?\n\n1. PDF\n2. CSV"}}};
        Codex chat(root.path(),{{"messages",messages},{"draft","За март"}});
        chat.resize(880,650);
        chat.show();
        auto *view=chat.findChild<QTextBrowser*>("codexTranscript");
        auto *input=chat.findChild<QPlainTextEdit*>("codexInput");
        QVERIFY(view && input);
        auto buttons=view->viewport()->findChildren<QPushButton*>("codexChoice");
        QCOMPARE(buttons.size(),2);
        QVERIFY(!view->toPlainText().contains("CSV"));
        QTRY_VERIFY(buttons.first()->y() > view->cursorRect(view->document()->find("Формат")).bottom());
        for (auto *button : buttons) {
            QVERIFY(button->isVisible());
            QVERIFY(view->viewport()->rect().contains(button->geometry()));
            QTest::mouseClick(button,Qt::LeftButton);
        }
        QCOMPARE(input->toPlainText(),"CSV\nЗа март");
        QVERIFY(buttons.last()->isChecked() && !buttons.first()->isChecked());
        view->setFixedHeight(90);
        auto *scroll=view->verticalScrollBar();
        QTRY_VERIFY(scroll->maximum()>0);
        scroll->setValue(0);
        const int before=buttons.first()->y();
        scroll->setValue(scroll->maximum());
        QCOMPARE(buttons.first()->y(),before-scroll->maximum());
        QVERIFY(view->viewport()->rect().contains(buttons.last()->geometry()));
        Codex normal(root.path(),{{"messages",QJsonArray{QJsonObject{{"role","Кодекс"},{"text","Шаги\n1. A\n2. B"}}}}});
        QVERIFY(!normal.findChild<QPushButton*>("codexChoice"));
    }

    void codexQuestionForm() {
        QTemporaryDir root;
        auto capture=root.filePath("capture");
        qputenv("LISTVA_CODEX_EXE", QApplication::applicationFilePath().toUtf8());
        qputenv("CHANDA_TEST_CONTEXT_CAPTURE", capture.toUtf8());
        qputenv("CHANDA_TEST_CHOICES","1");
        const auto cleanup = qScopeGuard([] {
            qunsetenv("LISTVA_CODEX_EXE");
            qunsetenv("CHANDA_TEST_CONTEXT_CAPTURE");
            qunsetenv("CHANDA_TEST_CHOICES");
        });
        Codex chat(root.path(),{});
        chat.show();
        chat.activate();
        QTRY_COMPARE(chat.currentStatus(),"Codex готов.");
        auto *input=chat.findChild<QPlainTextEdit*>("codexInput");
        input->setPlainText("Отчёт");
        QTest::keyClick(input,Qt::Key_Return);
        QTRY_VERIFY(chat.findChild<QDialogButtonBox*>());
        auto *buttons=chat.findChild<QDialogButtonBox*>();
        auto *ok=buttons->button(QDialogButtonBox::Ok);
        auto *list=buttons->parentWidget()->findChild<QListWidget*>();
        auto notes=buttons->parentWidget()->findChildren<QLineEdit*>();
        QCOMPARE(notes.size(),2);
        QVERIFY(list && !ok->isEnabled());
        list->setCurrentRow(0);
        notes[0]->setText("  Альбомный  ");
        QVERIFY(!ok->isEnabled());
        notes[1]->setText("Итоги");
        QVERIFY(ok->isEnabled());
        ok->click();
        QTRY_VERIFY(!get(capture).isEmpty());
        auto answers=QJsonDocument::fromJson(get(capture)).object()["answers"].toObject();
        QCOMPARE(answers["format"].toObject()["answers"].toArray(),(QJsonArray{"PDF","Альбомный"}));
        QCOMPARE(answers["title"].toObject()["answers"].toArray(),QJsonArray{"Итоги"});
    }

    void codexMessageReply() {
        QTemporaryDir root;
        QDir folder(root.filePath("followup-fixture"));
        QVERIFY(folder.mkpath("."));
        qputenv("LISTVA_CODEX_EXE", QApplication::applicationFilePath().toUtf8());
        const auto cleanup=qScopeGuard([] { qunsetenv("LISTVA_CODEX_EXE"); });
        const QString original="Первый пункт\nВторой пункт";
        const QJsonArray history{QJsonObject{{"role","Кодекс"},{"text",original}}};
        Codex chat(folder.path(),{{"messages",history},{"draft","Подробнее"}});
        chat.resize(980,600);
        chat.show();
        chat.activate();
        QTRY_COMPARE(chat.currentStatus(),"Codex готов.");
        auto *view=chat.findChild<QTextBrowser*>("codexTranscript");
        auto *input=chat.findChild<QPlainTextEdit*>("codexInput");
        auto *cancel=chat.findChild<QToolButton*>("cancelCodexReply");
        QVERIFY(view && input && cancel);
        auto part=view->document()->find("Второй");
        view->setTextCursor(part);
        QVERIFY(triggerContextAction(view,view->cursorRect(part).center(),"Ответить"));
        QCOMPARE(chat.state()["replyText"].toString(),"Второй");
        QVERIFY(cancel->isVisible());
        cancel->click();
        QVERIFY(!cancel->isVisible());
        QCOMPARE(input->toPlainText(),"Подробнее");
        auto point=view->cursorRect(view->document()->find("Первый")).center();
        QTimer poll;
        connect(&poll,&QTimer::timeout,view,[] {
            if (auto *menu=qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
                for (auto *action:menu->actions())
                    if (action->text()=="Ответить") { action->trigger(); break; }
                menu->close();
            }
        });
        poll.start(30);
        QTest::mousePress(view->viewport(),Qt::LeftButton,Qt::NoModifier,point);
        QTRY_COMPARE_WITH_TIMEOUT(chat.state()["replyText"].toString(),original,2000);
        QTest::mouseRelease(view->viewport(),Qt::LeftButton,Qt::NoModifier,point);
        poll.stop();
        QCOMPARE(input->toPlainText(),"Подробнее");
        QTest::keyClick(input,Qt::Key_Return);
        const auto calls=folder.filePath("calls.json");
        QTRY_VERIFY(!get(calls).isEmpty());
        QCOMPARE(QJsonDocument::fromJson(get(calls)).array().first().toString(),
                 "turn/start > Кодекс:\n> Первый пункт\n> Второй пункт\n\nПодробнее");
        QVERIFY(!chat.state().contains("replyText"));
    }

    void codexQuotes() {
        const QJsonArray history{QJsonObject{{"role","Вы"},{"text","Мой вопрос"}},
            QJsonObject{{"role","Кодекс"},{"text","Первый пункт\n\nКакой формат нужен?\nКакой срок?"}}};
        Codex chat(tmp.path(),{{"messages",history},{"draft","Черновик"}});
        chat.resize(980,600);
        chat.show();
        auto *view=chat.findChild<QTextBrowser*>("codexTranscript");
        auto *input=chat.findChild<QPlainTextEdit*>("codexInput");
        auto *quote=chat.findChild<QToolButton*>("codexQuote");
        QVERIFY(view && input && quote);
        view->setTextCursor(view->document()->find("Мой вопрос"));
        QVERIFY(!quote->isVisible());
        auto selected=view->document()->find("формат");
        view->setTextCursor(selected);
        QVERIFY(quote->isVisible());
        quote->click();
        QCOMPARE(input->toPlainText(),"Черновик\n\n> формат\n\n");
        input->undo();
        QCOMPARE(input->toPlainText(),"Черновик");
        QVERIFY(triggerContextAction(view,view->cursorRect(selected).center(),"Цитировать выделенное"));
        input->insertPlainText("PDF");
        auto last=view->document()->find("срок");
        last.clearSelection();
        view->setTextCursor(last);
        QVERIFY(triggerContextAction(view,view->cursorRect(last).center(),"Цитировать абзац"));
        QCOMPARE(input->toPlainText(),"Черновик\n\n> формат\n\nPDF\n\n> Какой срок?\n\n");
        input->insertPlainText("Завтра");
        auto multiple=view->document()->find("Какой формат");
        multiple.setPosition(view->document()->find("срок?").position(),QTextCursor::KeepAnchor);
        view->setTextCursor(multiple);
        quote->click();
        QVERIFY(input->toPlainText().endsWith("Завтра\n\n> Какой формат нужен?\n> Какой срок?\n\n"));
        QCOMPARE(chat.state()["draft"].toString(),input->toPlainText());
        QCOMPARE(chat.state()["messages"].toArray(),history);
    }

    void codexPinnedReplies() {
        const auto prefix = QString(49, QChar(u'я')) + QStringLiteral("🌿");
        const QString marker = "вторая строка <ответа>";
        const QJsonObject repeated{{"role", "Кодекс"}, {"text", prefix + "\n" + marker}};
        const QJsonObject filler{{"role", "Вы"}, {"text", QStringLiteral("Промежуток\n").repeated(40)}};
        const QJsonObject shortReply{{"role", "Кодекс"}, {"text", "План работ"}, {"itemId", "unique"}};
        QJsonArray messages{filler, repeated, filler, repeated, filler, shortReply, filler};
        QJsonObject saved{{"thread", "pinned-chat"}, {"messages", messages}, {"draft", "Мой черновик"}};
        const auto pinAt = [](QTextBrowser *log, QTextCursor cursor) {
            if (cursor.isNull())
                return false;
            cursor.clearSelection();
            log->setTextCursor(cursor);
            log->ensureCursorVisible();
            return triggerContextAction(log, log->cursorRect(cursor).center(), "Закрепить ответ");
        };
        auto secondMatch = [&](QTextBrowser *log) {
            return log->document()->find(marker, log->document()->find(marker));
        };
        {
            Codex chat(tmp.path(), saved);
            chat.resize(1200, 620);
            chat.show();
            auto *log = chat.findChild<QTextBrowser *>("codexTranscript");
            auto *list = chat.findChild<QListWidget *>("codexPinList");
            QVERIFY(log && list);
            QVERIFY(!pinAt(log, log->document()->find("Промежуток")));
            QVERIFY(pinAt(log, secondMatch(log)));
            QCOMPARE(list->count(), 1);
            QVERIFY(list->isVisible());
            QCOMPARE(list->item(0)->text(), prefix + "…");
            QVERIFY(pinAt(log, secondMatch(log)));
            QCOMPARE(list->count(), 1);
            QToolButton *rename = nullptr;
            for (auto *button : chat.findChildren<QToolButton *>())
                if (button->text() == "Переименовать")
                    rename = button;
            QVERIFY(rename && rename->isEnabled());
            QTimer::singleShot(0, &chat, [] {
                if (auto *dialog = qobject_cast<QInputDialog *>(QApplication::activeModalWidget())) {
                    dialog->setTextValue("Второй пример");
                    dialog->accept();
                }
            });
            rename->click();
            QCOMPARE(list->item(0)->text(), "Второй пример");
            QVERIFY(pinAt(log, log->document()->find("План работ")));
            QCOMPARE(list->count(), 2);
            QCOMPARE(list->item(1)->text(), "План работ");
            saved = chat.state();
            QVERIFY(saved["pinsVisible"].toBool());
            QCOMPARE(saved["draft"].toString(), "Мой черновик");
        }
        messages[5] = QJsonObject{{"role", "Кодекс"}, {"itemId", "unique"}, {"text", "Уточнённый план"}};
        messages.prepend(filler);
        saved["messages"] = messages;
        Codex restored(tmp.path(), saved);
        restored.resize(1200, 620);
        restored.show();
        auto *list = restored.findChild<QListWidget *>("codexPinList");
        auto *log = restored.findChild<QTextBrowser *>("codexTranscript");
        QVERIFY(list->isVisible());
        QCOMPARE(list->count(), 2);
        for (int row = 0; row < 2; ++row) {
            const bool secondExample = list->item(row)->text() == "Второй пример";
            const auto target = secondExample ? secondMatch(log) : log->document()->find("Уточнённый план");
            log->verticalScrollBar()->setValue(0);
            QVERIFY(log->cursorRect(target).top() > log->viewport()->height());
            const auto point = list->visualItemRect(list->item(row)).center();
            QTest::mouseClick(list->viewport(), Qt::LeftButton, Qt::NoModifier, point);
            QTRY_VERIFY(log->viewport()->rect().contains(log->cursorRect(target).center()));
            QCOMPARE(log->extraSelections().size(), 1);
            QCOMPARE(log->extraSelections().first().cursor.block(), target.block().previous());
        }
        Codex other(tmp.path(), {{"thread", "unrelated-chat"}, {"messages", messages}});
        QCOMPARE(other.findChild<QListWidget *>("codexPinList")->count(), 0);
        QVERIFY(triggerContextAction(list, list->visualItemRect(list->item(0)).center(), "Открепить"));
        QCOMPARE(list->count(), 1);
        Codex reopened(tmp.path(), saved);
        QCOMPARE(reopened.findChild<QListWidget *>("codexPinList")->count(), 1);
        QCOMPARE(reopened.state()["messages"], saved["messages"]);
    }

#ifdef Q_OS_WIN
    void optionalSshTerminal() {
        const auto port = qEnvironmentVariableIntValue("CHANDA_CHECK_SSH_PORT");
        if (!port)
            QSKIP("Requires a local SSH test server");
        Window window(tmp.path());
        window.show();
        window.findChild<QToolButton *>("settingsButton")->click();
        auto *settings = window.findChild<QDialog *>("appSettings");
        auto *enable = settings->findChild<QCheckBox *>("enableSsh");
        enable->setChecked(true);
        auto *label = settings->findChild<QLabel *>("sshInstallStatus");
        QTRY_COMPARE_WITH_TIMEOUT(label->text(), "SSH-клиент установлен.", 60000);
        settings->close();
        window.findChild<QToolButton *>("quickSsh")->click();
        auto *tabs = window.findChild<QTabWidget *>("mainTabs");
        auto *ssh = tabs->currentWidget();
        QCOMPARE(ssh->objectName(), "sshTab");
        ssh->findChild<QLineEdit *>("sshHost")->setText("127.0.0.1");
        ssh->findChild<QLineEdit *>("sshUser")->setText("chanda-test");
        ssh->findChild<QSpinBox *>("sshPort")->setValue(port);
        ssh->findChild<QPushButton *>("sshConnect")->click();
        QTRY_VERIFY_WITH_TIMEOUT(ssh->findChild<QWidget *>("sshTerminal"), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(qEnvironmentVariable("CHANDA_CHECK_SSH_MARKER")), 30000);
        auto *process = ssh->findChild<QProcess *>();
        QPointer<QProcess> guard(process);
        QVERIFY(process && process->state() == QProcess::Running);
        tabs->tabCloseRequested(tabs->currentIndex());
        QTRY_VERIFY(!guard);
    }
#endif

    void files() {
        QDir root(tmp.path());
        QVERIFY(root.mkpath("исходная/пустая"));
        QVERIFY(root.mkdir("копия"));
        const QString file = root.filePath("исходная/пример.txt");
        QVERIFY(put(file, QString("Листва").toUtf8()));
        const auto token = std::make_shared<std::atomic_bool>(false);
        const Files::Location where{root.filePath("исходная"), {}, false};
        auto list = Files::list(where, "пример", true, false, token);
        QCOMPARE(list.entries.size(), 1);
        QCOMPARE(Files::preview(where, list.entries.first()).text, QString("Листва"));
        const auto target = root.filePath("копия/исходная");
        QCOMPARE(Files::transfer(where.path, target, false, false), QString{});
        QVERIFY(QFileInfo(target + "/пустая").isDir());
        QCOMPARE(get(target + "/пример.txt"), get(file));
        QVERIFY(!Files::transfer(where.path, where.path + "/внутри", false, false).isEmpty());
        QVERIFY(!Files::transfer(file, target + "/пример.txt", false, false).isEmpty());
        QVERIFY(put(file, "second version"));
        QCOMPARE(Files::transfer(file, target + "/пример.txt", false, true), QString{});
        QCOMPARE(get(target + "/пример.txt"), QByteArray("second version"));
        QCOMPARE(Files::transfer(target + "/пример.txt", target + "/renamed.txt", true, false), QString{});
        QVERIFY(!QFileInfo::exists(target + "/пример.txt"));
        QCOMPARE(get(target + "/renamed.txt"), QByteArray("second version"));
        Files::Filter filter;
        filter.min = "1,5 МиБ";
        filter.max = "2 MB";
        QDate from, to;
        qint64 min, max;
        QVERIFY(Files::parseFilter(filter, from, to, min, max));
        QCOMPARE(min, 1572864);
        QCOMPARE(max, 2000000);
        filter.to = "31.02.2026";
        QVERIFY(!Files::parseFilter(filter, from, to, min, max));
    }
    void updateReleases() {
        const auto row = [](QString tag) {
            return QJsonObject{{"tag_name", tag}, {"draft", false}, {"prerelease", false}};
        };
        auto preview = row("v9.0.0");
        preview["prerelease"] = true;
        auto draft = row("v8.0.0");
        draft["draft"] = true;
        auto stable = row("v1.10.0");
        const auto url = QStringLiteral("https://github.com/FakeMuskElon/chanda/releases/download/"
                                        "v1.10.0/Chanda-1.10.0-Windows-x64-portable.zip");
        QJsonObject asset{{"name", url.section('/', -1)}, {"size", 123}, {"state", "uploaded"},
                          {"browser_download_url", url}, {"digest", "sha256:" + QString(64, 'a')}};
        QString error;
        const auto check = [&](QString arch = "x64") {
            stable["assets"] = QJsonArray{asset};
            const QJsonArray rows{preview, row("v2.0.0-beta"), stable, row("v1.9.9"), draft};
            return Updates::latest(QJsonDocument(rows).toJson(), arch, error);
        };
        const auto release = check();
        QVERIFY(error.isEmpty());
        QCOMPARE(release.version, QVersionNumber(1,10,0));
        QCOMPARE(release.download, QUrl(url));
        QCOMPARE(release.sha256.size(), 32);
        QCOMPARE(release.size, 123);
        QVERIFY(check("arm64").download.isEmpty());
        asset["browser_download_url"] = "https://example.org/other.zip";
        QVERIFY(check().download.isEmpty());
        asset["browser_download_url"] = url;
        asset.remove("digest");
        QVERIFY(check().download.isEmpty());
        Updates::latest("not JSON", "x64", error);
        QVERIFY(!error.isEmpty());
        QVERIFY(Updates::trustedRedirect(QUrl("https://release-assets.githubusercontent.com/download")));
        QVERIFY(!Updates::trustedRedirect(QUrl("http://release-assets.githubusercontent.com/download")));
        QVERIFY(!Updates::trustedRedirect(QUrl("https://release-assets.githubusercontent.com.example.org/download")));
    }

    void updateInstallation() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QDir package(root.filePath("package"));
        QVERIFY(package.mkpath("plugins/platforms"));
        QStringList paths;
        for (auto *name : {"Chanda.exe", "qt.conf", "Chanda.portable", "Qt6Core.dll", "Qt6Gui.dll",
                           "libgcc_s_seh-1.dll", "libstdc++-6.dll", "libwinpthread-1.dll",
                           "Qt6Widgets.dll", "Qt6Network.dll", "plugins/platforms/qwindows.dll"}) {
            paths << package.filePath(name);
            QVERIFY(put(paths.last(), "new"));
        }
        const auto archive = package.filePath("test.zip");
        QCOMPARE(Files::createZip(paths, archive), QString());
        Updates::Release release;
        release.size = QFileInfo(archive).size();
        QDir stage(root.path());
        QVERIFY(!Updates::prepare(archive, stage, release).isEmpty());
        QVERIFY(!stage.exists("payload"));
        release.sha256 = QCryptographicHash::hash(get(archive), QCryptographicHash::Sha256);
        QCOMPARE(Updates::prepare(archive, stage, release), QString());
        QDir payload(stage.filePath("payload"));
        for (bool portable : {true, false}) {
            QDir app(root.filePath(portable ? "portable" : "installed"));
            const QDir bin(portable ? app.path() : app.filePath("bin"));
            QVERIFY(bin.mkpath("data"));
            QVERIFY(app.mkpath("plugins/platforms"));
            if (portable) QVERIFY(put(bin.filePath("Chanda.portable"), {}));
            const auto exe = bin.filePath("Chanda.exe");
            const auto plugin = app.filePath("plugins/platforms/qwindows.dll");
            QVERIFY(put(exe, "old"));
            QVERIFY(put(plugin, "old"));
            QVERIFY(put(bin.filePath("qt.conf"), "old"));
            QVERIFY(put(bin.filePath("data/settings.ini"), "preserve"));
            const auto fail = Updates::install(payload, bin, QDir(app.filePath("rollback")), [] { return false; });
            QVERIFY(!fail.isEmpty());
            QCOMPARE(get(exe), "old");
            QCOMPARE(get(plugin), "old");
            QVERIFY(!bin.exists("Qt6Core.dll"));
            QVERIFY(!bin.exists("libstdc++-6.dll"));
            QCOMPARE(Updates::install(payload, bin, QDir(app.filePath("backup")), [] { return true; }), QString());
            QCOMPARE(get(exe), "new");
            QCOMPARE(get(plugin), "new");
            QCOMPARE(get(bin.filePath("libstdc++-6.dll")), "new");
            QCOMPARE(get(bin.filePath("qt.conf")), portable ? "new" : "old");
            QCOMPARE(bin.exists("Chanda.portable"), portable);
            QCOMPARE(get(bin.filePath("data/settings.ini")), "preserve");
            QCOMPARE(get(app.filePath(portable ? "backup/Chanda.exe" : "backup/bin/Chanda.exe")), "old");
        }
        QVERIFY(payload.mkpath("data"));
        QVERIFY(put(payload.filePath("data/settings.ini"), "unexpected"));
        const auto rejected = Updates::install(payload, package, QDir(root.filePath("bad")), [] { return true; });
        QVERIFY(rejected.contains("data/settings.ini"));
        QVERIFY(!package.exists("data/settings.ini"));
        QVERIFY(QFile::remove(payload.filePath("data/settings.ini")));
        QVERIFY(QFile::remove(payload.filePath("Qt6Core.dll")));
        QVERIFY(Updates::install(payload, package, QDir(root.filePath("bad")), [] { return true; }).contains("Qt6Core.dll"));
    }

    void portableUpdateArchive() {
        const auto path = qEnvironmentVariable("CHANDA_CHECK_UPDATE_ARCHIVE");
        if (path.isEmpty()) QSKIP("Run with a packaged Windows update");
        QTemporaryDir stage;
        QVERIFY(stage.isValid());
        QFile archive(path);
        QVERIFY(archive.open(QIODevice::ReadOnly));
        Updates::Release release;
        release.size = archive.size();
        QCryptographicHash sha(QCryptographicHash::Sha256);
        QVERIFY(sha.addData(&archive));
        release.sha256 = sha.result();
        archive.close();
        QCOMPARE(Updates::prepare(path, QDir(stage.path()), release), QString());
    }

    void updatePage() {
        Window window(tmp.path());
        window.findChild<QToolButton *>("settingsButton")->click();
        auto *pages = window.findChild<QTabWidget *>("settingsTabs");
        QVERIFY(pages);
        auto *updates = pages->findChild<QWidget *>("updatesPage");
        QVERIFY(updates);
        QCOMPARE(pages->tabText(pages->indexOf(updates)), "Обновления");
        pages->setCurrentWidget(updates);
        auto *check = updates->findChild<QPushButton *>("checkUpdates");
        QVERIFY(check && check->isEnabled());
        QCOMPARE(check->text(), "Проверить обновления");
        window.findChild<QDialog *>("appSettings")->reject();
    }

    void liveUpdateDownload() {
        if (!qEnvironmentVariableIsSet("CHANDA_CHECK_UPDATES") || Updates::architecture().isEmpty())
            QSKIP("Optional check against public GitHub releases");
        const auto current = qApp->applicationVersion();
        auto restoreVersion = qScopeGuard([&] { qApp->setApplicationVersion(current); });
        qApp->setApplicationVersion("1.0.0");
        QDialog settings;
        auto *page = Updates::page(&settings, &settings);
        auto *check = page->findChild<QPushButton *>("checkUpdates");
        auto *status = page->findChild<QLabel *>("updateStatus");
        check->click();
        QTRY_VERIFY_WITH_TIMEOUT(check->text() != "Отменить", 45000);
        QVERIFY2(check->text().startsWith("Скачать"), qPrintable(status->text()));
        check->click();
        QTRY_VERIFY_WITH_TIMEOUT(check->isEnabled() && check->text() != "Отменить", 180000);
        QVERIFY2(check->text() == "Установить и перезапустить", qPrintable(status->text()));
    }

    void zip() {
        mz_zip_archive writer{};
        QVERIFY(mz_zip_writer_init_heap(&writer, 0, 0));
        QVERIFY(mz_zip_writer_add_mem(&writer, "inside/file.txt", "hello", 5, MZ_DEFAULT_COMPRESSION));
        QVERIFY(mz_zip_writer_add_mem(&writer, "../escape.txt", "bad", 3, 0));
        void *bytes = nullptr;
        size_t length = 0;
        QVERIFY(mz_zip_writer_finalize_heap_archive(&writer, &bytes, &length));
        mz_zip_writer_end(&writer);
        Files::Location archive{tmp.filePath("архив.zip"), {}, true};
        QVERIFY(put(archive.path, QByteArray(static_cast<const char *>(bytes), length)));
        mz_free(bytes);
        auto token = std::make_shared<std::atomic_bool>(false);
        auto list = Files::list(archive, {}, false, false, token);
        QCOMPARE(list.entries.size(), 1);
        QVERIFY(list.entries.first().directory);
        archive.archiveFolder = list.entries.first().path;
        list = Files::list(archive, {}, false, false, token);
        QCOMPARE(list.entries.size(), 1);
        QCOMPARE(Files::preview(archive, list.entries.first()).text, QString("hello"));
        const auto out = tmp.filePath("извлечён.txt");
        QCOMPARE(Files::extract(archive, list.entries.first(), out), QString{});
        QCOMPARE(get(out), QByteArray("hello"));
        QVERIFY(!Files::extract(archive, list.entries.first(), archive.path).isEmpty());
        const auto unsafe = tmp.filePath("unsafe");
        QVERIFY(!Files::unpackZip(archive.path, unsafe).isEmpty());
        QVERIFY(!QFileInfo::exists(unsafe));
        QVERIFY(!QFileInfo::exists(tmp.filePath("escape.txt")));
    }

    void zipRoundTrip() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QDir root(tmp.path());
        QVERIFY(root.mkpath("Отчёты/пустая"));
        QVERIFY(root.mkpath("Отчёты/вложенные"));
        const auto small = root.filePath("задача.txt");
        const auto large = root.filePath("Отчёты/вложенные/данные.bin");
        const auto empty = root.filePath("Отчёты/пустой.txt");
        QByteArray payload(512 * 1024, Qt::Uninitialized);
        for (int i = 0; i < payload.size(); ++i)
            payload[i] = char((i * 13 + i / 256) % 256);
        QVERIFY(put(small, "OK"));
        QVERIFY(put(large, payload));
        QVERIFY(put(empty, {}));
        const auto zip = root.filePath("Данные.zip");
        QCOMPARE(Files::createZip({small, root.filePath("Отчёты"), large}, zip), QString());
        QCOMPARE(Files::archiveMember(zip, "задача.txt", 1024), QByteArray("OK"));
        QCOMPARE(Files::archiveMember(zip, "Отчёты/вложенные/данные.bin", payload.size()), payload);
        const auto out = root.filePath("Результат");
        QCOMPARE(Files::unpackZip(zip, out), QString());
        QVERIFY(QFileInfo(out + "/Отчёты/пустая").isDir());
        QVERIFY(QFileInfo(out + "/Отчёты/пустой.txt").isFile());
        QCOMPARE(get(out + "/задача.txt"), QByteArray("OK"));
        QCOMPARE(get(out + "/Отчёты/вложенные/данные.bin"), payload);
        QCOMPARE(get(large), payload);
        QVERIFY(!Files::createZip({small}, zip).isEmpty());
        QVERIFY(!Files::unpackZip(zip, out).isEmpty());
        QCOMPARE(get(out + "/Отчёты/вложенные/данные.bin"), payload);
        const auto broken = root.filePath("broken.zip");
        QVERIFY(!Files::createZip({small, root.filePath("missing")}, broken).isEmpty());
        QVERIFY(!QFileInfo::exists(broken));
        QVERIFY(put(broken, "not a zip"));
        QVERIFY(!Files::unpackZip(broken, root.filePath("broken")).isEmpty());
        QVERIFY(!root.exists("broken"));
        QVERIFY(root.entryList({".chanda-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
    }

    void zipContextMenu() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QVERIFY(put(tmp.filePath("один.txt"), "first"));
        QVERIFY(put(tmp.filePath("два.txt"), "second"));
        Window window(tmp.path());
        window.show();
        auto *tabs = window.findChild<QTabWidget *>("mainTabs");
        auto *view = tabs->currentWidget()->findChild<QTableView *>("fileList");
        QVERIFY(view);
        QTRY_COMPARE(view->model()->rowCount(), 2);
        const auto first = view->model()->index(0, 0);
        view->selectAll();
        QCOMPARE(view->selectionModel()->selectedRows().size(), 2);
        QVERIFY(triggerContextAction(view, view->visualRect(first).center(), "Архивировать в ZIP…"));
        auto *dialog = view->window()->findChild<QInputDialog *>("createZipDialog");
        QVERIFY(dialog);
        QCOMPARE(dialog->textValue(), "Архив.zip");
        dialog->setTextValue("Сборка");
        dialog->accept();
        const auto zip = tmp.filePath("Сборка.zip");
        QTRY_VERIFY(QFileInfo::exists(zip));
        QTRY_COMPARE(view->model()->rowCount(), 3);
        QCOMPARE(Files::archiveMember(zip, "один.txt", 128), QByteArray("first"));
        QCOMPARE(Files::archiveMember(zip, "два.txt", 128), QByteArray("second"));
        const auto unpack = [&] {
            for (int i = 0; i < view->model()->rowCount(); ++i) {
                const auto idx = view->model()->index(i, 0);
                if (idx.data().toString() == "Сборка.zip") {
                    view->selectRow(i);
                    return triggerContextAction(view, view->visualRect(idx).center(), "Распаковать ZIP");
                }
            }
            return false;
        };
        QVERIFY(unpack());
        QTRY_COMPARE(get(tmp.filePath("Сборка/два.txt")), QByteArray("second"));
        QTRY_COMPARE(view->model()->rowCount(), 4);
        QVERIFY(put(tmp.filePath("Сборка/два.txt"), "keep"));
        QVERIFY(unpack());
        QTRY_COMPARE(get(tmp.filePath("Сборка (2)/два.txt")), QByteArray("second"));
        QCOMPARE(get(tmp.filePath("Сборка/два.txt")), QByteArray("keep"));
    }
    void recursiveFilterLimit() {
        mz_zip_archive writer{};
        QVERIFY(mz_zip_writer_init_heap(&writer, 0, 0));
        for (int i = 0; i != 5002; ++i) {
            const QByteArray name = QByteArray::number(i) + ".txt";
            QVERIFY(mz_zip_writer_add_mem(&writer, name.constData(), "x", 1, 0));
        }
        QVERIFY(mz_zip_writer_add_mem(&writer, "last.csv", "x", 1, 0));
        void *bytes = nullptr;
        size_t length = 0;
        QVERIFY(mz_zip_writer_finalize_heap_archive(&writer, &bytes, &length));
        mz_zip_writer_end(&writer);
        Files::Location archive{tmp.filePath("many.zip"), {}, true};
        QVERIFY(put(archive.path, QByteArray(static_cast<const char *>(bytes), length)));
        mz_free(bytes);
        auto token = std::make_shared<std::atomic_bool>(false);
        Files::Filter criteria;
        criteria.types = {"Таблицы"};
        auto result = Files::list(archive, {}, true, false, token, criteria);
        QCOMPARE(result.entries.size(), 1);
        QVERIFY(!result.limited);
        QCOMPARE(result.available.value("Документы"), 5002);
        QCOMPARE(result.entries.at(0).name, "last.csv");
    }
    void browserAndSession() {
        const auto path = tmp.filePath("исходная");
        Window first(path);
        first.show();
        auto *tabs = first.findChild<QTabWidget *>("mainTabs");
        QVERIFY(tabs);
        auto *browser = qobject_cast<Browser *>(tabs->currentWidget());
        QVERIFY(browser);
        auto *view = browser->findChild<QTableView *>("fileList");
        auto *search = browser->findChild<QLineEdit *>("search");
        QVERIFY(view && search);
        QTRY_COMPARE(view->model()->rowCount(), 2);
        search->setText("пример");
        QCOMPARE(view->model()->rowCount(), 1);
        view->selectRow(0);
        auto *preview = browser->findChild<QPlainTextEdit *>("previewText");
        QVERIFY(preview);
        QTRY_COMPARE(preview->toPlainText(), "second version");
        browser->go(tmp.filePath("архив.zip"));
        QTRY_COMPARE(view->model()->rowCount(), 1);
        QCOMPARE(view->model()->index(0, 0).data().toString(), "inside");
        view->setFocus();
        view->selectRow(0);
        QTest::keyClick(view, Qt::Key_Return);
        QTRY_COMPARE(view->model()->index(0, 0).data().toString(), "file.txt");
        QTest::keyClick(view, Qt::Key_T, Qt::ControlModifier);
        QTRY_COMPARE(tabs->count(), 2);
        first.close();
        Window second({});
        auto *restored = second.findChild<QTabWidget *>("mainTabs");
        QVERIFY(restored);
        QCOMPARE(restored->count(), 2);
        auto *reopened = restored->widget(0)->findChild<QTableView *>("fileList");
        QVERIFY(reopened);
        QTRY_COMPARE(reopened->model()->index(0, 0).data().toString(), "file.txt");
    }
    void textEditor() {
        QTemporaryDir folder(tmp.filePath("editor-XXXXXX"));
        QVERIFY(folder.isValid());
        const auto path = folder.filePath("notes.md");
        const auto invalid = folder.filePath("broken.txt");
        const QByteArray bom = QByteArray::fromHex("efbbbf");
        const auto original = bom + QString("Заголовок\r\nРаз\u00a0два\r\n").toUtf8();
        QVERIFY(put(path, original));
        QVERIFY(put(invalid, QByteArray("a\0b", 3)));
        QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "Listva", "Listva C++");
        prefs.remove("tabs");
        Window window(folder.path());
        window.show();
        auto *tabs = window.findChild<QTabWidget *>("mainTabs");
        QVERIFY(tabs);
        auto *browser = qobject_cast<Browser *>(tabs->currentWidget());
        QVERIFY(browser);
        auto *view = browser->findChild<QTableView *>("fileList");
        QTRY_COMPARE(view->model()->rowCount(), 2);
        const auto note = view->model()->index(1, 0);
        QCOMPARE(note.data().toString(), "notes.md");
        view->setFocus();
        view->selectRow(note.row());
        QTest::keyClick(view, Qt::Key_Return);
        QTRY_COMPARE(tabs->count(), 2);
        auto *edit = tabs->currentWidget()->findChild<QPlainTextEdit *>("editorText");
        QVERIFY(edit);
        QCOMPARE(edit->toPlainText(), "Заголовок\nРаз два\n");
        window.openTextFile(path);
        QCOMPARE(tabs->count(), 2);
        window.openTextFile(invalid);
        QCOMPARE(tabs->count(), 2);

        QTest::keyClick(edit, Qt::Key_F, Qt::ControlModifier);
        auto *find = tabs->currentWidget()->findChild<QLineEdit *>("editorFind");
        QVERIFY(find && find->isVisible());
        find->setText("Заголовок");
        QTest::keyClick(find, Qt::Key_Return);
        QCOMPARE(edit->textCursor().selectedText(), "Заголовок");
        QTest::keyClick(find, Qt::Key_Escape);
        QVERIFY(!find->isVisible());
        edit->moveCursor(QTextCursor::End);
        edit->insertPlainText("Третья строка\n");
        QVERIFY(tabs->tabText(tabs->currentIndex()).endsWith('*'));
        QTest::keyClick(edit, Qt::Key_S, Qt::ControlModifier);
        const auto saved = original + QString("Третья строка\r\n").toUtf8();
        QCOMPARE(get(path), saved);
        QVERIFY(!edit->document()->isModified());

        const auto answerPrompt = [](const QString &label, const auto &operation) {
            bool answered = false;
            QTimer timer;
            timer.setSingleShot(true);
            QObject::connect(&timer, &QTimer::timeout, &timer, [&] {
                auto *prompt = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                if (!prompt)
                    return;
                for (auto *button : prompt->buttons()) {
                    if (button->text() == label) {
                        answered = true;
                        button->click();
                        return;
                    }
                }
                prompt->reject();
            });
            timer.start();
            operation();
            return answered;
        };
        auto *save = tabs->currentWidget()->findChild<QAction *>("editorSave");
        QVERIFY(save);
        edit->insertPlainText("Ещё");
        QVERIFY(put(path, "external change"));
        const auto saveFile = [save] { save->trigger(); };
        QVERIFY(answerPrompt("Отмена", saveFile));
        QCOMPARE(get(path), QByteArray("external change"));
        QVERIFY(edit->document()->isModified());
        QVERIFY(answerPrompt("Отмена", [tabs] { tabs->tabCloseRequested(tabs->currentIndex()); }));
        QCOMPARE(tabs->count(), 2);
        bool closed = false;
        const auto closeWindow = [&] { closed = window.close(); };
        QVERIFY(answerPrompt("Отмена", closeWindow));
        QVERIFY(!closed);
        QVERIFY(answerPrompt("Записать", saveFile));
        const auto replaced = saved + QString("Ещё").toUtf8();
        QCOMPARE(get(path), replaced);
        QVERIFY(!edit->document()->isModified());
        edit->insertPlainText("Черновик");
        QVERIFY(answerPrompt("Не сохранять", closeWindow));
        QVERIFY(closed);
        Window restored({});
        auto *restoredTabs = restored.findChild<QTabWidget *>("mainTabs");
        QCOMPARE(restoredTabs->count(), 2);
        auto *restoredEdit = restoredTabs->currentWidget()->findChild<QPlainTextEdit *>("editorText");
        QVERIFY(restoredEdit);
        QCOMPARE(restoredEdit->toPlainText(), "Заголовок\nРаз два\nТретья строка\nЕщё");
    }
    void returnFromEditorToNavigation() {
        QTemporaryDir folder(tmp.filePath("return-tab-XXXXXX"));
        QVERIFY(folder.isValid());
        const auto file = folder.filePath("opened.txt");
        QVERIFY(put(file, "sample"));
        QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "Listva", "Listva C++");
        const auto savedTabs = prefs.value("tabs");
        const auto savedActive = prefs.value("activeTab");
        const auto reset = qScopeGuard([&] {
            prefs.setValue("tabs", savedTabs);
            prefs.setValue("activeTab", savedActive);
        });
        prefs.remove("tabs");
        Window window(folder.path());
        window.show();
        auto *tabs = window.findChild<QTabWidget *>("mainTabs");
        auto *source = qobject_cast<Browser *>(tabs->currentWidget());
        auto *plus = qobject_cast<QToolButton *>(tabs->cornerWidget(Qt::TopRightCorner));
        QVERIFY(source && plus);
        plus->click();
        auto *other = qobject_cast<Browser *>(tabs->currentWidget());
        QVERIFY(other && other != source);
        QCOMPARE(other->folder(), source->folder());

        tabs->setCurrentWidget(source);
        auto *list = source->findChild<QTableView *>("fileList");
        QVERIFY(list);
        QTRY_COMPARE(list->model()->rowCount(), 1);
        list->selectRow(0);
        list->setFocus();
        QTest::keyClick(list, Qt::Key_Return);
        auto *editor = qobject_cast<TextEditor *>(tabs->currentWidget());
        QVERIFY(editor);
        auto *text = editor->findChild<QPlainTextEdit *>("editorText");
        QVERIFY(text);
        QTest::keyClick(text, Qt::Key_W, Qt::ControlModifier);
        QCOMPARE(tabs->currentWidget(), source);
        QCOMPARE(list->selectionModel()->selectedRows().size(), 1);

        window.openTextFile(file);
        editor = qobject_cast<TextEditor *>(tabs->currentWidget());
        QVERIFY(editor);
        tabs->tabBar()->moveTab(tabs->indexOf(other), 0);
        tabs->setCurrentWidget(other);
        window.openTextFile(file);
        QCOMPARE(tabs->count(), 3);
        QCOMPARE(tabs->currentWidget(), editor);
        tabs->tabCloseRequested(tabs->indexOf(editor));
        QCOMPARE(tabs->currentWidget(), other);

        tabs->setCurrentWidget(source);
        window.openTextFile(file);
        editor = qobject_cast<TextEditor *>(tabs->currentWidget());
        QVERIFY(editor);
        tabs->setCurrentWidget(other);
        tabs->tabCloseRequested(tabs->indexOf(editor));
        QCOMPARE(tabs->currentWidget(), other);

        tabs->setCurrentWidget(source);
        window.openTextFile(file);
        QVERIFY(qobject_cast<TextEditor *>(tabs->currentWidget()));
        tabs->tabBar()->moveTab(tabs->indexOf(source), tabs->count() - 1);
        QVERIFY(window.close());
        Window restored({});
        auto *restoredTabs = restored.findChild<QTabWidget *>("mainTabs");
        QCOMPARE(restoredTabs->count(), 3);
        auto *restoredSource = qobject_cast<Browser *>(restoredTabs->widget(2));
        auto *restoredOther = qobject_cast<Browser *>(restoredTabs->widget(0));
        QVERIFY(restoredSource && restoredOther);
        QVERIFY(qobject_cast<TextEditor *>(restoredTabs->currentWidget()));
        restoredTabs->tabBar()->moveTab(restoredTabs->indexOf(restoredSource), 0);
        restoredTabs->tabCloseRequested(restoredTabs->currentIndex());
        QCOMPARE(restoredTabs->currentWidget(), restoredSource);
        restored.openTextFile(file);
        restoredTabs->tabCloseRequested(restoredTabs->indexOf(restoredSource));
        restoredTabs->tabCloseRequested(restoredTabs->currentIndex());
        QCOMPARE(restoredTabs->currentWidget(), restoredOther);
    }

    void editorSyntaxAndFolds() {
        const auto colorAt = [](QPlainTextEdit *edit, int row, int column) {
            const auto block = edit->document()->findBlockByNumber(row);
            for (const auto &range : block.layout()->formats())
                if (column >= range.start && column < range.start + range.length)
                    return range.format.foreground().color();
            return QColor{};
        };
        const auto cppFile = tmp.filePath("includes.cpp");
        QVERIFY(put(cppFile, "#include <QComboBox>\n  # include \"portable.hpp\" // comment\n#ifdef Q_OS_WIN\n"));
        TextEditor cpp(cppFile);
        QCOMPARE(cpp.load(), QString{});
        auto *cppSource = cpp.findChild<QPlainTextEdit *>("editorText");
        QVERIFY(cppSource);
        QVERIFY(colorAt(cppSource, 0, 0).isValid());
        QVERIFY(colorAt(cppSource, 0, 11).isValid());
        QVERIFY(colorAt(cppSource, 0, 0) != colorAt(cppSource, 0, 11));
        QCOMPARE(colorAt(cppSource, 0, 11), colorAt(cppSource, 1, 16));
        QCOMPARE(colorAt(cppSource, 0, 0), colorAt(cppSource, 2, 0));
        QVERIFY(!cpp.modified());
        const auto pythonFile = tmp.filePath("sample.py");
        QVERIFY(put(pythonFile, "def sample():\n    \"\"\"a string\n    return 17\n    \"\"\"\n    return 17 # true\n"));
        TextEditor python(pythonFile);
        QCOMPARE(python.load(), QString{});
        auto *source = python.findChild<QPlainTextEdit *>("editorText");
        QVERIFY(source);
        QVERIFY(colorAt(source, 0, 0).isValid());
        QVERIFY(colorAt(source, 0, 0) != colorAt(source, 0, 4));
        QCOMPARE(colorAt(source, 1, 7), colorAt(source, 2, 4));
        QVERIFY(colorAt(source, 2, 4) != colorAt(source, 4, 4));
        QVERIFY(colorAt(source, 4, 11) != colorAt(source, 4, 14));
        QVERIFY(!python.modified());

        const auto jsonFile = tmp.filePath("sample.jsonc");
        const QByteArray json("{\n  \"items\": [\n    \"a bracket: ]\",\n    /* } */\n    \"needle\"\n  ]\n}\n");
        QVERIFY(put(jsonFile, json));
        QVERIFY(Files::opensAsText(jsonFile));
        TextEditor editor(jsonFile);
        QCOMPARE(editor.load(), QString{});
        editor.resize(590, 420);
        editor.show();
        auto *edit = editor.findChild<QPlainTextEdit *>("editorText");
        auto *margin = editor.findChild<QWidget *>("editorFoldMargin");
        QVERIFY(edit && margin && margin->isVisible());
        const auto visible = [edit](int row) { return edit->document()->findBlockByNumber(row).isVisible(); };
        const auto toggle = [edit, margin](int row) {
            const QTextCursor cursor(edit->document()->findBlockByNumber(row));
            const auto y = edit->cursorRect(cursor).center().y();
            QTest::mouseClick(margin, Qt::LeftButton, Qt::NoModifier, QPoint(10, y));
        };
        QVERIFY(colorAt(edit, 1, 3) != colorAt(edit, 2, 5));
        toggle(1);
        QVERIFY(!visible(2) && !visible(4) && visible(5));
        toggle(0);
        QVERIFY(!visible(1) && visible(6));
        toggle(0);
        QVERIFY(visible(1) && !visible(4));
        QCOMPARE(edit->toPlainText().toUtf8(), json);
        QVERIFY(!editor.modified());

        QTextCursor start(edit->document());
        start.insertText("\n");
        QTRY_VERIFY(!visible(5) && visible(6));
        QTest::keyClick(edit, Qt::Key_F, Qt::ControlModifier);
        auto *query = editor.findChild<QLineEdit *>("editorFind");
        QVERIFY(query);
        query->setText("needle");
        QTest::keyClick(query, Qt::Key_Return);
        QVERIFY(visible(5));
        QCOMPARE(edit->textCursor().selectedText(), "needle");
        editor.findChild<QAction *>("editorSave")->trigger();
        QCOMPARE(get(jsonFile), QByteArray("\n") + json);

        const auto xmlFile = tmp.filePath("markup.xml");
        const QByteArray xml("<?xml version=\"1.0\"?>\n<!DOCTYPE root [<!ELEMENT root ANY>]>\n"
            "<root attr='>'>\n  <!-- <wrong> -->\n  <ns:child xmlns:ns=\"urn:test\">\n"
            "    <![CDATA[</root>]]>\n    <simple/>\n  </ns:child>\n</root>\n");
        QVERIFY(put(xmlFile, xml));
        TextEditor markup(xmlFile);
        QCOMPARE(markup.load(), QString{});
        auto *markupEdit = markup.findChild<QPlainTextEdit *>("editorText");
        auto *fold = markup.findChild<QAction *>("editorFoldAll");
        auto *unfold = markup.findChild<QAction *>("editorUnfoldAll");
        QVERIFY(markupEdit && fold && unfold);
        QVERIFY(colorAt(markupEdit, 2, 1).isValid());
        QVERIFY(colorAt(markupEdit, 2, 1) != colorAt(markupEdit, 2, 12));
        fold->trigger();
        QVERIFY(!markupEdit->document()->findBlockByNumber(5).isVisible());
        QVERIFY(markupEdit->document()->findBlockByNumber(8).isVisible());
        unfold->trigger();
        QVERIFY(markupEdit->document()->findBlockByNumber(5).isVisible());
        QCOMPARE(markupEdit->toPlainText().toUtf8(), xml);
        QVERIFY(!markup.modified());
    }

    void previewAndCopyPathMenus() {
        QTemporaryDir folder(tmp.filePath("preview-copy-XXXXXX"));
        QVERIFY(folder.isValid());
        const auto path = folder.filePath("headers.cpp");
        const auto other = folder.filePath("plain.txt");
        QVERIFY(put(path, "#include <QComboBox>\n"));
        QVERIFY(put(other, "normal text"));
        Window window(folder.path());
        window.show();
        auto *tabs = window.findChild<QTabWidget *>("mainTabs");
        auto *view = tabs->currentWidget()->findChild<QTableView *>("fileList");
        auto *preview = tabs->currentWidget()->findChild<QPlainTextEdit *>("previewText");
        QVERIFY(view && preview);
        QTRY_COMPARE(view->model()->rowCount(), 2);
        int cppRow = 0;
        if (view->model()->index(0, 0).data().toString() != "headers.cpp")
            cppRow = 1;
        const auto index = view->model()->index(cppRow, 0);
        view->selectRow(cppRow);
        if (!preview->isVisible()) {
            view->setFocus();
            QTest::keyClick(view, Qt::Key_P, Qt::AltModifier);
        }
        QTRY_VERIFY(preview->document()->begin().text().startsWith("#include"));
        QTRY_VERIFY(!preview->document()->begin().layout()->formats().isEmpty());

        const auto position = view->visualRect(index).center();
        QVERIFY(triggerContextAction(view, position, "Копировать путь"));
        QCOMPARE(QApplication::clipboard()->text(), QDir::toNativeSeparators(path));
        view->selectionModel()->select(view->model()->index(1 - cppRow, 0),
                                       QItemSelectionModel::Select | QItemSelectionModel::Rows);
        QVERIFY(triggerContextAction(view, position, "Копировать пути"));
        auto copied = QApplication::clipboard()->text().split('\n');
        copied.sort();
        auto expected = QStringList{QDir::toNativeSeparators(path), QDir::toNativeSeparators(other)};
        expected.sort();
        QCOMPARE(copied, expected);

        QVERIFY(view->dragEnabled());
        std::unique_ptr<QMimeData> dragged(view->model()->mimeData(view->selectionModel()->selectedIndexes()));
        QVERIFY(dragged);
        QStringList draggedPaths;
        for (const auto &url : dragged->urls())
            draggedPaths.append(QDir::toNativeSeparators(url.toLocalFile()));
        draggedPaths.sort();
        QCOMPARE(draggedPaths, expected);
        QTemporaryDir destination;
        QVERIFY(destination.isValid());
        Browser receiver(&window, destination.path());
        auto *target = receiver.findChild<QTableView *>("fileList")->viewport();
        QDragEnterEvent enter(QPoint(2, 2), Qt::CopyAction, dragged.get(), Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(target, &enter);
        QVERIFY(enter.isAccepted());
        QDropEvent drop(QPointF(2, 2), Qt::CopyAction, dragged.get(), Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(target, &drop);
        QVERIFY(drop.isAccepted());
        QTRY_COMPARE(get(destination.filePath("headers.cpp")), get(path));
        QTRY_COMPARE(get(destination.filePath("plain.txt")), get(other));

        window.openTextFile(path);
        auto *edit = tabs->currentWidget()->findChild<QPlainTextEdit *>("editorText");
        QVERIFY(edit);
        QVERIFY(triggerContextAction(edit, QPoint(10, 10), "Копировать путь"));
        QCOMPARE(QApplication::clipboard()->text(), QDir::toNativeSeparators(QFileInfo(path).canonicalFilePath()));
    }

    void textEditorUnicode_data() {
        QTest::addColumn<QByteArray>("originalHex");
        QTest::addColumn<QByteArray>("extraHex");
        QTest::newRow("utf16le") << QByteArray("fffe16040d00") << QByteArray("1104");
        QTest::newRow("utf16be") << QByteArray("feff0416000d") << QByteArray("0411");
        QTest::newRow("utf32le") << QByteArray("fffe0000160400000d000000") << QByteArray("11040000");
        QTest::newRow("utf32be") << QByteArray("0000feff000004160000000d") << QByteArray("00000411");
    }
    void textEditorUnicode() {
        QFETCH(QByteArray, originalHex);
        QFETCH(QByteArray, extraHex);
        const auto path = tmp.filePath("unicode.txt");
        QVERIFY(put(path, QByteArray::fromHex(originalHex)));
        TextEditor editor(path);
        QCOMPARE(editor.load(), QString{});
        auto *edit = editor.findChild<QPlainTextEdit *>("editorText");
        QCOMPARE(edit->toPlainText(), "Ж\n");
        edit->moveCursor(QTextCursor::End);
        edit->insertPlainText("Б");
        editor.findChild<QAction *>("editorSave")->trigger();
        QCOMPARE(get(path), QByteArray::fromHex(originalHex + extraHex));
    }
    void themes() {
        QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "Listva", "Listva C++");
        prefs.remove("theme");
        prefs.remove("tabs");
        prefs.setValue("dark", false);
        QTemporaryDir folder(tmp.filePath("theme-syntax-XXXXXX"));
        QVERIFY(folder.isValid());
        const auto path = folder.filePath("theme.cpp");
        QVERIFY(put(path, "#include <QComboBox>\n"));
        Window window(folder.path());
        window.show();
        QCOMPARE(qApp->palette().color(QPalette::Window), QColor("#f4f6f1"));
        auto *tabs = window.findChild<QTabWidget *>("mainTabs");
        auto *view = tabs->currentWidget()->findChild<QTableView *>("fileList");
        auto *preview = tabs->currentWidget()->findChild<QPlainTextEdit *>("previewText");
        QVERIFY(view && preview);
        QTRY_COMPARE(view->model()->rowCount(), 1);
        view->selectRow(0);
        if (!preview->isVisible())
            QTest::keyClick(view, Qt::Key_P, Qt::AltModifier);
        QTRY_VERIFY(!preview->document()->begin().layout()->formats().isEmpty());
        window.openTextFile(path);
        auto *editor = qobject_cast<TextEditor *>(tabs->currentWidget());
        QVERIFY(editor);
        auto *source = editor->findChild<QPlainTextEdit *>("editorText");
        QVERIFY(source);
        const auto keyword = [](QPlainTextEdit *edit) {
            const auto formats = edit->document()->begin().layout()->formats();
            return formats.isEmpty() ? QColor{} : formats.front().format.foreground().color();
        };
        QCOMPARE(keyword(source), QColor("#6840a0"));
        QCOMPARE(keyword(preview), keyword(source));
        auto *button = window.findChild<QToolButton *>("settingsButton");
        QVERIFY(button);
        button->click();
        auto *dialog = window.findChild<QDialog *>("appSettings");
        QVERIFY(dialog && dialog->isVisible());
        auto *selector = dialog->findChild<QComboBox *>("appearanceTheme");
        QVERIFY(selector);
        QCOMPARE(selector->count(), 5);
        QCOMPARE(selector->currentData().toString(), "light");
        selector->setCurrentIndex(selector->findData("norton"));
        QCOMPARE(qApp->palette().color(QPalette::Base), QColor("#091c6a"));
        QCOMPARE(qApp->palette().color(QPalette::HighlightedText), QColor("#061a49"));
        QCOMPARE(qApp->font().styleHint(), QFont::Monospace);
        QCOMPARE(keyword(source), QColor("#81f1ff"));
        QCOMPARE(keyword(preview), keyword(source));
        selector->setCurrentIndex(selector->findData("dark"));
        QCOMPARE(qApp->palette().color(QPalette::Window), QColor("#171e1d"));
        QCOMPARE(keyword(source), QColor("#cba9ff"));
        QCOMPARE(keyword(preview), keyword(source));
        selector->setCurrentIndex(selector->findData("matrix"));
        QCOMPARE(qApp->palette().color(QPalette::Window), QColor("#030b07"));
        QCOMPARE(selector->currentText(), "Матрица");
        QCOMPARE(keyword(source), QColor("#5dff88"));
        QCOMPARE(keyword(preview), keyword(source));
        QVERIFY(!editor->modified());
        prefs.sync();
        QCOMPARE(prefs.value("theme").toString(), "matrix");

        const auto plainFile = view->model()->index(0, 0).data(Qt::DecorationRole).value<QIcon>().pixmap(20).toImage();
        selector->setCurrentIndex(selector->findData("aminka"));
        QCOMPARE(selector->currentText(), "Aminka");
        QCOMPARE(qApp->palette().color(QPalette::Base), QColor("#2c1e42"));
        QCOMPARE(qApp->palette().color(QPalette::Highlight), QColor("#7045a1"));
        QCOMPARE(keyword(source), QColor("#e6b2ff"));
        QCOMPARE(keyword(preview), keyword(source));
        QVERIFY(!editor->modified());
        const auto themedFile = view->model()->index(0, 0).data(Qt::DecorationRole).value<QIcon>().pixmap(20).toImage();
        QVERIFY(!themedFile.isNull() && themedFile != plainFile);
        QVERIFY(!QIcon(":/aminka/ink.svg").pixmap(160).isNull());
        prefs.sync();
        QCOMPARE(prefs.value("theme").toString(), "aminka");
        dialog->close();
        window.close();

        Window reopened(tmp.path());
        QCOMPARE(qApp->palette().color(QPalette::Window), QColor("#20152f"));
        reopened.findChild<QToolButton *>("settingsButton")->click();
        auto *restored = reopened.findChild<QComboBox *>("appearanceTheme");
        QVERIFY(restored);
        QCOMPARE(restored->currentData().toString(), "aminka");
        restored->setCurrentIndex(restored->findData("matrix"));
        QCOMPARE(qApp->palette().color(QPalette::Window), QColor("#030b07"));
    }
    void performanceWidget() {
        QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "Listva", "Listva C++");
        prefs.remove("widgets");
        prefs.remove("navigationVisible");
        const auto cleanup = qScopeGuard([&] { prefs.remove("widgets"); prefs.remove("navigationVisible"); });
        Window window(tmp.path());
        window.resize(window.minimumSize());
        window.show();
        auto *widget = window.findChild<QWidget *>("performanceWidget");
        QVERIFY(widget && widget->isHidden());
        window.findChild<QToolButton *>("settingsButton")->click();
        auto *dialog = window.findChild<QDialog *>("appSettings");
        auto *enable = dialog->findChild<QCheckBox *>("enablePerformanceWidget");
        QVERIFY(enable && !enable->isChecked());
        enable->click();
        QVERIFY(widget->isVisible());
        auto *page = widget->findChild<QLabel *>("performancePage");
        auto *reading = widget->findChild<QLabel *>("performanceReading");
        auto *next = widget->findChild<QToolButton *>("performanceNext");
        auto *previous = widget->findChild<QToolButton *>("performancePrevious");
        auto *timer = widget->findChild<QTimer *>();
        QVERIFY(page && reading && next && previous && timer && timer->isActive());
        QCOMPARE(page->text(), "CPU");
#ifdef Q_OS_WIN
        QTRY_VERIFY(reading->text().startsWith("Загрузка "));
#endif
        previous->click();
        QCOMPARE(page->text(), "Диск");
        next->click();
        QCOMPARE(page->text(), "CPU");
        next->click();
        QCOMPARE(page->text(), "GPU");
        next->click();
        QCOMPARE(page->text(), "ОЗУ");
#ifdef Q_OS_WIN
        QVERIFY(reading->text().startsWith("Занято "));
#endif
        next->click();
        QCOMPARE(page->text(), "LAN");
        next->click();
        QCOMPARE(page->text(), "Wi-Fi");
        dialog->close();
        auto *navigation = window.findChild<QToolButton *>("navigationToggle");
        navigation->click();
        QVERIFY(!widget->isVisible() && !timer->isActive());
        navigation->click();
        QVERIFY(widget->isVisible() && timer->isActive());
        window.close();

        Window reopened(tmp.path());
        reopened.show();
        auto *restored = reopened.findChild<QWidget *>("performanceWidget");
        QVERIFY(restored && restored->isVisible());
        QCOMPARE(restored->findChild<QLabel *>("performancePage")->text(), "Wi-Fi");
        reopened.findChild<QToolButton *>("settingsButton")->click();
        auto *restoredOption = reopened.findChild<QCheckBox *>("enablePerformanceWidget");
        QVERIFY(restoredOption && restoredOption->isChecked());
        restoredOption->click();
        QVERIFY(restored->isHidden());
    }
    void navigationAndCommands() {
        QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "Listva", "Listva C++");
        prefs.remove("tabs");
        prefs.remove("navigationVisible");
        prefs.setValue("theme", "light");
        const QStringList commands{"Новый файл", "Новая папка", "Копировать", "Вырезать", "Вставить",
            "Командная строка", "Свойства", "Просмотр", "Переименовать", "Удалить", "Копировать путь",
            "Фильтры", "Кодекс"};
        prefs.setValue("toolbar", commands);
        Window window(tmp.path());
        window.show();
        auto *navigation = window.findChild<QWidget *>("navigation");
        auto *toggle = window.findChild<QToolButton *>("navigationToggle");
        auto *tabs = window.findChild<QTabWidget *>("mainTabs");
        QVERIFY(navigation && toggle && tabs);
        auto *toolbar = tabs->currentWidget()->findChild<QToolBar *>("fileActions");
        QVERIFY(toolbar);
        QCOMPARE(toolbar->toolButtonStyle(), Qt::ToolButtonIconOnly);
        QStringList labels;
        QAction *preview = nullptr;
        QAction *more = nullptr;
        for (auto *action : toolbar->actions()) {
            if (action->text().isEmpty())
                continue;
            QVERIFY(!action->icon().isNull());
            if (action->text() == "Кодекс") {
                const auto mark = QIcon(":/assets/codex.png").pixmap(toolbar->iconSize());
                QVERIFY(!mark.isNull());
                QCOMPARE(action->icon().pixmap(toolbar->iconSize()).toImage(), mark.toImage());
            }
            QCOMPARE(action->toolTip(), action->text());
            labels.append(action->text());
            if (action->text() == "Просмотр")
                preview = action;
            if (action->text() == "Ещё")
                more = action;
        }
        QCOMPARE(labels, commands + QStringList({"Ещё", "Настроить"}));
        QVERIFY(preview && more && more->menu());
        auto *previewButton = qobject_cast<QToolButton *>(toolbar->widgetForAction(preview));
        auto *moreButton = qobject_cast<QToolButton *>(toolbar->widgetForAction(more));
        QVERIFY(previewButton && moreButton);
        QCOMPARE(previewButton->toolButtonStyle(), Qt::ToolButtonIconOnly);
        QCOMPARE(previewButton->toolTip(), "Просмотр");
        QCOMPARE(moreButton->popupMode(), QToolButton::InstantPopup);
        auto *previewPane = tabs->currentWidget()->findChild<QWidget *>("fileSidebar");
        const bool showing = previewPane->isVisible();
        previewButton->click();
        QCOMPARE(previewPane->isVisible(), !showing);

        const auto light = preview->icon().pixmap(18).toImage();
        window.findChild<QToolButton *>("settingsButton")->click();
        auto *dialog = window.findChild<QDialog *>("appSettings");
        auto *selector = dialog->findChild<QComboBox *>("appearanceTheme");
        for (const auto *theme : {"dark", "norton", "matrix", "aminka"}) {
            selector->setCurrentIndex(selector->findData(theme));
            const auto colored = preview->icon().pixmap(18).toImage();
            QVERIFY(colored != light);
        }
        dialog->close();

        auto *splitter = qobject_cast<QSplitter *>(navigation->parentWidget());
        QVERIFY(splitter);
        splitter->setSizes({235, 900});
        const int sidebarWidth = navigation->width();
        const int tabsWidth = tabs->width();
        QVERIFY(navigation->isVisible());
        toggle->click();
        QVERIFY(navigation->isHidden());
        QVERIFY(toggle->isVisible());
        QTRY_VERIFY(tabs->width() > tabsWidth);
        QVERIFY(toggle->toolTip().startsWith("Показать"));
        QVERIFY(window.close());

        Window restored(tmp.path());
        restored.show();
        restored.activateWindow();
        auto *restoredNavigation = restored.findChild<QWidget *>("navigation");
        auto *restoredToggle = restored.findChild<QToolButton *>("navigationToggle");
        QVERIFY(restoredNavigation && restoredToggle);
        QVERIFY(restoredNavigation->isHidden());
        restoredToggle->setFocus();
        QTRY_VERIFY(restored.isActiveWindow());
        QTest::keyClick(restoredToggle, Qt::Key_B, Qt::ControlModifier);
        QTRY_VERIFY(restoredNavigation->isVisible());
        QCOMPARE(restoredNavigation->width(), sidebarWidth);
        QVERIFY(restoredToggle->toolTip().startsWith("Скрыть"));
        restored.close();
        prefs.remove("toolbar");
        prefs.remove("navigationVisible");
    }
    void aiFarmFromProjectAndCodex() {
        QTemporaryDir root;
        const QJsonObject msg{{"role", "Кодекс"}, {"text", "Проверить сборку"}};
        const QJsonArray history{QJsonObject{{"role", "Вы"}, {"text", "Собрать проект"}}, msg};
        const QJsonArray saved{QJsonObject{{"kind", "codex"}, {"folder", root.path()}, {"messages", history}}};
        QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "Listva", "Listva C++");
        const QStringList keys{"extensions/farm/enabled", "extensions/codex/enabled", "tabs", "activeTab"};
        QMap<QString, QVariant> previous;
        for (const auto &k : keys)
            previous.insert(k, prefs.value(k));
        const auto oldExe = qgetenv("LISTVA_CODEX_EXE");
        const auto cleanup = qScopeGuard([&] {
            for (const auto &k : keys) {
                if (previous[k].isValid()) prefs.setValue(k, previous[k]);
                else prefs.remove(k);
            }
            if (oldExe.isNull()) qunsetenv("LISTVA_CODEX_EXE");
            else qputenv("LISTVA_CODEX_EXE", oldExe);
        });
        qputenv("LISTVA_CODEX_EXE", QApplication::applicationFilePath().toUtf8());
        prefs.setValue(keys[0], true);
        prefs.setValue(keys[1], true);
        prefs.setValue("tabs", QJsonDocument(saved).toJson());
        prefs.setValue("activeTab", 0);
        Window window({});
        window.show();
        auto *tabs = window.findChild<QTabWidget *>("mainTabs");
        auto *chat = qobject_cast<Codex *>(tabs->currentWidget());
        QVERIFY(chat);
        auto *view = chat->findChild<QTextBrowser *>("codexTranscript");
        const auto selected = view->document()->find("Проверить сборку");
        view->setTextCursor(selected);
        QVERIFY(triggerContextAction(view, view->cursorRect(selected).center(), "Передать в ИИ-ферму…"));
        auto *farm = qobject_cast<AiFarm *>(tabs->currentWidget());
        QVERIFY(farm);
        QCOMPARE(QDir(farm->folder()), QDir(root.path()));
        QVERIFY(farm->state()["context"].toString().contains("Собрать проект"));
        farm->findChild<QPlainTextEdit *>("farmTask")->setPlainText("Продолжить проверку");
        farm->findChild<QPushButton *>("farmCodex")->click();
        auto *next = qobject_cast<Codex *>(tabs->currentWidget());
        QVERIFY(next && next != chat);
        const auto draft = next->state()["draft"].toString();
        QVERIFY(draft.contains("Проверить сборку") && draft.contains("Продолжить проверку"));
        QVERIFY(!next->isWorking());
    }

    void aiFarmCommitsOnlyReviewedNote() {
        QTemporaryDir tmpRepo;
        const QDir root(tmpRepo.path());
        const auto git = [&](QStringList args) {
            QProcess proc;
            proc.setWorkingDirectory(root.path());
            proc.start("git", args);
            if (!proc.waitForFinished(10000) || proc.exitCode() != 0)
                return QByteArray("failed");
            return proc.readAllStandardOutput().trimmed();
        };
        if (QStandardPaths::findExecutable("git").isEmpty())
            QSKIP("Git is required for the local commit test");
        QVERIFY(git({"init", "-q"}) != "failed");
        QCOMPARE(git({"config", "user.name", "Fixture"}), QByteArray{});
        QCOMPARE(git({"config", "user.email", "fixture@localhost"}), QByteArray{});
        QCOMPARE(git({"-c", "commit.gpgsign=false", "commit", "-q", "--allow-empty", "-m", "init"}), QByteArray{});
        QCOMPARE(git({"config", "commit.gpgsign", "false"}), QByteArray{});
        QVERIFY(put(root.filePath("staged.txt"), "Other work"));
        QCOMPARE(git({"add", "staged.txt"}), QByteArray{});
        auto farm = std::make_unique<AiFarm>(root.path(), QJsonObject{{"task", "Черновик"}});
        farm->show();
        auto *save = farm->findChild<QPushButton *>("farmSaveNote");
        QVERIFY(save);
        QTimer::singleShot(0, farm.get(), [&] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            dialog->findChild<QPlainTextEdit *>()->setPlainText("Общая задача");
            dialog->findChild<QCheckBox *>()->setChecked(true);
            dialog->accept();
        });
        save->click();
        farm.reset();
        QTRY_COMPARE(git({"log", "-1", "--format=%s"}), QByteArray("Save project task context"));
        QCOMPARE(git({"diff", "--cached", "--name-only"}), QByteArray("staged.txt"));
        auto path = QString::fromUtf8(git({"show", "--pretty=format:", "--name-only", "HEAD"}));
        QVERIFY(path.startsWith("context/") && path.endsWith(".md"));
        QCOMPARE(get(root.filePath(path)), QString("Общая задача\n").toUtf8());
    }

    void aiFarmHandoff() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QString error;
        const auto note = ProjectContext::save(QDir(root.path()), "Решение проекта", error);
        QVERIFY2(!note.isEmpty(), qPrintable(error));
        QCOMPARE(ProjectContext::read(QDir(root.path()), note, error).trimmed(), "Решение проекта");
        QVERIFY(QDir().mkpath(root.filePath("context/private")));
        QVERIFY(put(root.filePath("context/private/draft.md"), "private"));
        QVERIFY(ProjectContext::read(QDir(root.path()), root.filePath("context/private/draft.md"), error).isEmpty());
        QVERIFY(!error.isEmpty());

        class Transport final : public QNetworkAccessManager {
        public:
            QList<QJsonObject> calls;
            bool validRequests = true;
            QNetworkReply *createRequest(Operation op, const QNetworkRequest &req, QIODevice *out) override {
                const auto payload = QJsonDocument::fromJson(out->readAll()).object();
                calls.append(payload);
                validRequests &= op == PostOperation && req.url().scheme() == "https";
                QJsonObject answer;
                const auto host = req.url().host();
                const QString result = "Ответ " + host;
                if (host == "api.anthropic.com") {
                    validRequests &= req.hasRawHeader("x-api-key") && payload.contains("max_tokens");
                    answer["content"] = QJsonArray{QJsonObject{{"type", "text"}, {"text", result}}};
                } else if (host == "api.openai.com") {
                    validRequests &= req.hasRawHeader("Authorization") && payload.contains("input");
                    answer["output"] = QJsonArray{QJsonObject{{"type", "message"}, {"content", QJsonArray{
                        QJsonObject{{"type", "output_text"}, {"text", result}}}}}};
                } else {
                    validRequests &= req.hasRawHeader("Authorization") && payload.contains("messages");
                    answer["choices"] = QJsonArray{QJsonObject{{"message", QJsonObject{{"content", result}}}}};
                }
                const auto bytes = QJsonDocument(answer).toJson(QJsonDocument::Compact).toBase64();
                return QNetworkAccessManager::createRequest(GetOperation, QNetworkRequest(QUrl("data:application/json;base64," +
                                                            QString::fromLatin1(bytes))), nullptr);
            }
        } transport;
        QMap<QByteArray, QByteArray> previous;
        QJsonArray names;
        for (const auto &p : AiProvider::all()) {
            const auto variable = p.environment.toLatin1();
            previous.insert(variable, qgetenv(variable.constData()));
            qputenv(variable.constData(), "local-fixture");
            names.append(p.name);
        }
        const auto restore = qScopeGuard([&] {
            for (auto it = previous.cbegin(); it != previous.cend(); ++it) {
                if (it.value().isNull()) qunsetenv(it.key().constData());
                else qputenv(it.key().constData(), it.value());
            }
        });
        AiFarm farm(root.path(), {{"recipients", names}, {"context", "Решение проекта"}, {"task", "Проверить сборку"}}, nullptr, &transport);
        auto *send = farm.findChild<QPushButton *>("farmSend");
        send->click();
        QVERIFY(farm.busy());
        QTRY_COMPARE(farm.state()["results"].toArray().size(), 5);
        QVERIFY(!farm.busy() && transport.validRequests);
        QCOMPARE(transport.calls.size(), 5);
        auto *handoff = farm.findChild<QPushButton *>("farmHandoff");
        QVERIFY(handoff->isEnabled());
        handoff->click();
        const auto packet = farm.state()["context"].toString();
        QVERIFY(packet.contains("Ответ") && packet.contains("Решение проекта") && packet.contains("Проверить сборку"));
        for (auto *check : farm.findChildren<QCheckBox *>())
            check->setChecked(check->text() == "Claude");
        farm.findChild<QPlainTextEdit *>("farmTask")->setPlainText("Проверь результат");
        send->click();
        QTRY_COMPARE(transport.calls.size(), 6);
        QTRY_VERIFY(!farm.busy());
        const auto handed = transport.calls.last()["messages"].toArray().at(0).toObject()["content"].toString();
        QVERIFY(handed.contains(packet) && handed.contains("Проверь результат"));
        AiFarm reopened(root.path(), farm.state());
        QCOMPARE(reopened.state(), farm.state());
        QVERIFY(!QJsonDocument(farm.state()).toJson().contains("local-fixture"));
    }

    void folderContext() {
        QTemporaryDir a, b;
        const QJsonArray history{QJsonObject{{"role", "Вы"}, {"text", "Проверка заметки"}}};
        Codex chat(a.path(), {{"messages", history}});
        chat.show();
        chat.findChild<QToolButton *>("codexContext")->click();
        auto *dialog = chat.findChild<ContextDialog *>();
        QVERIFY(dialog);
        auto *edit = dialog->findChild<QPlainTextEdit *>("contextText");
        QVERIFY(edit->toPlainText().contains("Проверка заметки"));
        edit->setPlainText("Выбранный текст");
        dialog->findChild<QPushButton *>("contextSave")->click();
        QCOMPARE(dialog->findChild<QListWidget *>("contextNotes")->count(), 1);
        QVERIFY(!QDir(a.path()).exists("context"));
        dialog->findChild<QPushButton *>("contextCopy")->click();
        QCOMPARE(QApplication::clipboard()->text(), "Выбранный текст");
        dialog->findChild<QPushButton *>("contextAttach")->click();
        QCOMPARE(chat.state()["pendingTextSource"].toObject()["text"].toString(), "Выбранный текст");
        QVERIFY(chat.threadId().isEmpty());
        ContextDialog second(b.path(), {}, true, nullptr);
        QCOMPARE(second.findChild<QListWidget *>("contextNotes")->count(), 0);
        ContextDialog again(a.path(), {}, true, nullptr);
        again.findChild<QListWidget *>("contextNotes")->setCurrentRow(0);
        QCOMPARE(again.findChild<QPlainTextEdit *>("contextText")->toPlainText(), "Выбранный текст");
        QTemporaryDir shared;
        auto *local = again.findChild<QCheckBox *>("contextLocal");
        QVERIFY(local && local->isChecked());
        local->click();
        QVERIFY(!again.findChild<QPushButton *>("contextSave")->isEnabled());
        QVERIFY(!QDir(shared.path()).exists("context"));
        again.selectStorage(shared.path());
        QCOMPARE(again.findChild<QListWidget *>("contextNotes")->count(), 0);
        again.findChild<QPlainTextEdit *>("contextText")->setPlainText("Общая заметка");
        again.findChild<QPushButton *>("contextSave")->click();
        QCOMPARE(QDir(shared.filePath("context")).entryList({"*.md"}, QDir::Files).size(), 1);
        ContextDialog synced(a.path(), {}, true, nullptr);
        synced.findChild<QListWidget *>("contextNotes")->setCurrentRow(0);
        QCOMPARE(synced.findChild<QPlainTextEdit *>("contextText")->toPlainText(), "Общая заметка");
        auto *localMode = synced.findChild<QCheckBox *>("contextLocal");
        QVERIFY(!localMode->isChecked());
        localMode->click();
        synced.findChild<QListWidget *>("contextNotes")->setCurrentRow(0);
        QCOMPARE(synced.findChild<QPlainTextEdit *>("contextText")->toPlainText(), "Выбранный текст");
        localMode->click();
        synced.findChild<QListWidget *>("contextNotes")->setCurrentRow(0);
        QCOMPARE(synced.findChild<QPlainTextEdit *>("contextText")->toPlainText(), "Общая заметка");
    }

    void mailCredentials() {
        QTemporaryDir profile;
        QVERIFY(profile.isValid());
        const auto key = MailCredentials::target(profile.path(),"test","localhost",993,"localhost",587);
        QVERIFY(key != MailCredentials::target(profile.path(),"test","localhost",993,"other",587));
        QVERIFY(key != MailCredentials::target(profile.path(),"other","localhost",993,"localhost",587));
#ifdef Q_OS_WIN
        QVERIFY(MailCredentials::load(key).isEmpty());
        QVERIFY(MailCredentials::save(key,"test","Пример + test"));
        const auto cleanup = qScopeGuard([&] { MailCredentials::forget(key); });
        QCOMPARE(MailCredentials::load(key),"Пример + test");
        QVERIFY(MailCredentials::forget(key));
        QVERIFY(MailCredentials::load(key).isEmpty());
#endif
    }

    void mailCyrillic() {
        for (const auto &pair : QList<QPair<QByteArray,QByteArray>>{
                 {"windows-1251","cff0e8e2e5f2"}, {"KOI8-R","f0d2c9d7c5d4"},
                 {"koi8_u","f0d2c9d7c5d4"}, {"CP866","8fe0a8a2a5e2"},
                 {"iso-8859-5","bfe0d8d2d5e2"}}) {
            const auto body = QByteArray::fromHex(pair.second).toBase64();
            const auto word = "=?" + pair.first + "?B?" + body + "?=";
            const auto letter = MailMessage::parse("Subject: " + word + "\r\nFrom: " + word +
                " <test@example.org>\r\nTo: " + word + "\r\nContent-Type: text/plain; charset=\"" +
                pair.first + "\"\r\nContent-Transfer-Encoding: base64\r\n\r\n" + body);
            QCOMPARE(letter.subject, "Привет");
            QCOMPARE(letter.sender, "Привет <test@example.org>");
            QCOMPARE(letter.to, "Привет");
            QCOMPARE(letter.body, "Привет");
        }
        auto raw = QByteArray::fromHex("cff0e8e2e5f2");
        QCOMPARE(MailMessage::parse("Subject: "+raw+"\n\n"+raw).subject,"Привет");
        QCOMPARE(MailMessage::parse("Subject: x\n\n"+raw).body,"Привет");
        QCOMPARE(MailMessage::parse("Subject: Тест\n\nПривет").body,"Привет");
    }

    void mailDecoding() {
        const auto mixed = QByteArray("From: =?windows-1251?Q?=C8=E2=E0=ED?= <ivan@example.test>\r\n"
            "Subject: =?UTF-8?B?0KLQtdC80LA=?=\r\n =?UTF-8?Q?_1?=\r\n"
            "Content-Type: multipart/mixed; boundary=\"part\"\r\n\r\n"
            "--part\r\nContent-Type: text/plain\r\nContent-Disposition: attachment\r\n\r\nsecret\r\n"
            "--part\r\nContent-Type: multipart/alternative; boundary=alt\r\n\r\n"
            "--alt\r\nContent-Type: text/html\r\n\r\n<b>html</b>\r\n"
            "--alt\r\nContent-Type: text/plain; charset=UTF-8\r\nContent-Transfer-Encoding: quoted-printable\r\n"
            "\r\nHello=20=\r\nmail=21\r\n--alt--\r\n--part--\r\n");
        const auto letter = MailMessage::parse(mixed);
        QCOMPARE(letter.sender, "Иван <ivan@example.test>");
        QCOMPARE(letter.subject, "Тема 1");
        QCOMPARE(letter.body, "Hello mail!");
        QCOMPARE(letter.attachments.size(), 1);
        QCOMPARE(letter.attachments.first().bytes, "secret");
        QVERIFY(!QJsonDocument(letter.json()).toJson().contains("secret"));
        QCOMPARE(letter.id(), MailMessage::fromJson(letter.json()).id());
        QCOMPARE(MailMessage::parse("Content-Type: text/html\n\n<p>Hi <b>Qt</b></p>").body, "Hi Qt");
        QCOMPARE(MailMessage::parse("Content-Transfer-Encoding: base64\n\nSGVsbG8=").body, "Hello");
        QVERIFY(MailMessage::parse("Content-Type: application/octet-stream\n\nabc").body.isEmpty());
        ImapClient client(nullptr);
        QSignalSpy failure(&client, &ImapClient::error);
        client.open("example.test", 993, "user\r\nother", "x");
        QCOMPARE(failure.size(), 1);
        QVERIFY(!client.ready());
    }

    void mailAttachments() {
        const auto letter = MailMessage::parse(
            "Content-Type: multipart/mixed; boundary=a\r\n\r\n"
            "--a\r\nContent-Disposition: attachment; filename*0*=utf-8''..%2F%D0%A2;\r\n"
            " filename*1*=%D0%97.pdf\r\nContent-Transfer-Encoding: base64\r\n\r\nAA0K/w==\r\n"
            "--a\r\nContent-Type: application/octet-stream; name=\"../test.bin\"\r\n\r\n x\r\ny \r\n--a--");
        QCOMPARE(letter.attachments.size(), 2);
        QCOMPARE(letter.attachments[0].name, "ТЗ.pdf");
        QCOMPARE(letter.attachments[0].bytes, QByteArray::fromHex("000d0aff"));
        QCOMPARE(letter.attachments[1].name, "test.bin");
        QCOMPARE(letter.attachments[1].bytes, " x\r\ny ");
        QVERIFY(!letter.body.isEmpty());
        QCOMPARE(letter.id(), MailMessage::fromJson(letter.json()).id());
    }

    void mailOutgoing() {
        QCOMPARE(ImapClient::decodeFolder("INBOX/&BB8EQAQ4BDIENQRC-"),"INBOX/Привет");
        const auto source=MailMessage::parse("Subject: Re: Fwd: Meeting\nFrom: Mark <mark@example.org>\n"
            "To: team@example.org\nReply-To: reply@example.org\nMessage-ID: <test@example.org>\n\noriginal");
        QCOMPARE(source.topic(),"meeting");
        QCOMPARE(Compose::addresses("\"someone@example.org\" <real@example.org>, other@example.org"),
                 QStringList({"real@example.org","other@example.org"}));
        OutgoingMail out;
        out.from="me@example.org";
        out.to="one@example.org; two@example.org";
        out.cc="one@example.org, other@example.org";
        out.subject="Встреча в пятницу";
        out.body="Готовый ответ.";
        out.parentId=source.messageId;
        QCOMPARE(out.prepare(),QString());
        QCOMPARE(out.recipients.size(),3);
        QVERIFY(out.bytes.contains("In-Reply-To: <test@example.org>"));
        QCOMPARE(MailMessage::parse(out.bytes).body,out.body);
        QCOMPARE(MailMessage::parse(out.bytes).subject,out.subject);
        out.subject="Bad\r\nBcc: other@example.org";
        QVERIFY(!out.prepare().isEmpty());
        QVERIFY(out.bytes.isEmpty());
        bool clean=false;
        QTimer::singleShot(0,qApp,[&] {
            auto *d=qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!d) return;
            clean=d->findChild<QPlainTextEdit*>("outgoingBody")->toPlainText()=="Готовый ответ." &&
                  d->findChild<QLineEdit*>("outgoingTo")->text()=="reply@example.org";
            d->reject();
        });
        Compose::open(nullptr,{},Compose::Reply,source,"Готовый ответ.",[](const QByteArray&){QFAIL("unexpected send");});
        QVERIFY(clean);
    }

    void mailOutgoingAttachments() {
        OutgoingMail out;
        out.from="sender@example.org";
        out.to="other@example.org";
        out.subject="Файлы";
        out.body="Проверьте документы";
        out.attachments={{"Отчёт 1 + %.bin",QByteArray::fromHex("000d0aff"),1},{"empty.txt",{},2}};
        QCOMPARE(out.prepare(),QString());
        auto read = MailMessage::parse(out.bytes);
        QCOMPARE(read.body,out.body);
        QCOMPARE(read.attachments.size(),2);
        QCOMPARE(read.attachments.first().name,out.attachments.first().name);
        QCOMPARE(read.attachments.first().bytes,out.attachments.first().bytes);
        QVERIFY(read.attachments.last().bytes.isEmpty());
        out.body.clear();
        QCOMPARE(out.prepare(),QString());
        out.attachments.first().name="bad\r\nBcc: other@example.org";
        QVERIFY(!out.prepare().isEmpty());
        QVERIFY(out.bytes.isEmpty());
        out.attachments={{"large.zip",QByteArray(8*1024*1024,'x'),1}};
        QVERIFY(!out.prepare().isEmpty());
        QVERIFY(out.bytes.isEmpty());

        bool checked = false;
        QTimer::singleShot(0,qApp,[&] {
            auto *editor = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!editor) return;
            auto *files = editor->findChild<QListWidget*>("outgoingFiles");
            auto *original = editor->findChild<QPushButton*>("attachOriginal");
            auto *remove = editor->findChild<QPushButton*>("removeAttachment");
            auto *help = editor->findChild<QToolButton*>("mailComposeHelp");
            auto *status = editor->findChild<QLabel*>("mailComposeStatus");
            if (files && original && remove && files->count()==0 && help && status) {
                checked = help->isVisible() && help->text()=="?" && status->isHidden() &&
                          help->toolTip().contains("Перетащите контакт") && help->toolTip().contains("10 МиБ");
                help->click();
                checked &= QToolTip::text()==help->toolTip();
                QToolTip::hideText();
                original->click();
                original->click();
                remove->click();
                checked &= files->count()==1 && files->item(0)->text().contains("Отчёт") &&
                           status->isVisible() && status->text().contains("Прикреплено файлов: 1");
                remove->click();
                checked &= files->count()==0 && status->isHidden() && help->isVisible();
            }
            editor->reject();
        });
        Compose::open(nullptr,{},Compose::Forward,read,"",[](const QByteArray&){QFAIL("unexpected send");});
        QVERIFY(checked);
    }

    void openProjectApi() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        bool created=false,edited=false,commented=false,searched=false;
        const QByteArray item=R"({"id":8,"subject":"Example","lockVersion":2,"description":{"raw":"Details"},"_links":{"status":{"title":"Active"}}})";
        connect(&server,&QTcpServer::newConnection,this,[&] {
            auto *socket=server.nextPendingConnection();
            connect(socket,&QTcpSocket::readyRead,socket,[&,socket] {
                auto wire=socket->peek(socket->bytesAvailable());
                auto header=wire.indexOf("\r\n\r\n");
                if (header<0) return;
                int length=0;
                for (auto line:wire.left(header).split('\n'))
                    if (line.toLower().startsWith("content-length:")) length=line.mid(15).trimmed().toInt();
                if (wire.size()<header+4+length) return;
                socket->readAll();
                QVERIFY(wire.contains("Basic "+QByteArray("apikey:fixture").toBase64()));
                auto body=QJsonDocument::fromJson(wire.mid(header+4)).object();
                const auto request=wire.left(wire.indexOf('\r'));
                QByteArray result=item;
                if (request.startsWith("GET /api/v3/projects?"))
                    result=R"({"total":1,"_embedded":{"elements":[{"id":2,"name":"Test"}]}})";
                else if (request.startsWith("GET /api/v3/work_packages?")) {
                    searched |= request.contains("filters=") && request.contains("Example");
                    result="{\"total\":1,\"_embedded\":{\"elements\":["+item+"]}}";
                } else if (request.startsWith("GET /api/v3/work_packages/8/activities"))
                    result=R"({"_embedded":{"elements":[{"comment":{"raw":"A note"}}]}})";
                else if (request.startsWith("POST /api/v3/projects/2/work_packages ")) {
                    created=body["subject"]=="Test title" && body["description"].toObject()["raw"]=="Selected text";
                    QVERIFY(!wire.contains("thread-secret"));
                } else if (request.startsWith("PATCH /api/v3/work_packages/8 "))
                    edited=body["subject"]=="Updated" && body["lockVersion"].toInt()==2;
                else if (request.startsWith("POST /api/v3/work_packages/8/activities "))
                    commented=body["comment"].toObject()["raw"]=="My comment";
                else QVERIFY(request.startsWith("GET /api/v3/work_packages/8 "));
                socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Type: application/hal+json\r\nContent-Length: "+
                    QByteArray::number(result.size())+"\r\n\r\n"+result);
                socket->disconnectFromHost();
            });
        });
        OpenProjectTab tab;
        tab.show();
        auto button=[&](QString name){ return tab.findChild<QPushButton*>(name); };
        tab.findChild<QLineEdit*>("opServer")->setText("http://127.0.0.1:"+QString::number(server.serverPort()));
        tab.findChild<QLineEdit*>("opToken")->setText("fixture");
        QTimer::singleShot(0,&tab,[] {
            if (auto *box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))
                box->button(QMessageBox::Yes)->click();
        });
        button("opConnect")->click();
        auto *details=tab.findChild<QPlainTextEdit*>("opDetails");
        QTRY_VERIFY(details->toPlainText().contains("A note"));
        auto *query=tab.findChild<QLineEdit*>("opQuery");
        query->setText("Example");
        QTest::keyClick(query,Qt::Key_Return);
        QTRY_VERIFY(searched && button("opEdit")->isEnabled());
        tab.fromMail({{},"account","thread-secret","Selected text"});
        auto *editor=QApplication::activeModalWidget();
        QVERIFY(editor);
        editor->findChild<QComboBox*>("opTarget")->setCurrentIndex(0);
        editor->findChild<QLineEdit*>("opSubject")->setText("Test title");
        editor->findChild<QPushButton*>("opSubmit")->click();
        QTRY_VERIFY(created && button("opEdit")->isEnabled());
        QSignalSpy opened(&tab,&OpenProjectTab::openOrigin);
        button("opOrigin")->click();
        QCOMPARE(opened.count(),1);
        QCOMPARE(opened.first().last().toString(),"thread-secret");
        button("opEdit")->click();
        editor=QApplication::activeModalWidget();
        QVERIFY(editor);
        editor->findChild<QLineEdit*>("opSubject")->setText("Updated");
        editor->findChild<QPushButton*>("opSubmit")->click();
        QTRY_VERIFY(edited && button("opComment")->isEnabled());
        button("opComment")->click();
        editor=QApplication::activeModalWidget();
        QVERIFY(editor);
        editor->findChild<QPlainTextEdit*>("opText")->setPlainText("My comment");
        editor->findChild<QPushButton*>("opSubmit")->click();
        QTRY_VERIFY(commented && button("opEdit")->isEnabled());
        button("opConnect")->click();
        QVERIFY(details->toPlainText().isEmpty());
    }

    void mailGlobalChat() {
        QTemporaryDir root;
        auto capture=root.filePath("capture");
        qputenv("LISTVA_CODEX_EXE", QApplication::applicationFilePath().toUtf8());
        qputenv("CHANDA_TEST_CONTEXT_CAPTURE", capture.toUtf8());
        qputenv("CHANDA_TEST_MAIL","1");
        qputenv("CHANDA_TEST_MAILBOX","1");
        const auto cleanup = qScopeGuard([] {
            qunsetenv("LISTVA_CODEX_EXE");
            qunsetenv("CHANDA_TEST_CONTEXT_CAPTURE");
            qunsetenv("CHANDA_TEST_MAIL");
            qunsetenv("CHANDA_TEST_MAILBOX");
        });
        MailTab mail(nullptr);
        auto *button=mail.findChild<QPushButton*>("mailboxChat");
        QVERIFY(button && button->isHidden());
        mail.enableMailboxChat(true);
        QVERIFY(!button->isHidden());
        Codex chat(root.path(),{{"mailboxChat",true},{"treeVisible",false}});
        chat.mailbox=[] { return MailSearch::Session{"localhost","test","dummy-secret",1,{{"INBOX","INBOX"}}}; };
        QVERIFY(MailSearch::run(chat.mailbox(),{{"action","read"},{"folder","other"},{"uid",1}}).contains("error"));
        QVERIFY(MailSearch::run(chat.mailbox(),{{"action","search"},{"subject","x\r\nBAD"}}).contains("error"));
        chat.show();
        chat.activate();
        QTRY_COMPARE(chat.currentStatus(),"Codex готов.");
        auto *input=chat.findChild<QPlainTextEdit*>("codexInput");
        input->setPlainText("Какие папки доступны?");
        QTest::keyClick(input,Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(capture),10000);
        QCOMPARE(get(capture),"ok");
    }

    void kerioCollections() {
        using namespace Calendar::Dav;
        const QUrl base("https://mail.example.org/caldav/users/example.org/test/");
        const auto result=parse(R"(<d:multistatus xmlns:d="DAV:" xmlns:c="urn:ietf:params:xml:ns:caldav">
          <d:response><d:href>/caldav/users/example.org/test/</d:href>
            <d:propstat><d:status>HTTP/1.1 200 OK</d:status><d:prop>
              <c:calendar-home-set><d:href>https://other.invalid/full-calendars/</d:href>
                <d:href>http://mail.example.org/full-calendars/</d:href>
                <d:href>/full-calendars/example.org/test</d:href></c:calendar-home-set>
            </d:prop></d:propstat>
            <d:propstat><d:prop><d:resourcetype><c:calendar/></d:resourcetype></d:prop>
              <d:status>HTTP/1.1 403 Forbidden</d:status></d:propstat>
          </d:response>
          <d:response><d:href>tasks/</d:href><d:propstat><d:prop>
            <d:resourcetype><d:collection/><c:calendar/></d:resourcetype>
            <c:supported-calendar-component-set><c:comp name="VTODO"/></c:supported-calendar-component-set>
          </d:prop><d:status>HTTP/1.1 200 OK</d:status></d:propstat></d:response>
          <d:response><d:href>shared/</d:href><d:propstat><d:prop>
            <d:resourcetype><d:collection/><c:calendar/></d:resourcetype>
            <d:current-user-privilege-set><d:privilege><d:read/></d:privilege></d:current-user-privilege-set>
          </d:prop><d:status>HTTP/1.1 200 OK</d:status></d:propstat></d:response>
        </d:multistatus>)",base);
        QVERIFY(result.valid && result.rejectedUrl);
        QCOMPARE(result.homes,QList<QUrl>{QUrl("https://mail.example.org/full-calendars/example.org/test/")});
        QCOMPARE(result.calendars.size(),1);
        QCOMPARE(result.calendars.front().url,base.resolved(QUrl("shared/")));
        QCOMPARE(result.calendars.front().access,Access::ReadOnly);
        QVERIFY(!sameServer(QUrl("https://mail.example.org:8443/full-calendars/user/"),base));
        QVERIFY(!sameServer(QUrl("https://mail.example.org/webmail/"),base));
        QVERIFY(!sameServer(QUrl("https://user@mail.example.org/caldav/"),base));
        QVERIFY(!parse("<multistatus><response>",base).valid);
    }

    void kerioSaveMeeting() {
        class Reply final : public QNetworkReply {
            QByteArray bytes;
        public:
            Reply(QObject *owner,const QNetworkRequest &request,int status,const QByteArray &body)
                :QNetworkReply(owner),bytes(body) {
                setRequest(request);
                setUrl(request.url());
                setAttribute(QNetworkRequest::HttpStatusCodeAttribute,status);
                open(QIODevice::ReadOnly);
                QTimer::singleShot(0,this,[this] {
                    setFinished(true);
                    emit finished();
                });
            }
            void abort() override {}
            qint64 readData(char *data,qint64 max) override {
                if (bytes.isEmpty()) return -1;
                const auto n=qMin<qint64>(max,bytes.size());
                std::copy_n(bytes.constData(),n,data);
                bytes.remove(0,n);
                return n;
            }
        };
        class Server final : public QNetworkAccessManager {
        public:
            const QString root="/caldav/users/example.org/test/";
            const QString home="/full-calendars/example.org/test/";
            const QString folder=home+"Личный календарь/";
            QList<QByteArray> methods;
            bool valid=true;
            QNetworkReply *createRequest(Operation,const QNetworkRequest &req,QIODevice *out) override {
                const auto method=req.attribute(QNetworkRequest::CustomVerbAttribute).toByteArray();
                methods.append(method);
                const auto path=req.url().path();
                const auto body=out->readAll();
                valid &= req.url().host()=="mail.example.org" && req.url().scheme()=="https";
                if (method=="PUT") {
                    valid &= path.startsWith(folder) && path.endsWith(".ics") && req.rawHeader("If-None-Match")=="*"
                        && body.contains("SUMMARY:Review") && !body.contains("ATTENDEE")
                        && body.contains("UID:"+req.url().fileName().chopped(4).toUtf8()+"\r\n");
                    return new Reply(this,req,201,{});
                }
                QByteArray xml=R"(<d:multistatus xmlns:d="DAV:" xmlns:c="urn:ietf:params:xml:ns:caldav">)";
                if (method=="PROPFIND" && path==root) {
                    valid &= body.contains("calendar-home-set");
                    xml+=R"(<d:response><d:href>/caldav/users/example.org/test/</d:href>
                      <d:propstat><d:status>HTTP/1.1 200 OK</d:status><d:prop>
                        <d:resourcetype><d:collection/><d:principal/></d:resourcetype>
                        <d:current-user-principal><d:href>/caldav/users/example.org/test/</d:href></d:current-user-principal>
                        <c:calendar-home-set><d:href>/full-calendars/example.org/test/</d:href></c:calendar-home-set>
                      </d:prop></d:propstat><d:propstat><d:status>HTTP/1.1 403 Forbidden</d:status>
                      <d:prop><d:current-user-privilege-set/></d:prop></d:propstat></d:response>)";
                } else if (method=="PROPFIND" && path==home) {
                    valid &= req.rawHeader("Depth")=="1";
                    xml+="<d:response><d:href>"+QUrl(folder.chopped(1)).toEncoded()+"</d:href>";
                    xml+=R"(<d:propstat><d:prop><d:displayname>Личный</d:displayname>
                      <d:resourcetype><d:collection/><c:calendar/></d:resourcetype>
                      <d:current-user-privilege-set><d:privilege><d:bind/></d:privilege></d:current-user-privilege-set>
                      <c:supported-calendar-component-set><c:comp name="VEVENT"/></c:supported-calendar-component-set>
                    </d:prop><d:status>HTTP/1.1 200 OK</d:status></d:propstat></d:response>)";
                } else valid &= method=="REPORT" && path==folder && body.contains("calendar-query");
                return new Reply(this,req,207,xml+"</d:multistatus>");
            }
        } server;
        QTimer poll;
        bool confirmed=false, saved=false;
        int ticks=0;
        connect(&poll,&QTimer::timeout,&poll,[&] {
            auto *dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dialog) return;
            if (++ticks>300) { dialog->accept(); return; }
            if (auto *message=qobject_cast<QMessageBox*>(dialog)) {
                if (message->icon()==QMessageBox::Question) {
                    confirmed=server.methods.size()==3 && message->text().contains("Личный");
                    message->button(QMessageBox::Yes)->click();
                } else {
                    saved=message->icon()==QMessageBox::Information;
                    message->accept();
                }
            } else if (auto *button=dialog->findChild<QPushButton*>("calendarSave");
                       button && button->isEnabled() && !confirmed) {
                QTimer::singleShot(0,button,&QPushButton::click);
            }
        });
        poll.start(10);
        MailMessage letter;
        letter.subject="Review";
        Calendar::open(nullptr,"mail.example.org",{"mail.example.org","test","fixture","test"},letter,server);
        QVERIFY(confirmed && saved && server.valid);
        QCOMPARE(server.methods,QList<QByteArray>({"PROPFIND","PROPFIND","REPORT","PUT"}));
    }

    void mailCalendar() {
        MailMessage letter;
        letter.subject="Re: Fwd: Обсуждение отчёта";
        letter.sender="Коллега <team@example.org>";
        letter.to="me@example.org";
        letter.cc="team@example.org, person@example.org";
        letter.body="Завтра с 14:30 до 15:15\nМесто: Зал 2\nОт: boss@example.org\n19.01.2027 в 10:00";
        letter.date="Wed, 16 Dec 2026 12:00:00 +0300";
        auto now=QDateTime(QDate(2026,12,23),QTime(8,30));
        auto m=Calendar::suggest(letter,"me@example.org",now);
        QCOMPARE(m.subject,"Обсуждение отчёта");
        QVERIFY(m.foundDate && m.foundTime);
        QCOMPARE(m.start.date(),QDateTime::fromString(letter.date,Qt::RFC2822Date).toLocalTime().date().addDays(1));
        QCOMPARE(m.start.time(),QTime(14,30));
        QCOMPARE(m.minutes,45);
        QCOMPARE(m.place,"Зал 2");
        QCOMPARE(m.attendees,"team@example.org, person@example.org");
        m.notes="Текст, заметка;\nATTENDEE:mailto:fake@example.org";
        auto local=m.ics("fixture","me@example.org",false);
        QVERIFY(!local.contains("\r\nATTENDEE"));
        QVERIFY(!local.contains("boss@example.org"));
        QVERIFY(local.contains("SUMMARY:Обсуждение отчёта\r\n"));
        auto invited=m.ics("fixture","me@example.org",true);
        QCOMPARE(invited.count("\r\nATTENDEE;"),2);
        QVERIFY(invited.contains("ORGANIZER:mailto:me@example.org"));
        for (const auto &line : invited.split('\n')) {
            QVERIFY(line.trimmed().isValidUtf8());
            QVERIFY(line.size()<=76);
        }
        letter.body="24 декабря 2026 в 11:00 мск, на 30 минут";
        m=Calendar::suggest(letter,"me@example.org",now);
        QCOMPARE(m.start.toUTC().toString(Qt::ISODate),"2026-12-24T08:00:00Z");
        QCOMPARE(m.minutes,30);
        letter.body="В пятницу в 17 часов";
        m=Calendar::suggest(letter,"me@example.org",now);
        QCOMPARE(m.start.date().dayOfWeek(),5);
        QCOMPARE(m.start.time(),QTime(17,0));
        letter.body="Согласовано на 09-00 по Мск\nОт: коллега\nОтправлено: 17:00\nПредлагали в 16:00";
        m=Calendar::suggest(letter,"me@example.org",now);
        QVERIFY(m.foundTime && m.moscow && !m.quotedTime);
        QCOMPARE(m.start.toUTC().time(),QTime(6,0));
        QVERIFY(m.ics("test","me@example.org",false).contains("T060000Z\r\n"));
        letter.body="Подтверждаю\n> Отправлено: 17:00\n> Давайте в 09–00 — 10-30 по МСК";
        m=Calendar::suggest(letter,"me@example.org",now);
        QVERIFY(m.quotedTime && m.moscow);
        QCOMPARE(m.start.toUTC().time(),QTime(6,0));
        QCOMPARE(m.minutes,90);
        letter.body="17:00 не подходит, договорились на 9-00 по Москве.";
        m=Calendar::suggest(letter,"me@example.org",now);
        QCOMPARE(m.start.toUTC().time(),QTime(6,0));
        letter.body="Встреча 2026-12-17\nОтправлено: 17:00";
        m=Calendar::suggest(letter,"me@example.org",now);
        QVERIFY(!m.foundTime);
        letter.body="Дата 31.12.2026";
        m=Calendar::suggest(letter,"me@example.org",now);
        QCOMPARE(m.start.date(),QDate(2026,12,31));
        QVERIFY(!m.foundTime);
    }

    void mailComposeFocus() {
        MailMessage letter;
        letter.sender = "contact@example.org";
        for (auto mode : {Compose::New,Compose::Forward,Compose::Reply,Compose::All}) {
            bool correct = false;
            QTimer::singleShot(0,qApp,[&] {
                auto *editor = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                if (!editor) return;
                auto *from = editor->findChild<QLineEdit*>("outgoingFrom");
                auto *show = editor->findChild<QToolButton*>("showMailSender");
                auto *focus = editor->focusWidget();
                const bool reply = mode==Compose::Reply || mode==Compose::All;
                correct = focus && focus->objectName()==(reply ? "outgoingBody" : "outgoingTo") &&
                          from && !from->isVisible() && show && show->isVisible();
                if (correct) {
                    show->click();
                    correct = from->isVisible() && editor->focusWidget()==from && from->text()=="me@example.org";
                }
                editor->reject();
            });
            Compose::open(nullptr,{"mail.example.org","me","","me@example.org"},mode,letter,"",
                          [](const QByteArray&){QFAIL("unexpected send");});
            QVERIFY(correct);
        }
    }

    void mailForwardShortLogin() {
        MailMessage letter;
        letter.subject = "Проверка";
        letter.sender = "Контакт <first.last@example.net>";
        letter.body = "Пример";
        bool warned = false, reviewed = false;
        QTimer::singleShot(0,qApp,[&] {
            auto *editor = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!editor) return;
            auto *from = editor->findChild<QLineEdit*>("outgoingFrom");
            auto *to = editor->findChild<QLineEdit*>("outgoingTo");
            auto *review = editor->findChild<QPushButton*>("reviewMail");
            if (!from || !from->isVisible() || !to || editor->focusWidget()!=to || !review || from->text()!="tester@example.org") {
                editor->reject();
                return;
            }
            to->setFocus();
            to->insert("first.last");
            auto *picker = to->findChild<QCompleter*>();
            auto *popup = picker->popup();
            popup->setCurrentIndex(picker->completionModel()->index(0,0));
            QTest::keyClick(popup,Qt::Key_Return);
            from->setText("tester");
            QTimer::singleShot(0,editor,[&] {
                auto *box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                warned = box && box->text().contains("От кого");
                if (box) box->accept();
            });
            review->click();
            from->setText("alias@example.org");
            QTimer::singleShot(0,editor,[&] {
                auto *confirm = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                if (!confirm) return;
                auto *preview = confirm->findChild<QPlainTextEdit*>();
                reviewed = preview && preview->toPlainText().contains("От: alias@example.org\nКому: first.last@example.net\n");
                confirm->reject();
            });
            review->click();
            editor->reject();
        });
        Compose::open(nullptr,{"mail.example.org","tester","","tester"},Compose::Forward,letter,"",
                      [](const QByteArray&){QFAIL("unexpected send");});
        QVERIFY(warned);
        QVERIFY(reviewed);
    }

    void mailContacts() {
        MailMessage source;
        source.sender = "\"Соколова, Анна\" <anna@example.org>";
        source.cc = "IVAN@example.org, Second <anna@example.org>";
        source.to = "self@example.org";
        Compose::Contacts book;
        book.add(source);
        book.remember({"recent@example.org","Ivan@example.org","RECENT@example.org"});
        QCOMPARE(book.recent.size(),2);
        QCOMPARE(book.names.size(),3);
        QCOMPARE(book.suggestions({"SELF@example.org","ivan@example.org"}),
                 QStringList({"recent@example.org","anna@example.org   ·   Соколова, Анна"}));
        bool selected = false;
        QTimer::singleShot(0,qApp,[&] {
            auto *dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dialog) return;
            auto *to = dialog->findChild<QLineEdit*>("outgoingTo");
            auto *cc = dialog->findChild<QLineEdit*>("outgoingCc");
            to->setFocus();
            to->setText("recent@example.org, , more@example.org");
            to->setCursorPosition(20);
            to->insert("сокол");
            auto *picker = to->findChild<QCompleter*>();
            if (picker && picker->completionCount()==1) {
                auto *popup = picker->popup();
                popup->setCurrentIndex(picker->completionModel()->index(0,0));
                QTest::keyClick(popup,Qt::Key_Return);
                cc->setFocus();
                cc->insert("example");
                auto *copy = cc->findChild<QCompleter*>();
                selected = to->text()=="recent@example.org, anna@example.org, more@example.org" &&
                    copy && copy->completionCount()==1 && copy->currentCompletion()=="ivan@example.org";
                if (copy) copy->popup()->hide();
            }
            dialog->reject();
        });
        Compose::open(nullptr,{"","","","self@example.org"},Compose::Forward,source,"",
                      [](const QByteArray&){QFAIL("unexpected send");},book);
        QVERIFY(selected);
    }

    void recipientDropsAndMentions() {
        MailMessage letter;
        letter.sender="Анна Иванова <anna@example.org>";
        letter.to="me@example.org";
        letter.cc="Иван <ivan@example.org>";
        letter.subject="План проекта";
        Compose::Contacts book;
        book.names.insert("new@example.org","Новый контакт");
        bool complete=false;
        QTimer::singleShot(0,qApp,[&] {
            auto *editor=qobject_cast<QDialog*>(QApplication::activeModalWidget());
            QVERIFY(editor);
            const auto cleanup=qScopeGuard([&]{ editor->reject(); });
            auto *to=editor->findChild<QLineEdit*>("outgoingTo");
            auto *cc=editor->findChild<QLineEdit*>("outgoingCc");
            auto *cards=editor->findChild<QListWidget*>("outgoingToCards");
            auto *copies=editor->findChild<QListWidget*>("outgoingCcCards");
            auto *body=dynamic_cast<Compose::LetterBody*>(editor->findChild<QPlainTextEdit*>("outgoingBody"));
            QVERIFY(to && cc && body && cards && copies && cards->isVisible() && copies->isVisible());
            QCOMPARE(cards->count(),1);
            QCOMPARE(cards->item(0)->text(),"Анна Иванова <anna@example.org>");
            auto drop=[](QWidget *target,QLineEdit *source,QListWidgetItem *item) {
                Compose::RecipientDrag mime(source,item->data(Qt::UserRole).toString(),item->data(Qt::UserRole+1).toString());
                QDragEnterEvent enter(QPoint(3,3),Qt::CopyAction|Qt::MoveAction,&mime,Qt::LeftButton,Qt::NoModifier);
                QApplication::sendEvent(target,&enter);
                if (!enter.isAccepted()) return false;
                QDropEvent event(QPointF(3,3),Qt::CopyAction|Qt::MoveAction,&mime,Qt::LeftButton,Qt::NoModifier);
                QApplication::sendEvent(target,&event);
                return event.isAccepted();
            };
            QVERIFY(drop(copies->viewport(),to,cards->item(0)));
            QCOMPARE(cc->text(),"ivan@example.org, anna@example.org");
            QVERIFY(to->text().isEmpty() && to->isVisible());
            QCOMPARE(copies->count(),2);
            QVERIFY(drop(to,cc,copies->item(1)));
            QCOMPARE(to->text(),"anna@example.org");
            QCOMPARE(cc->text(),"ivan@example.org");
            QVERIFY(drop(body->viewport(),to,cards->item(0)));
            QCOMPARE(body->toPlainText(),"@Анна Иванова <anna@example.org> ");
            QCOMPARE(to->text(),"anna@example.org");
            auto *picker=body->findChild<QCompleter*>("mailMentions");
            QVERIFY(picker);
            auto tag=[&](const QString &query) {
                QTest::keyClicks(body,query);
                if (!picker->popup()->isVisible() || picker->completionCount()!=1) return false;
                QTest::keyClick(picker->popup(),Qt::Key_Return);
                return true;
            };
            QVERIFY(tag("@ivan"));
            QVERIFY(cc->text().isEmpty());
            QCOMPARE(to->text(),"anna@example.org, ivan@example.org");
            QVERIFY(tag("@new"));
            QVERIFY(tag("@new"));
            QCOMPARE(to->text(),"anna@example.org, ivan@example.org, new@example.org");
            QVERIFY(body->toPlainText().contains("@Иван @Новый контакт @Новый контакт"));
            QCOMPARE(body->mentions().size(),4);
            QTest::keyClicks(body,"ordinary@example.org");
            QVERIFY(!picker->popup()->isVisible());
            QTest::keyClicks(body," @ann");
            QTest::keyClick(picker->popup(),Qt::Key_Escape);
            QVERIFY(editor->isVisible() && !picker->popup()->isVisible());
            QCOMPARE(body->mentions().size(),4);
            bool reviewed=false;
            QTimer::singleShot(0,editor,[&] {
                auto *confirm=qobject_cast<QDialog*>(QApplication::activeModalWidget());
                if (!confirm) return;
                auto *preview=confirm->findChild<QPlainTextEdit*>();
                reviewed=preview && preview->toPlainText().contains("Кому: "+to->text()+"\nКопия: \n") &&
                         preview->extraSelections().size()==4 &&
                         preview->extraSelections().at(1).cursor.selectedText()=="@Иван";
                confirm->reject();
            });
            editor->findChild<QPushButton*>("reviewMail")->click();
            QVERIFY(reviewed);
            auto tagged=body->document()->find("@Иван");
            tagged.insertText("Изменено");
            QCOMPARE(body->mentions().size(),3);
            body->undo();
            QCOMPARE(body->mentions().size(),4);
            auto *add=editor->findChild<QToolButton*>("outgoingToAdd");
            QVERIFY(add);
            add->click();
            QVERIFY(to->isVisible());
            to->insert("plain@external.example");
            QTest::keyClick(to,Qt::Key_Return);
            QVERIFY(cards->isVisible());
            QCOMPARE(cards->count(),4);
            cards->setCurrentRow(3);
            QTest::keyClick(cards,Qt::Key_Delete);
            QCOMPARE(to->text(),"anna@example.org, ivan@example.org, new@example.org");
            complete=true;
        });
        Compose::open(nullptr,{"","","","me@example.org"},Compose::All,letter,"",
                      [](const QByteArray&){QFAIL("unexpected send");},book);
        QVERIFY(complete);
    }

    void mentionMailFormat() {
        OutgoingMail out;
        out.from="me@example.org";
        out.to="contact+list@example.org";
        out.subject="Проверка";
        out.body="Привет, @Анна & Ко!\n<текст>";
        out.mentions={{8,"@Анна & Ко",out.to}};
        out.attachments={{"report.txt","abc",1}};
        QCOMPARE(out.prepare(),QString{});
        QVERIFY(out.bytes.contains("multipart/mixed") && out.bytes.contains("multipart/alternative"));
        const auto read=MailMessage::parse(out.bytes);
        QCOMPARE(read.body,out.body);
        QCOMPARE(read.attachments.size(),1);
        const auto start=out.bytes.indexOf("Content-Type: text/html;");
        QVERIFY(start>0);
        const auto first=out.bytes.indexOf("\r\n\r\n",start)+4;
        const auto html=QByteArray::fromBase64(out.bytes.mid(first,out.bytes.indexOf("\r\n--",first)-first));
        QVERIFY(html.contains("href=\"mailto:contact+list@example.org\"") && html.contains("@Анна &amp; Ко"));
        QVERIFY(html.contains("&lt;текст&gt;") && !html.contains("<текст>"));
        out.body.replace("Анна","Ольга");
        QCOMPARE(out.prepare(),QString{});
        QVERIFY(!out.bytes.contains("text/html"));
    }

    void mailFolderToggle() {
        QSettings prefs(QSettings::IniFormat,QSettings::UserScope,"Listva","Listva C++");
        const auto cleanup = qScopeGuard([&] { prefs.remove("mail/foldersVisible"); });
        {
            MailTab tab(nullptr);
            tab.show();
            auto *folders = tab.findChild<QTreeWidget*>("mailFolders");
            auto *toggle = tab.findChild<QToolButton*>("mailFolderToggle");
            QVERIFY(folders && toggle && folders->isVisible());
            auto *selected = folders->currentItem();
            toggle->click();
            QVERIFY(folders->isHidden() && toggle->isVisible());
            QVERIFY(tab.findChild<QListWidget*>("mailList")->isVisible());
            QCOMPARE(folders->currentItem(),selected);
        }
        MailTab reopened(nullptr);
        reopened.show();
        auto *folders = reopened.findChild<QTreeWidget*>("mailFolders");
        QVERIFY(folders->isHidden());
        reopened.findChild<QToolButton*>("mailFolderToggle")->click();
        QVERIFY(folders->isVisible());
    }

    void mailListTimestamps() {
        const auto received = ImapClient::internalDate(
            "* 2 FETCH (UID 42 INTERNALDATE \" 7-Jan-2022 23:45:13 -0430\" FLAGS ())");
        QCOMPARE(received, QDateTime::fromString("2022-01-08T04:15:13Z", Qt::ISODate));
        QCOMPARE(ImapClient::internalDate("internaldate \"08-Jan-2022 07:15:13 +0300\")"), received);
        QVERIFY(!ImapClient::internalDate("UID 1 FLAGS ()").isValid());
        QVERIFY(!ImapClient::internalDate("INTERNALDATE \"invalid\"").isValid());

        MailTab mail(nullptr);
        auto *client = mail.findChild<ImapClient*>();
        auto *list = mail.findChild<QListWidget*>("mailList");
        auto *order = mail.findChild<QComboBox*>("mailOrder");
        QVERIFY(client && list && order);
        const auto sent = QDateTime::fromString("2022-01-08T03:01:00Z", Qt::ISODate);
        const auto today = QDateTime::currentDateTime();
        client->listing();
        client->header(1, "Subject: Earlier\nDate: 08 Jan 2022 03:01:00 +0000\n\n", false, {});
        client->header(2, "Subject: Later\nDate: 07 Jan 2022 01:00:00 +0000\n\n", true, received);
        client->header(3, "Subject: Today\n\n", false, today);
        client->finished();
        QCOMPARE(list->count(), 3);
        const auto stamp = [list](int i) { return list->item(i)->data(Qt::UserRole + 4).toString(); };
        QCOMPARE(stamp(0), today.toString("dd.MM.yy HH:mm"));
        QCOMPARE(stamp(1), received.toLocalTime().toString("dd.MM.yy HH:mm"));
        QCOMPARE(stamp(2), sent.toLocalTime().toString("dd.MM.yy HH:mm"));
        order->setCurrentIndex(1);
        QCOMPARE(stamp(0), sent.toLocalTime().toString("dd.MM.yy HH:mm"));
    }

    void mailThreads() {
        QTemporaryDir tmp;
        MailTab mail(nullptr);
        auto *order=mail.findChild<QComboBox*>("mailOrder");
        auto *list=mail.findChild<QListWidget*>("mailList");
        for (int i=0;i<3;++i) {
            auto file=tmp.filePath(QString::number(i)+".eml");
            QVERIFY(put(file,QByteArray("Subject: ")+(i ? "Re: " : "")+"Topic\nFrom: "+
                             (i==1 ? "b" : "a")+"@example.org\n\nbody "+QByteArray::number(i)));
            QVERIFY(mail.importFile(file));
        }
        QCOMPARE(list->count(),3);
        order->setCurrentIndex(3);
        QCOMPARE(list->count(),1);
        list->setCurrentRow(0);
        auto *members=mail.findChild<QComboBox*>("mailMembers");
        QCOMPARE(members->count(),3);
        members->setCurrentIndex(1);
        QCOMPARE(mail.findChild<QTextEdit*>("mailPreview")->toPlainText(),"body 1");
        order->setCurrentIndex(4);
        QCOMPARE(list->count(),2);
    }

    void mailLoginForm() {
        MailTab mail(nullptr);
        auto *connectButton = mail.findChild<QPushButton *>("mailConnect");
        QVERIFY(connectButton);
        bool valid = false;
        QTimer::singleShot(0, &mail, [&] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            auto *port = dialog->findChild<QSpinBox *>("imapPort");
            auto *password = dialog->findChild<QLineEdit *>("imapPassword");
            auto *login = dialog->findChild<QLineEdit *>("imapLogin");
            auto *host = dialog->findChild<QLineEdit *>("imapHost");
            valid = port && port->value() == 993 && login && host && !host->isReadOnly() &&
                password && password->echoMode() == QLineEdit::Password && password->text().isEmpty();
            dialog->reject();
        });
        connectButton->click();
        QVERIFY(valid);
    }

#ifdef Q_OS_WIN
    void mailRememberLogin() {
        QSettings prefs(QSettings::IniFormat,QSettings::UserScope,"Listva","Listva C++");
        const auto key = MailCredentials::target(prefs.fileName(),"fixture","127.0.0.1",1,"127.0.0.1",587);
        const auto cleanup = qScopeGuard([&] {
            MailCredentials::forget(key);
            prefs.remove("mail");
        });
        MailTab mail(nullptr);
        auto *button = mail.findChild<QPushButton*>("mailConnect");
        QVERIFY(button);
        bool checked = false;
        QTimer::singleShot(0,&mail,[&] {
            auto *d = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!d) return;
            auto *save = d->findChild<QCheckBox*>("rememberMailPassword");
            checked = save && save->isVisible() && save->text()=="Сохранить";
            if (!checked) { d->reject(); return; }
            d->findChild<QLineEdit*>("imapHost")->setText("127.0.0.1");
            d->findChild<QSpinBox*>("imapPort")->setValue(1);
            d->findChild<QLineEdit*>("imapLogin")->setText("fixture");
            d->findChild<QLineEdit*>("imapPassword")->setText("dummy-secret");
            save->setChecked(true);
            d->accept();
        });
        button->click();
        QVERIFY(checked);
        QVERIFY(MailCredentials::load(key).isEmpty());
        auto *client = mail.findChild<ImapClient*>();
        QVERIFY(client);
        client->authenticated();
        QVERIFY(prefs.value("mail/remember").toBool());
        QCOMPARE(MailCredentials::load(key),"dummy-secret");
        QVERIFY(!get(prefs.fileName()).contains("dummy-secret"));
        button->click();
        bool reused = false;
        QTimer::singleShot(0,&mail,[&] {
            auto *d = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!d) return;
            auto *pass = d->findChild<QLineEdit*>("imapPassword");
            reused = pass->text().isEmpty() && pass->placeholderText()=="Сохранён в Windows";
            d->findChild<QLineEdit*>("imapHost")->setText("other.invalid");
            reused &= pass->placeholderText()=="Введите пароль";
            d->reject();
        });
        button->click();
        QVERIFY(reused);
        mail.findChild<QPushButton*>("forgetMailPassword")->click();
        QVERIFY(MailCredentials::load(key).isEmpty());
        QVERIFY(!prefs.value("mail/remember").toBool());
    }
#endif

    void mailInlineImages() {
        QImage image(48,24,QImage::Format_RGB32);
        image.fill(Qt::blue);
        QBuffer png;
        QVERIFY(png.open(QIODevice::WriteOnly));
        QVERIFY(image.save(&png,"PNG"));
        auto data = png.data().toBase64();
        QByteArray raw = "From: sender@example.test\r\nSubject: Inline\r\n"
            "Content-Type: multipart/related; boundary=m\r\n\r\n"
            "--m\r\nContent-Type: multipart/alternative; boundary=a\r\n\r\n"
            "--a\r\nContent-Type: text/plain\r\n\r\nFallback\r\n"
            "--a\r\nContent-Type: text/html; charset=utf-8\r\nContent-Transfer-Encoding: quoted-printable\r\n\r\n"
            "<p>Before</p><img src=3D'cid:shot%40test'><p>After</p>"
            "<img src=3D'https://example.invalid/pixel'><img src=3D'file:///missing'>\r\n--a--\r\n"
            "--m\r\nContent-Type: image/png; name=shot.png\r\nContent-ID: <shot@test>\r\n"
            "Content-Disposition: inline\r\nContent-Transfer-Encoding: base64\r\n\r\n"+data+"\r\n--m--\r\n";
        auto letter = MailMessage::parse(raw);
        QCOMPARE(letter.body,"Fallback");
        QCOMPARE(letter.inlineImages.size(),1);
        QCOMPARE(letter.inlineImages.first(),png.data());
        QCOMPARE(letter.attachments.size(),1);
        QCOMPARE(MailMessage::fromJson(letter.json()).id(),letter.id());
        QTemporaryDir root;
        auto path = root.filePath("inline.eml");
        QVERIFY(put(path,raw));
        MailTab mail(nullptr);
        QVERIFY(mail.importFile(path));
        auto *view=mail.findChild<QTextEdit*>("mailPreview");
        QVERIFY(view);
        const auto body=view->toPlainText();
        QCOMPARE(body.count(QChar::ObjectReplacementCharacter),1);
        QVERIFY(body.indexOf("Before")>=0 && body.indexOf("Before")<body.indexOf(QChar::ObjectReplacementCharacter));
        QVERIFY(body.indexOf("After")>body.indexOf(QChar::ObjectReplacementCharacter));
        const auto picture=view->document()->resource(QTextDocument::ImageResource,QUrl("chanda-inline:/1")).value<QImage>();
        QCOMPARE(picture.size(),image.size());
        QCOMPARE(picture.pixelColor(0,0),QColor(Qt::blue));
        view->resize(480,240);
        const auto rendered=view->viewport()->grab().toImage();
        int blue=0;
        for (int y=0;y<rendered.height();++y)
            for (int x=0;x<rendered.width();++x)
                if (rendered.pixelColor(x,y)==QColor(Qt::blue)) ++blue;
        QVERIFY(blue>100);
        const auto inData=MailMessage::parse("Content-Type: text/html\r\n\r\n<img src=\"data:image/png;base64,"+data+"\">");
        QCOMPARE(inData.inlineImages.size(),1);
        QCOMPARE(inData.inlineImages.first(),png.data());
        QVERIFY(MailMessage::parse(raw.replace("cid:shot%40test","cid:absent")).inlineImages.isEmpty());
    }

    void mailAttachmentOpening() {
        QVERIFY(MailAttachmentView::canOpen("Цены 2026.xlsx"));
        QVERIFY(MailAttachmentView::canOpen("новый.chandanoassoc123"));
        QVERIFY(MailAttachmentView::canOpen("README"));
        QVERIFY(!MailAttachmentView::canOpen("../file.pdf"));
        QVERIFY(!MailAttachmentView::canOpen("invoice.pdf.ExE"));
        QVERIFY(!MailAttachmentView::canOpen("run.cmd"));
        QVERIFY(!MailAttachmentView::canOpen("shortcut.LNK"));
    }

    void mailWorkflow() {
        QSettings opening(QSettings::IniFormat,QSettings::UserScope,"Listva","Listva C++");
        const auto key = "mail/externalAttachments";
        const auto oldOpening = opening.value(key);
        const auto restoreOpening = qScopeGuard([&] {
            if (oldOpening.isValid()) opening.setValue(key,oldOpening);
            else opening.remove(key);
        });
        opening.remove(key);
        QTemporaryDir local;
        const auto path = local.filePath("letter.eml");
        const auto capture = local.filePath("request.json");
        const auto bytes = "From: boss@example.test\r\nSubject: Test\r\n"
            "Content-Type: multipart/mixed; boundary=f\r\n\r\n--f\r\nContent-Type: text/plain\r\n\r\n"
            "Private letter " + local.path().toUtf8() +
            "\r\n--f\r\nContent-Disposition: attachment; filename=test.txt\r\n\r\nsample text"
            "\r\n--f\r\nContent-Disposition: attachment; filename=test.txt\r\n\r\nsecond file\r\n--f--";
        QVERIFY(put(path, bytes));
        auto dir = MailTask::folder(MailMessage::parse(bytes));
        QVERIFY(!dir.exists());
        QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "Listva", "Listva C++");
        const auto previous = prefs.value("tabs");
        const auto oldMail = prefs.value("extensions/mail/enabled");
        const auto oldCodex = prefs.value("extensions/codex/enabled");
        prefs.remove("tabs");
        prefs.setValue("extensions/mail/enabled", true);
        prefs.setValue("extensions/codex/enabled", true);
        qputenv("LISTVA_CODEX_EXE", QApplication::applicationFilePath().toUtf8());
        qputenv("CHANDA_TEST_CONTEXT_CAPTURE", capture.toUtf8());
        qputenv("CHANDA_TEST_MAIL", "1");
        const auto cleanup = qScopeGuard([&] {
            qunsetenv("LISTVA_CODEX_EXE");
            qunsetenv("CHANDA_TEST_CONTEXT_CAPTURE");
            qunsetenv("CHANDA_TEST_MAIL");
            prefs.setValue("tabs", previous);
            prefs.setValue("extensions/mail/enabled", oldMail);
            prefs.setValue("extensions/codex/enabled", oldCodex);
            dir.removeRecursively();
        });
        {
            Window window(local.path());
            window.show();
            auto *quick = window.findChild<QToolButton *>("quickMail");
            QVERIFY(quick && quick->isVisible());
            quick->click();
            auto *mail = window.findChild<MailTab *>();
            QVERIFY(mail && window.openMailFile(path));
            QCOMPARE(window.findChildren<MailTab *>().size(), 1);
            QCOMPARE(mail->findChild<QTextEdit *>("mailPreview")->toPlainText(), "Private letter " + local.path());
            QVERIFY(!dir.exists());
            auto *items = mail->findChild<QListWidget *>("mailAttachments");
            QVERIFY(items && items->isVisible());
            QCOMPARE(items->count(), 2);
            QCOMPARE(items->item(0)->checkState(), Qt::Checked);
            QCOMPARE(items->item(1)->checkState(), Qt::Checked);
            items->item(1)->setCheckState(Qt::Unchecked);
            auto *external = mail->findChild<QCheckBox *>("mailExternalAttachments");
            QVERIFY(external && external->isChecked());
            QCOMPARE(mail->findChild<QPushButton *>("mailViewAttachment")->text(),"Открыть");
            external->click();
            QVERIFY(!MailAttachmentView::external());
            bool viewed = false;
            QTimer::singleShot(0, mail, [&] {
                auto *dialog = mail->findChild<QDialog *>("attachmentPreview");
                if (!dialog) return;
                auto *text = dialog->findChild<QPlainTextEdit *>();
                viewed = text && text->toPlainText() == "sample text";
                dialog->reject();
            });
            mail->findChild<QPushButton *>("mailViewAttachment")->click();
            QVERIFY(viewed);
            items->item(0)->setCheckState(Qt::Checked);
            mail->findChild<QPushButton *>("mailSummary")->click();
            auto *tabs = window.findChild<QTabWidget *>("mainTabs");
            auto *chat = qobject_cast<Codex *>(tabs->currentWidget());
            QVERIFY(chat && chat->isMailTask());
            QVERIFY(chat->state()["draft"].toString().contains("выжимку"));
            QVERIFY(dir.exists("letter.json"));
            QCOMPARE(chat->state()["mailFiles"].toArray(),QJsonArray{"1_test.txt"});
            auto *files=chat->findChild<QToolButton*>("mailTaskFiles");
            QVERIFY(files && files->isVisible());
            QCOMPARE(files->menu()->actions().size(),1);
            files->menu()->actions().first()->trigger();
            QVERIFY(chat->state()["draft"].toString().contains("attachments/1_test.txt"));
            const auto first = dir.filePath("attachments/1_test.txt");
            QCOMPARE(get(first), "sample text");
            QVERIFY(!dir.exists("attachments/2_test.txt"));
            QVERIFY(put(first, "edited"));
            QString error;
            QVERIFY2(MailTask::create(MailMessage::parse(bytes), error), qPrintable(error));
            QCOMPARE(get(first), "edited");
            QCOMPARE(get(dir.filePath("attachments/2_test.txt")), "second file");
            QVERIFY(!QFileInfo::exists(capture));
            window.close();
            QVERIFY(!prefs.value("tabs").toByteArray().contains("Private letter"));
        }
        {
            Window window({});
            window.show();
            auto *tabs = window.findChild<QTabWidget *>("mainTabs");
            auto *chat = qobject_cast<Codex *>(tabs->currentWidget());
            QVERIFY(chat && chat->isMailTask());
            QCOMPARE(chat->state()["pendingTextSource"].toObject()["text"].toString(), "Private letter " + local.path());
            submitSource(chat, capture);
            disconnect(chat,&Codex::emailAnswer,&window,nullptr);
            QSignalSpy answers(chat,&Codex::emailAnswer);
            auto *log=chat->findChild<QTextBrowser *>("codexTranscript");
            auto *mailAction=chat->findChild<QToolButton *>("emailSelection");
            QVERIFY(log && mailAction);
            log->setTextCursor(log->document()->find("связи"));
            mailAction->click();
            QCOMPARE(answers.size(),1);
            QCOMPARE(answers.first().first().toString(),"связи");
            const auto sent = QJsonDocument::fromJson(get(capture)).object();
            QVERIFY(sent["rules"].toBool());
            QVERIFY(sent["input"].toArray().first().toObject()["text"].toString().contains("Private letter"));
            const auto context=sent["input"].toArray().at(1).toObject()["text"].toString();
            QVERIFY(context.contains("attachments/1_test.txt"));
            QVERIFY(!context.contains("2_test.txt"));
            QCOMPARE(sent["input"].toArray().last().toObject()["text"].toString(),"Вопрос по источнику");
            QCOMPARE(chat->threadId(), "fixture-thread");
            tabs->tabCloseRequested(tabs->currentIndex());
            QString error;
            const auto stored = MailTask::state(dir, error);
            QCOMPARE(stored["thread"].toString(), "fixture-thread");
            QVERIFY(!stored.contains("pendingTextSource"));
            QVERIFY(stored["messages"].toArray().size() >= 2);
            window.close();
        }
        {
            Window window({});
            window.show();
            window.findChild<QToolButton *>("quickMail")->click();
            auto *mail = window.findChild<MailTab *>();
            QVERIFY(mail);
            auto *folders = mail->findChild<QTreeWidget *>("mailFolders");
            folders->setCurrentItem(folders->topLevelItem(2));
            auto *list = mail->findChild<QListWidget *>("mailList");
            for (int i = 0; i < list->count(); ++i)
                if (QDir(list->item(i)->data(Qt::UserRole + 1).toString()) == dir)
                    list->setCurrentRow(i);
            QVERIFY(!mail->findChild<QCheckBox *>("mailExternalAttachments")->isChecked());
            auto *recap = mail->findChild<QPushButton *>("mailRecap");
            QVERIFY(recap->isEnabled());
            recap->click();
            auto *tabs = window.findChild<QTabWidget *>("mainTabs");
            auto *chat = qobject_cast<Codex *>(tabs->currentWidget());
            QVERIFY(chat && chat->isMailTask());
            QCOMPARE(chat->threadId(), "fixture-thread");
            QVERIFY(chat->state()["draft"].toString().contains("Напомни"));
            QCOMPARE(chat->state()["mailFiles"].toArray(),QJsonArray{"1_test.txt"});
            chat->setMailFiles({});
            QVERIFY(chat->state()["mailFiles"].toArray().isEmpty());
            QVERIFY(chat->findChild<QToolButton*>("mailTaskFiles")->isHidden());
            QVERIFY(!chat->state().contains("pendingTextSource"));
            window.close();
        }
    }

    void exportProjectContext() {
        QTemporaryDir project;
        QVERIFY(project.isValid());
        const QDir root(project.path());
        QVERIFY(root.mkpath(".git"));
        QVERIFY(root.mkpath("src"));
        const QJsonArray history{QJsonObject{{"role", "Вы"}, {"text", "Личная заметка"}},
                                 QJsonObject{{"role", "Кодекс"}, {"text", "Решение принято. Следующий шаг."}}};
        Codex chat(root.filePath("src"), {{"messages", history}});
        chat.show();
        auto *view = chat.findChild<QTextBrowser *>("codexTranscript");
        const auto choose = [&] {
            const auto part = view->document()->find("Следующий шаг.");
            view->setTextCursor(part);
            return triggerContextAction(view, view->cursorRect(part).center(), "Сохранить в контекст проекта…");
        };
        QVERIFY(choose());
        auto *dialog = chat.findChild<QInputDialog *>();
        QVERIFY(dialog);
        QCOMPARE(dialog->textValue(), "Следующий шаг.");
        dialog->reject();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(!root.exists("context"));
        QVERIFY(choose());
        dialog = chat.findChild<QInputDialog *>();
        QVERIFY(dialog);
        dialog->setTextValue("Проверить сборку");
        dialog->accept();
        const QDir notes(root.filePath("context"));
        const auto files = notes.entryList({"*.md"}, QDir::Files);
        QCOMPARE(files.size(), 1);
        QCOMPARE(QString::fromUtf8(get(notes.filePath(files.first()))), "Проверить сборку\n");
        QVERIFY(!root.exists("src/context"));
    }

    void codexFollowupsAndClose() {
        const QDir folder(tmp.filePath("followup-fixture"));
        QVERIFY(folder.mkpath("."));
        qputenv("LISTVA_CODEX_EXE", QApplication::applicationFilePath().toUtf8());
        QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "Listva", "Listva C++");
        const auto enabled = prefs.value("extensions/codex/enabled");
        const auto oldTabs = prefs.value("tabs");
        prefs.setValue("extensions/codex/enabled", true);
        const auto cleanup = qScopeGuard([&] {
            prefs.setValue("extensions/codex/enabled", enabled);
            prefs.setValue("tabs", oldTabs);
            qunsetenv("LISTVA_CODEX_EXE");
        });
        Window window(folder.path());
        window.show();
        window.openCodex(folder.path());
        auto *tabs = window.findChild<QTabWidget *>("mainTabs");
        auto *chat = qobject_cast<Codex *>(tabs->currentWidget());
        QVERIFY(chat);
        auto *input = chat->findChild<QPlainTextEdit *>("codexInput");
        auto *steer = chat->findChild<QPushButton *>("codexSteer");
        auto *queue = chat->findChild<QToolButton *>("codexQueue");
        QVERIFY(input && steer && queue);
        QTRY_COMPARE(chat->currentStatus(), "Codex готов.");
        const auto send = [&](const QString &prompt, Qt::KeyboardModifiers keys = Qt::NoModifier) {
            input->setPlainText(prompt);
            QTest::keyClick(input, Qt::Key_Return, keys);
        };
        const auto calls = [&] { return QJsonDocument::fromJson(get(folder.filePath("calls.json"))).array(); };
        send("first");
        QTRY_VERIFY(steer->isEnabled());
        QImage screenshot(40, 20, QImage::Format_RGB32);
        screenshot.fill(Qt::blue);
        QApplication::clipboard()->setImage(screenshot);
        input->paste();
        send("automatic");
        send("third");
        QCOMPARE(chat->state()["queuedPrompts"].toArray().size(), 2);
        QVERIFY(queue->isVisible());
        QCOMPARE(calls(), QJsonArray{"turn/start first"});

        input->paste();
        send("reject", Qt::ControlModifier);
        QTRY_VERIFY(chat->currentStatus().contains("Fixture rejection"));
        QCOMPARE(input->toPlainText(), "reject");
        QCOMPARE(chat->state()["draftImages"].toArray().size(), 1);
        input->setPlainText("clarification");
        steer->click();
        QTRY_VERIFY(input->toPlainText().isEmpty());
        QVERIFY(chat->isWorking());
        QCOMPARE(chat->state()["messages"].toArray().last().toObject()["prompt"].toString(), "clarification");

        const auto answerClose = [&](const QString &answer, int activeChats) {
            bool shown = false;
            QTimer respond;
            respond.setSingleShot(true);
            connect(&respond, &QTimer::timeout, &window, [&] {
                auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                if (!box)
                    return;
                shown = box->defaultButton() && box->defaultButton()->text() == "Остаться" &&
                        box->text().contains(QString("чатов: %1.").arg(activeChats));
                for (auto *button : box->buttons())
                    if (button->text() == answer) {
                        button->click();
                        return;
                    }
                box->reject();
            });
            respond.start(0);
            const bool closed = window.close();
            return shown && closed == (answer == "Прервать и выйти");
        };
        tabs->setCurrentIndex(0);
        QVERIFY(tabs->currentWidget() != chat);
        QVERIFY(answerClose("Остаться", 1));
        QVERIFY(window.isVisible() && chat->isWorking());
        tabs->setCurrentWidget(chat);
        send("finish", Qt::ControlModifier);
        QTRY_VERIFY(steer->isEnabled() && chat->state()["queuedPrompts"].toArray().isEmpty());
        const QJsonArray expected{"turn/start first", "turn/steer reject", "turn/steer clarification",
                                  "turn/steer finish", "turn/start automatic", "turn/start third"};
        QCOMPARE(calls(), expected);
        send("after stop");
        auto *stop = chat->findChild<QPushButton *>("codexStop");
        QVERIFY(stop && stop->isEnabled());
        stop->click();
        QTRY_VERIFY(!chat->isWorking());
        QCOMPARE(chat->state()["queuedPrompts"].toArray().size(), 1);
        const auto saved = chat->state();
        Codex restored(folder.path(), saved);
        QCOMPARE(restored.state()["queuedPrompts"], saved["queuedPrompts"]);
        QVERIFY(!restored.isWorking());
        input->setPlainText("unfinished draft");
        auto *menu = queue->menu();
        menu->aboutToShow();
        QCOMPARE(menu->actions().first()->text(), "Продолжить очередь");
        menu->actions().first()->trigger();
        QTRY_VERIFY(chat->state()["queuedPrompts"].toArray().isEmpty());
        QCOMPARE(calls().last().toString(), "turn/start after stop");
        QCOMPARE(input->toPlainText(), "unfinished draft");
        AssistantDialog helper(folder.path(), &window);
        QVERIFY(helper.error().isEmpty());
        auto *assistantChat = helper.findChild<Codex *>();
        assistantChat->activate();
        QTRY_COMPARE(assistantChat->currentStatus(), "Codex готов.");
        auto *assistantInput = assistantChat->findChild<QPlainTextEdit *>("codexInput");
        assistantInput->setPlainText("background");
        QTest::keyClick(assistantInput, Qt::Key_Return);
        QTRY_VERIFY(assistantChat->findChild<QPushButton *>("codexSteer")->isEnabled());
        QVERIFY(helper.isHidden());
        QVERIFY(answerClose("Прервать и выйти", 2));
    }

    void codexGeneratedImages() {
        const QDir folder(tmp.filePath("generated-image-fixture"));
        QVERIFY(folder.mkpath("."));
        QImage large(1600, 800, QImage::Format_RGB32);
        large.fill(Qt::red);
        QVERIFY(large.save(folder.filePath("рисунок (1).png")));
        QImage small(40, 20, QImage::Format_RGB32);
        small.fill(Qt::blue);
        QVERIFY(small.save(folder.filePath("inline.png")));
        QVERIFY(small.save(folder.filePath("эскиз (2).png")));
        qputenv("LISTVA_CODEX_EXE", QApplication::applicationFilePath().toUtf8());
        const auto cleanup = qScopeGuard([] { qunsetenv("LISTVA_CODEX_EXE"); });

        const auto images = [](QTextBrowser *view) {
            QList<QTextImageFormat> found;
            for (auto block = view->document()->begin(); block.isValid(); block = block.next())
                for (auto it = block.begin(); !it.atEnd(); ++it) {
                    const auto fmt = it.fragment().charFormat();
                    if (fmt.isImageFormat())
                        found.append(fmt.toImageFormat());
                }
            return found;
        };
        const auto verifyPreview = [](QTextBrowser *view, const QTextImageFormat &fmt,
                                      QSize size, QColor color) {
            const auto image = view->document()->resource(QTextDocument::ImageResource, QUrl(fmt.name())).value<QImage>();
            QCOMPARE(image.size(), size);
            QCOMPARE(image.pixelColor(0, 0), color);
            const auto url = QUrl(fmt.anchorHref());
            QVERIFY(url.isLocalFile());
            QVERIFY(QFileInfo(url.toLocalFile()).isFile());
        };
        QJsonObject saved;
        {
            Codex chat(folder.path(), {});
            chat.show();
            chat.activate();
            QTRY_COMPARE(chat.currentStatus(), "Codex готов.");
            auto *input = chat.findChild<QPlainTextEdit *>("codexInput");
            auto *view = chat.findChild<QTextBrowser *>("codexTranscript");
            QVERIFY(input && view);
            input->setPlainText("Нарисуй картинку");
            QTest::keyClick(input, Qt::Key_Return);
            QTRY_VERIFY(view->toPlainText().contains("недоступно"));
            QCOMPARE(chat.currentStatus(), "Codex думает");
            const auto output = images(view);
            QCOMPARE(output.size(), 5);
            verifyPreview(view, output[0], QSize(720, 360), Qt::red);
            for (const auto &fmt : output.sliced(1))
                verifyPreview(view, fmt, small.size(), Qt::blue);
            const QImage original(QUrl(output[0].anchorHref()).toLocalFile());
            QCOMPARE(original.size(), large.size());
            auto cursor = view->document()->find(QString(QChar::ObjectReplacementCharacter));
            QVERIFY(!cursor.isNull());
            cursor.setPosition(cursor.selectionStart());
            view->setTextCursor(cursor);
            view->ensureCursorVisible();
            const auto point = view->cursorRect(cursor).center() + QPoint(5, 0);
            QSignalSpy opened(&chat, &Codex::linkRequested);
            QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, point);
            QCOMPARE(opened.count(), 1);
            QCOMPARE(opened.first().first().toUrl(), QUrl(output[0].anchorHref()));
            saved = chat.state();
            QVERIFY(!QJsonDocument(saved).toJson().contains(get(folder.filePath("inline.png")).toBase64()));
        }
        QVERIFY(QFile::remove(folder.filePath("рисунок (1).png")));
        {
            Codex offline(folder.path(), saved);
            auto *view = offline.findChild<QTextBrowser *>("codexTranscript");
            QCOMPARE(images(view).size(), 5);
        }
        QVERIFY(large.save(folder.filePath("рисунок (1).png")));
        Codex history(folder.path(), {});
        QVERIFY(history.loadConversation("fixture-thread"));
        auto *view = history.findChild<QTextBrowser *>("codexTranscript");
        QTRY_VERIFY(view->toPlainText().contains("Итог"));
        const auto restored = images(view);
        QCOMPARE(restored.size(), 6);
        verifyPreview(view, restored[0], QSize(720, 360), Qt::red);
        verifyPreview(view, restored[1], small.size(), Qt::blue);
        verifyPreview(view, restored.last(), small.size(), Qt::blue);
        QVERIFY(view->toHtml().contains("https://example.test/preview.png"));
    }

    void codexThinkingIndicator() {
        const auto folder = tmp.filePath("indicator-fixture");
        QVERIFY(QDir().mkpath(folder));
        qputenv("LISTVA_CODEX_EXE", QApplication::applicationFilePath().toUtf8());
        const auto &previousTheme = Appearance::themeForBackground(qApp->palette().color(QPalette::Base));
        const auto cleanup = qScopeGuard([&] {
            qunsetenv("LISTVA_CODEX_EXE");
            Appearance::apply(previousTheme);
        });
        Codex chat(folder, {});
        chat.show();
        chat.activate();
        auto *indicator = chat.findChild<QWidget *>("codexActivityIndicator");
        QVERIFY(indicator && !indicator->isVisible());
        auto *timer = indicator->findChild<QTimer *>();
        QVERIFY(timer && !timer->isActive());
        QTRY_COMPARE(chat.currentStatus(), "Codex готов.");
        auto *input = chat.findChild<QPlainTextEdit *>("codexInput");
        input->setPlainText("Вопрос");
        QTest::keyClick(input, Qt::Key_Return);
        QTRY_COMPARE(chat.currentStatus(), "Codex думает");
        QVERIFY(indicator->isVisible() && timer->isActive());
        for (const auto &theme : Appearance::themes()) {
            Appearance::apply(theme);
            QCoreApplication::processEvents();
            const auto first = indicator->grab().toImage();
            QTRY_VERIFY_WITH_TIMEOUT(indicator->grab().toImage() != first, 2500);
            QCOMPARE(chat.currentStatus(), "Codex думает");
        }
        chat.hide();
        QVERIFY(!timer->isActive());
        chat.show();
        QVERIFY(timer->isActive());
        QPushButton *stop = nullptr;
        for (auto *button : chat.findChildren<QPushButton *>())
            if (button->text() == "Остановить")
                stop = button;
        QVERIFY(stop && stop->isEnabled());
        stop->click();
        QVERIFY(!indicator->isVisible() && !timer->isActive());
        QTRY_COMPARE(chat.currentStatus(), "Запрос остановлен.");
    }

    void chat() {
        qputenv("LISTVA_CODEX_EXE", QApplication::applicationFilePath().toUtf8());
        Codex chat(tmp.path(), {});
        chat.show();
        chat.activate();
        auto *input = chat.findChild<QPlainTextEdit *>("codexInput");
        auto *log = chat.findChild<QTextBrowser *>("codexTranscript");
        QVERIFY(input && log);
        QComboBox *model = nullptr;
        for (auto *combo : chat.findChildren<QComboBox *>())
            if (combo->accessibleName() == "Модель")
                model = combo;
        QVERIFY(model);
        QTRY_COMPARE_WITH_TIMEOUT(model->currentData().toString(), "fixture", 10000);
        auto *tray = chat.findChild<QWidget *>("codexAttachments");
        QVERIFY(tray && tray->isHidden());
        QImage screenshot(40, 20, QImage::Format_RGB32);
        screenshot.fill(Qt::blue);
        auto *clip = QApplication::clipboard();
        clip->setImage(screenshot);
        input->paste();
        QCOMPARE(chat.state()["draftImages"].toArray().size(), 1);
        QVERIFY(tray->isVisible());
        const auto draft = chat.state();
        Codex draftTab(tmp.path(), draft);
        QCOMPARE(draftTab.state()["draftImages"], draft["draftImages"]);
        QVERIFY(!draftTab.findChild<QWidget *>("codexAttachments")->isHidden());
        tray->findChild<QToolButton *>()->click();
        QVERIFY(tray->isHidden());

        const auto file = tmp.filePath("снимок.png");
        QVERIFY(screenshot.save(file));
        QMimeData drag;
        drag.setUrls({QUrl::fromLocalFile(file)});
        QDragEnterEvent enter(QPoint(2, 2), Qt::CopyAction, &drag, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(input->viewport(), &enter);
        QVERIFY(enter.isAccepted());
        QDropEvent drop(QPointF(2, 2), Qt::CopyAction, &drag, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(input->viewport(), &drop);
        QVERIFY(drop.isAccepted());
        QCOMPARE(chat.state()["draftImages"].toArray().size(), 1);

        clip->setText("Привет");
        input->paste();
        QCOMPARE(input->toPlainText(), "Привет");
        QTest::keyClick(input, Qt::Key_Return);
        QTRY_VERIFY(log->toPlainText().contains("Проверка связи"));
        QCOMPARE(chat.threadId(), "fixture-thread");
        QCOMPARE(chat.state()["messages"].toArray().size(), 2);
        QCOMPARE(chat.state()["messages"].toArray().last().toObject()["itemId"].toString(), "a");
        QCOMPARE(log->toPlainText().count("Проверка"), 1);
        const auto answer = log->document()->find("Проверка связи");
        log->setTextCursor(answer);
        QVERIFY(triggerContextAction(log, log->cursorRect(answer).center(), "Закрепить ответ"));
        QTest::keyClick(input, Qt::Key_Up);
        QCOMPARE(input->toPlainText(), "Привет");
        input->clear();
        QComboBox *access = nullptr;
        for (auto *combo : chat.findChildren<QComboBox *>())
            if (combo->accessibleName() == "Доступ")
                access = combo;
        QVERIFY(access && access->currentData().toBool());
        access->setCurrentIndex(0);
        clip->setImage(screenshot);
        input->paste();
        QTest::keyClick(input, Qt::Key_Return);
        QTRY_COMPARE(log->toPlainText().count("Проверка связи"), 2);
        QCOMPARE(chat.state()["draftImages"].toArray().size(), 0);
        QCOMPARE(log->toPlainText().count("[Изображений: 1]"), 2);
        Codex restored(tmp.path(), {{"thread", "fixture-thread"}, {"pinsVisible", true}});
        restored.show();
        restored.activate();
        auto *pins = restored.findChild<QListWidget *>("codexPinList");
        QCOMPARE(pins->count(), 1);
        QTest::mouseClick(pins->viewport(), Qt::LeftButton, Qt::NoModifier, pins->visualItemRect(pins->item(0)).center());
        auto *history = restored.findChild<QTextBrowser *>("codexTranscript");
        QVERIFY(history);
        QTRY_VERIFY(history->toPlainText().contains("Конец"));
        QVERIFY(history->toPlainText().contains("Начало"));
        QCOMPARE(restored.state()["messages"].toArray().size(), 2);
        QCOMPARE(restored.state()["messages"].toArray().last().toObject()["itemId"].toString(), "a");
        QTRY_COMPARE(history->extraSelections().size(), 1);
        QCOMPARE(history->extraSelections().first().cursor.block().next().text(), "Конец");
        qunsetenv("LISTVA_CODEX_EXE");
    }
    void quickCodexLimits() {
        qputenv("LISTVA_CODEX_EXE", QApplication::applicationFilePath().toUtf8());
        QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "Listva", "Listva C++");
        prefs.setValue("extensions/codex/enabled", true);
        const auto reset = qScopeGuard([&] {
            prefs.remove("extensions/codex");
            qunsetenv("LISTVA_CODEX_EXE");
        });
        Window window(tmp.path());
        window.show();
        auto *quick = window.findChild<QToolButton *>("quickCodexLimits");
        auto *tabs = window.findChild<QTabWidget *>("mainTabs");
        QVERIFY(quick && tabs && !quick->isHidden());
        const int before = tabs->count();
        quick->click();
        QPointer<QDialog> dialog = window.findChild<QDialog *>("codexLimits");
        QVERIFY(dialog && dialog->isVisible());
        quick->click();
        QCOMPARE(window.findChildren<QDialog *>("codexLimits").size(), 1);
        auto *reload = dialog->findChild<QPushButton *>();
        auto *status = dialog->findChild<QLabel *>("codexLimitsStatus");
        QVERIFY(status && reload);
        const auto hasLabel = [&dialog](const QString &text) {
            for (auto *label : dialog->findChildren<QLabel *>())
                if (label->text().contains(text))
                    return true;
            return false;
        };
        QTRY_VERIFY(reload->isEnabled());
        QCOMPARE(tabs->count(), before);
        QVERIFY(!window.findChild<QDialog *>("codexHistory"));
        auto bars = dialog->findChildren<QProgressBar *>();
        QCOMPARE(bars.size(), 3);
        QCOMPARE(bars[0]->value(), 37);
        QVERIFY(bars[0]->accessibleName().contains("Неделя"));
        QVERIFY(hasLabel("Использовано 37% · осталось 63%"));
        QVERIFY(hasLabel(QDateTime::fromSecsSinceEpoch(1800000000).toLocalTime().toString("dd.MM.yyyy в HH:mm")));
        QCOMPARE(bars[1]->value(), 11);
        QVERIFY(hasLabel("5 ч"));
        QCOMPARE(bars[2]->value(), 0);
        QVERIFY(hasLabel("Review"));
        reload->click();
        QTRY_VERIFY(reload->isEnabled());
        QCOMPARE(dialog->findChildren<QProgressBar *>().size(), 1);
        QVERIFY(hasLabel("Неделя") && hasLabel("Использовано 100% · осталось 0%"));
        QVERIFY(hasLabel("Время сброса неизвестно"));
        reload->click();
        QTRY_VERIFY(status->text().contains("Лимиты недоступны"));
        QVERIFY(!dialog->findChild<QProgressBar *>());
        reload->click();
        QTRY_VERIFY(status->text().contains("Не удалось"));
        QVERIFY(reload->isEnabled());
        reload->click();
        QTRY_VERIFY(hasLabel("5 ч"));
        QVERIFY(!hasLabel("Неделя"));
        reload->click();
        dialog->close();
        QTRY_VERIFY(!dialog);
        quick->click();
        dialog = window.findChild<QDialog *>("codexLimits");
        QVERIFY(dialog);
        QTRY_VERIFY(hasLabel("5 ч"));
        window.findChild<QToolButton *>("settingsButton")->click();
        auto *history = window.findChild<QToolButton *>("quickCodex");
        auto *shown = window.findChild<QCheckBox *>("showExtensioncodex");
        auto *enabled = window.findChild<QCheckBox *>("enableCodexExtension");
        QVERIFY(history && shown && enabled);
        shown->click();
        QVERIFY(quick->isHidden() && history->isHidden());
        shown->click();
        QVERIFY(!quick->isHidden() && !history->isHidden());
        enabled->click();
        QTRY_VERIFY(!dialog);
        QVERIFY(quick->isHidden() && history->isHidden());
    }

    void quickCodexHistory() {
        qputenv("LISTVA_CODEX_EXE", QApplication::applicationFilePath().toUtf8());
        QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "Listva", "Listva C++");
        prefs.setValue("extensions/codex/enabled", true);
        const auto restoreExtension = qScopeGuard([&] { prefs.remove("extensions/codex/enabled"); });
        const auto other = tmp.filePath("другой-проект");
        QVERIFY(QDir().mkpath(other));
        qputenv("CHANDA_TEST_OTHER_CHAT", other.toUtf8());
        const auto reset = qScopeGuard([] {
            qunsetenv("LISTVA_CODEX_EXE");
            qunsetenv("CHANDA_TEST_OTHER_CHAT");
        });
        const auto button = [](QWidget *parent, const QString &title) -> QPushButton * {
            for (auto *item : parent->findChildren<QPushButton *>())
                if (item->text() == title)
                    return item;
            return nullptr;
        };
        Window window(tmp.path());
        window.show();
        auto *quick = window.findChild<QToolButton *>("quickCodex");
        QVERIFY(quick && window.findChild<QToolButton *>("helpButton"));
        quick->click();
        auto *history = window.findChild<QDialog *>("codexHistory");
        QVERIFY(history);
        auto *list = history->findChild<QListWidget *>("codexHistoryList");
        auto *search = history->findChild<QLineEdit *>("codexHistorySearch");
        auto *scope = history->findChild<QComboBox *>();
        QVERIFY(list && search && scope);
        QTRY_COMPARE(list->count(), 1);
        QVERIFY(list->item(0)->text().contains("Первый чат"));
        auto *more = button(history, "Загрузить ещё");
        QVERIFY(more && more->isVisible());
        more->click();
        QTRY_COMPARE(list->count(), 2);
        scope->setCurrentIndex(1);
        QTRY_COMPARE(list->count(), 1);
        QVERIFY(list->item(0)->text().contains("Архивный чат"));
        scope->setCurrentIndex(0);
        search->setText("Другой");
        QTest::keyClick(search, Qt::Key_Return);
        QTRY_COMPARE(list->count(), 1);
        QVERIFY(list->item(0)->text().contains("Другой проект"));
        list->setCurrentRow(0);
        button(history, "Открыть")->click();
        auto *tabs = window.findChild<QTabWidget *>("mainTabs");
        auto *chat = qobject_cast<Codex *>(tabs->currentWidget());
        QVERIFY(chat);
        QCOMPARE(chat->threadId(), "other-chat");
        QCOMPARE(chat->folder(), other);
        auto *rename = chat->findChild<QPushButton *>("codexRename");
        QVERIFY(rename);
        QTRY_VERIFY(rename->isEnabled());
        rename->click();
        auto *input = chat->findChild<QInputDialog *>("codexRenameDialog");
        QVERIFY(input);
        input->setTextValue("Новое название");
        input->accept();
        QTRY_VERIFY(tabs->tabText(tabs->currentIndex()).contains("Новое название"));
    }

    void assistantChat() {
        qputenv("LISTVA_CODEX_EXE", QApplication::applicationFilePath().toUtf8());
        const auto reset = qScopeGuard([] { qunsetenv("LISTVA_CODEX_EXE"); });
        const auto folder = tmp.filePath("assistant-fixture");
        const auto stateFile = QDir(folder).filePath("chat.json");
        QPoint clipPosition;
        {
            AssistantDialog dialog(folder, nullptr);
            QVERIFY(dialog.error().isEmpty());
            AssistantDialog alreadyOpen(folder, nullptr);
            QVERIFY(!alreadyOpen.error().isEmpty());
            dialog.showChat();
            auto *chat = dialog.findChild<Codex *>();
            auto *character = dialog.findChild<QComboBox *>("assistantCharacter");
            QVERIFY(chat && character);
            QCOMPARE(character->currentText(), "Скрепка");
            QVERIFY(dialog.width() < 380 && dialog.height() < 300);
            QVERIFY(dialog.windowFlags().testFlag(Qt::FramelessWindowHint));
            AssistantMascot *mascot = nullptr;
            for (auto *widget : QApplication::topLevelWidgets())
                if (auto *clip = qobject_cast<AssistantMascot *>(widget))
                    mascot = clip;
            QVERIFY(mascot && mascot->isVisible());
            QVERIFY(mascot->windowFlags().testFlag(Qt::WindowStaysOnTopHint));
            const auto still = mascot->grab().toImage();
            QTRY_VERIFY(still != mascot->grab().toImage());
            bool animationMenuWorked = false;
            QTimer::singleShot(0, mascot, [mascot, &animationMenuWorked] {
                if (auto *menu = mascot->findChild<QMenu *>("assistantAnimations")) {
                    if (!menu->actions().isEmpty()) {
                        animationMenuWorked = menu->actions().first()->text() == "Кивнуть";
                        menu->actions().first()->trigger();
                    }
                    menu->parentWidget()->close();
                } else if (auto *outer = mascot->findChild<QMenu *>()) {
                    outer->close();
                }
            });
            const auto point = mascot->rect().center();
            QContextMenuEvent context(QContextMenuEvent::Mouse, point, mascot->mapToGlobal(point));
            QApplication::sendEvent(mascot, &context);
            QVERIFY(animationMenuWorked);
            for (const auto *combo : chat->findChildren<QComboBox *>())
                QVERIFY(combo->isHidden());
            auto *prompt = chat->findChild<QPlainTextEdit *>("codexInput");
            auto *log = chat->findChild<QTextBrowser *>("codexTranscript");
            QSignalSpy responding(chat, &Codex::respondingChanged);
            QSignalSpy typing(chat, &Codex::promptEdited);
            QTRY_COMPARE(chat->currentStatus(), "Codex готов.");
            prompt->setPlainText("Вопрос о чанда");
            QCOMPARE(typing.size(), 1);
            QTest::keyClick(prompt, Qt::Key_Return);
            QTRY_VERIFY(log->toPlainText().contains("Проверка связи"));
            QTRY_COMPARE(responding.size(), 2);
            QVERIFY(responding.at(0).at(0).toBool());
            QVERIFY(!responding.at(1).at(0).toBool());
            const auto copy = QDir(folder).filePath("conversation.jsonl");
            QTRY_COMPARE(get(copy), QByteArray("{\"fixture\":true}\n"));
            dialog.close();
            QVERIFY(!dialog.isVisible() && mascot->isVisible());
            const auto before = mascot->pos();
            const auto center = mascot->rect().center();
            const QPoint offset(-80, -55);
            const auto sendMouse = [mascot](QEvent::Type type, QPoint local, QPoint global, Qt::MouseButton button,
                                            Qt::MouseButtons buttons) {
                QMouseEvent event(type, local, global, button, buttons, Qt::NoModifier);
                QApplication::sendEvent(mascot, &event);
            };
            const auto global = mascot->mapToGlobal(center);
            sendMouse(QEvent::MouseButtonPress, center, global, Qt::LeftButton, Qt::LeftButton);
            sendMouse(QEvent::MouseMove, center + offset, global + offset, Qt::NoButton, Qt::LeftButton);
            sendMouse(QEvent::MouseButtonRelease, center, global + offset, Qt::LeftButton, Qt::NoButton);
            clipPosition = mascot->pos();
            QCOMPARE(clipPosition, before + offset);
            QVERIFY(!dialog.isVisible());
            QTest::mouseClick(mascot, Qt::LeftButton, {}, center);
            QTRY_VERIFY(dialog.isVisible());
            QCOMPARE(chat->threadId(), "assistant-thread");
            const auto paperclip = mascot->grab().toImage();
            character->setCurrentIndex(1);
            QVERIFY(mascot->isVisible());
            QCOMPARE(mascot->windowTitle(), "Эйнштейн");
            const auto professor = mascot->grab().toImage();
            QVERIFY(professor != paperclip);
            QTRY_VERIFY(professor != mascot->grab().toImage());
            const auto bubblePosition = dialog.pos();
            mascot->move(mascot->pos() - QPoint(0, 25));
            QTRY_VERIFY(bubblePosition != dialog.pos());
            clipPosition = mascot->pos();
            mascot->close();
            QVERIFY(!mascot->isVisible() && !dialog.isVisible());
            dialog.showChat();
            QVERIFY(mascot->isVisible() && dialog.isVisible());
            dialog.close();
            QCOMPARE(chat->threadId(), "assistant-thread");
        }
        const auto saved = QJsonDocument::fromJson(get(stateFile)).object();
        QCOMPARE(saved["character"].toString(), "einstein");
        QCOMPARE(saved["thread"].toString(), "assistant-thread");
        QCOMPARE(saved["clipPosition"].toArray(), (QJsonArray{clipPosition.x(), clipPosition.y()}));
        QVERIFY(saved["messages"].toArray().size() == 2);
        AssistantDialog restored(folder, nullptr);
        QVERIFY(restored.error().isEmpty());
        restored.showChat();
        auto *chat = restored.findChild<Codex *>();
        QVERIFY(chat);
        QCOMPARE(chat->threadId(), "assistant-thread");
        QCOMPARE(restored.findChild<QComboBox *>("assistantCharacter")->currentText(), "Эйнштейн");
        auto *prompt = chat->findChild<QPlainTextEdit *>("codexInput");
        auto *log = chat->findChild<QTextBrowser *>("codexTranscript");
        QTRY_VERIFY(log->toPlainText().contains("Конец"));
        prompt->setPlainText("Вопрос после перезапуска");
        QTest::keyClick(prompt, Qt::Key_Return);
        QTRY_VERIFY(log->toPlainText().contains("Проверка связи"));
        QVERIFY(!log->toPlainText().contains("Начало"));
        QCOMPARE(chat->threadId(), "assistant-thread");
    }

    void bentwireCharacters() {
        const auto folder = tmp.filePath("персонажи");
        QVERIFY(QDir().mkpath(folder));
        const QByteArray manifest = R"toml(
format = 1
family = "office97"
[character]
canvas = [40, 40]
[[character.info]]
lang = "en"
name = "Fixture"
[[sheets]]
id = "a"
file = "sheets/a.png"
cell = [4, 4]
count = 2
[poses]
0 = [["a:0", 0, 0, 40, 40]]
1 = [["a:1", 0, 0, 40, 40]]
[office97]
rest_pose = 0
[states]
Showing = ["Appear"]
[[animations]]
name = "Appear"
frames = [
  { ms = 100, pose = 0, branch = [[2, 32768]] },
  { ms = 100, pose = 0 },
  { ms = 100, pose = 1 },
]
)toml";
        QImage sheet(8, 4, QImage::Format_ARGB32);
        sheet.fill(Qt::red);
        QPainter color(&sheet);
        color.fillRect(4, 0, 4, 4, Qt::blue);
        color.end();
        QByteArray image;
        QBuffer buffer(&image);
        QVERIFY(buffer.open(QIODevice::WriteOnly));
        QVERIFY(sheet.save(&buffer, "PNG"));

        mz_zip_archive writer{};
        QVERIFY(mz_zip_writer_init_heap(&writer, 0, 0));
        const auto zipGuard = qScopeGuard([&writer] { mz_zip_writer_end(&writer); });
        QVERIFY(mz_zip_writer_add_mem(&writer, "character.toml", manifest.constData(), manifest.size(), 0));
        QVERIFY(mz_zip_writer_add_mem(&writer, "sheets/a.png", image.constData(), image.size(), 0));
        void *bytes = nullptr;
        size_t length = 0;
        QVERIFY(mz_zip_writer_finalize_heap_archive(&writer, &bytes, &length));
        const auto dataGuard = qScopeGuard([bytes] { mz_free(bytes); });
        const auto path = QDir(folder).filePath("fixture.bwc");
        QVERIFY(put(path, QByteArray(static_cast<const char *>(bytes), length)));
        QVERIFY(put(QDir(folder).filePath("broken.bwc"), "not a ZIP"));
        QCOMPARE(BentwireCharacter::scan(folder).size(), 1);
        QVERIFY(!BentwireCharacter::load(QDir(folder).filePath("broken.bwc")));
        QVERIFY(Files::archiveMember(path, "character.toml", 8).isEmpty());

        auto character = BentwireCharacter::load(path);
        QVERIFY(character);
        character->play(BentwireCharacter::Action::Show, 0);
        QImage frame(40, 40, QImage::Format_ARGB32);
        const auto colorAt = [&](qint64 time) {
            frame.fill(Qt::transparent);
            QPainter painter(&frame);
            character->draw(painter, QRectF(frame.rect()), time);
            painter.end();
            return frame.pixelColor(20, 20);
        };
        QCOMPARE(colorAt(0), QColor(Qt::red));
        QCOMPARE(colorAt(100), QColor(Qt::blue));
        QCOMPARE(colorAt(200), QColor(Qt::red));
        QCOMPARE(character->animationNames(), QStringList{"Appear"});
        character->playNamed("Appear", 500);
        QVERIFY(character->playingManually());
        character->play(BentwireCharacter::Action::Think, 510);
        QCOMPARE(colorAt(600), QColor(Qt::blue));
        character->stopManual(601);
        QVERIFY(!character->playingManually());
    }

    void extensionPanel() {
        QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "Listva", "Listva C++");
        prefs.remove("sidebar");
        prefs.remove("extensions");
        prefs.remove("navigationVisible");
        const auto cleanup = qScopeGuard([&] {
            prefs.remove("sidebar");
            prefs.remove("extensions");
        });
        Window window(tmp.path());
        window.show();
        const QStringList names{"sectionQuick", "sectionFavorites", "sectionExtensions"};
        for (const auto &name : names) {
            auto *heading = window.findChild<QToolButton *>(name);
            QVERIFY(heading && heading->isChecked());
            heading->click();
            QVERIFY(!heading->isChecked());
        }
        window.findChild<QToolButton *>("sectionExtensions")->click();
        window.findChild<QToolButton *>("settingsButton")->click();
        auto *pages = window.findChild<QTabWidget *>("settingsTabs");
        QVERIFY(pages);
        QCOMPARE(pages->tabText(1), "Расширения");
        pages->setCurrentIndex(1);
        auto *performance = pages->findChild<QCheckBox *>("enablePerformanceWidget");
        auto *shown = pages->findChild<QCheckBox *>("showExtensionperformance");
        auto *widget = window.findChild<QWidget *>("performanceWidget");
        QVERIFY(performance && shown && widget && shown->isChecked());
        performance->setChecked(true);
        QVERIFY(widget->isVisible());
        shown->click();
        QVERIFY(performance->isChecked() && !widget->isVisible());
        window.findChild<QDialog *>("appSettings")->close();
        window.findChild<QToolButton *>("sectionExtensions")->click();
        window.close();
        Window reopened(tmp.path());
        for (const auto &name : names)
            QVERIFY(!reopened.findChild<QToolButton *>(name)->isChecked());
        reopened.findChild<QToolButton *>("settingsButton")->click();
        QVERIFY(reopened.findChild<QCheckBox *>("enablePerformanceWidget")->isChecked());
        QVERIFY(!reopened.findChild<QCheckBox *>("showExtensionperformance")->isChecked());
        reopened.findChild<QCheckBox *>("enablePerformanceWidget")->click();
    }

#ifdef CHANDA_WEB_BROWSER
    void webBrowserSettings() {
        QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "Listva", "Listva C++");
        prefs.remove("web");
        const bool chromium = qEnvironmentVariableIsSet("CHANDA_CHECK_CHROMIUM");
        const auto capture = tmp.filePath("web-context.json");
        if (chromium) {
            prefs.setValue("extensions/codex/enabled", true);
            qputenv("LISTVA_CODEX_EXE", QApplication::applicationFilePath().toLocal8Bit());
            qputenv("CHANDA_TEST_CONTEXT_CAPTURE", capture.toLocal8Bit());
        }
        const auto cleanup = qScopeGuard([&] {
            prefs.remove("web");
            if (chromium) {
                prefs.remove("extensions/codex/enabled");
                qunsetenv("LISTVA_CODEX_EXE");
                qunsetenv("CHANDA_TEST_CONTEXT_CAPTURE");
            }
        });
        Window window(tmp.path());
        window.show();
        auto *quickWeb = window.findChild<QToolButton *>("quickWeb");
        QVERIFY(quickWeb && quickWeb->isHidden());
        auto *settingsButton = window.findChild<QToolButton *>("settingsButton");
        settingsButton->click();
        auto *settings = window.findChild<QDialog *>("appSettings");
        QVERIFY(settings);
        auto *option = settings->findChild<QCheckBox *>("enableWebBrowser");
        auto *status = settings->findChild<QLabel *>("webInstallStatus");
        QVERIFY(option && status && !option->isChecked());
        if (!chromium)
            return;

        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QPointer<QTcpSocket> slowTransfer;
        connect(&server, &QTcpServer::newConnection, this, [&] {
            auto *connection = server.nextPendingConnection();
            connect(connection, &QTcpSocket::readyRead, connection, [connection, &slowTransfer] {
                if (!connection->canReadLine())
                    return;
                const auto request = connection->readLine();
                if (request.startsWith("GET /slow")) {
                    slowTransfer = connection;
                    connection->write("HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\n"
                                      "Content-Disposition: attachment; filename=stream.bin\r\n"
                                      "Content-Length: 8196\r\nConnection: close\r\n\r\n");
                    connection->write(QByteArray(8192, 'x'));
                    return;
                }
                if (request.startsWith("GET /export")) {
                    connection->write("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nConnection: close\r\n\r\n"
                                      "<a id='save' download='export.txt'>Download</a><script>"
                                      "save.href = URL.createObjectURL(new Blob(['exported text'])); save.click();</script>");
                    connection->disconnectFromHost();
                    return;
                }
                if (request.startsWith("GET /attachment")) {
                    connection->write("HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\n"
                                      "Content-Disposition: attachment; filename=report.bin\r\n"
                                      "Content-Length: 5\r\nConnection: close\r\n\r\n");
                    connection->write("a\0b\r\n", 5);
                    connection->disconnectFromHost();
                    return;
                }
                const bool second = request.startsWith("GET /two");
                const QByteArray title = second ? "Second page" : "First page";
                const QByteArray page = "<!doctype html><title>Loading</title><script>document.title='" + title +
                    "';</script><main>WebEngine check</main><p hidden>hidden-test</p>"
                    "<input type='password' value='password-test'>";
                connection->write("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nConnection: close\r\nContent-Length: " +
                                  QByteArray::number(page.size()) + "\r\n\r\n" + page);
                connection->disconnectFromHost();
            });
        });
        option->click();
        QTRY_VERIFY_WITH_TIMEOUT(status->text() == "Браузер установлен." || status->text().startsWith("Не удалось") ||
                                 status->text().startsWith("Скачивание браузера прервалось"), 240000);
        QVERIFY2(status->text() == "Браузер установлен.", qPrintable(status->text()));
        auto *tabs = window.findChild<QTabWidget *>("mainTabs");
        QVERIFY(tabs && !window.findChild<QWidget *>("webContent"));
        auto *files = qobject_cast<Browser *>(tabs->currentWidget());
        QVERIFY(files);
        settings->close();
        QTRY_VERIFY(quickWeb->isVisible());
        quickWeb->click();
        auto *tab = tabs->currentWidget();
        QVERIFY2(tab->objectName() == "webPage", qPrintable(window.statusBar()->currentMessage()));
        auto *content = tab->findChild<QWidget *>("webContent");
        auto *address = tab->findChild<QLineEdit *>("webAddress");
        QVERIFY(content && address);
        const auto navigate = [address, &server](const QString &path) {
            address->setText(QString("http://127.0.0.1:%1/%2").arg(server.serverPort()).arg(path));
            QTest::keyClick(address, Qt::Key_Return);
        };
        navigate("one");
        QTRY_COMPARE_WITH_TIMEOUT(content->property("title").toString(), "First page", 15000);
        QTRY_COMPARE(tabs->tabText(tabs->indexOf(tab)), "First page");
        navigate("two");
        QTRY_COMPARE_WITH_TIMEOUT(content->property("title").toString(), "Second page", 15000);
        for (auto *button : tab->findChildren<QToolButton *>())
            if (button->accessibleName() == "Назад")
                button->click();
        QTRY_COMPARE_WITH_TIMEOUT(content->property("title").toString(), "First page", 15000);
        const auto count = tabs->count();
        const auto fileIndex = tabs->indexOf(files);
        tabs->setCurrentWidget(files);
        auto *fileAddress = files->findChild<QLineEdit *>("address");
        QVERIFY(fileAddress);
        fileAddress->setText(QString("http://127.0.0.1:%1/two?secret=query-test").arg(server.serverPort()));
        QTest::keyClick(fileAddress, Qt::Key_Return);
        QCOMPARE(tabs->count(), count);
        QCOMPARE(tabs->currentIndex(), fileIndex);
        QCOMPARE(tabs->currentWidget()->objectName(), "webPage");
        QTRY_COMPARE_WITH_TIMEOUT(tabs->tabText(fileIndex), "Second page", 15000);
        auto *converted = tabs->currentWidget();
        auto *source = converted->findChild<QToolButton *>("sourceCodexButton");
        QTRY_VERIFY(source && source->isVisible() && source->isEnabled());
        source->click();
        QTRY_VERIFY(qobject_cast<Codex *>(tabs->currentWidget()));
        submitSource(qobject_cast<Codex *>(tabs->currentWidget()), capture);
        const auto payload = QJsonDocument::fromJson(get(capture)).object();
        const auto items = payload["input"].toArray();
        QVERIFY(payload["rules"].toBool());
        QCOMPARE(items.size(), 2);
        const auto context = items.first().toObject()["text"].toString();
        QVERIFY(context.contains("Second page") && context.contains("WebEngine check"));
        QVERIFY(!context.contains("password-test") && !context.contains("hidden-test") && !context.contains("query-test"));
        QCOMPARE(items.last().toObject()["text"].toString(), "Вопрос по источнику");
        auto *sourceChat = qobject_cast<Codex *>(tabs->currentWidget());
        const int beforeLink = tabs->count();
        sourceChat->linkRequested(QUrl(QString("http://127.0.0.1:%1/one").arg(server.serverPort())), false);
        QCOMPARE(tabs->count(), beforeLink + 1);
        QTRY_COMPARE_WITH_TIMEOUT(tabs->tabText(tabs->currentIndex()), "First page", 15000);
        tabs->tabCloseRequested(tabs->currentIndex());
        QCOMPARE(tabs->currentWidget(), sourceChat);
        tabs->tabCloseRequested(tabs->currentIndex());
        QCOMPARE(tabs->currentWidget(), converted);
        tabs->setCurrentWidget(tab);
        const auto saved = tmp.filePath("Скачанный файл.bin");
        const auto cancelled = tmp.filePath("Отмена.bin");
        const auto exported = tmp.filePath("Экспорт.txt");
        int prompts = 0;
        QString suggested;
        QTimer answer;
        connect(&answer, &QTimer::timeout, &window, [&] {
            auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            suggested = QFileInfo(dialog->selectedFiles().value(0)).fileName();
            if (++prompts != 2) {
                const auto target = prompts == 1 ? saved : prompts == 3 ? exported : tmp.filePath("stream.bin");
                dialog->setDirectory(tmp.path());
                auto *name = dialog->findChild<QLineEdit *>("fileNameEdit");
                if (!name) {
                    dialog->reject();
                    QFAIL("Missing filename field");
                }
                name->setText(QFileInfo(target).fileName());
                QMetaObject::invokeMethod(dialog, "accept");
            } else {
                dialog->selectFile(cancelled);
                dialog->reject();
            }
        });
        answer.start(50);
        navigate("attachment");
        QTRY_COMPARE_WITH_TIMEOUT(prompts, 1, 15000);
        QTRY_COMPARE_WITH_TIMEOUT(get(saved), QByteArray("a\0b\r\n", 5), 15000);
        QCOMPARE(suggested, "report.bin");
        auto *historyButton = tab->findChild<QToolButton *>("webDownloadsButton");
        QVERIFY(historyButton);
        historyButton->click();
        auto *history = tabs->currentWidget();
        QCOMPARE(history->objectName(), "downloadsTab");
        auto *records = history->findChild<QTreeWidget *>();
        QVERIFY(records);
        QTRY_COMPARE(records->topLevelItemCount(), 1);
        QTRY_COMPARE(records->topLevelItem(0)->text(2), "Сохранено");
        QCOMPARE(records->topLevelItem(0)->text(0), QFileInfo(saved).fileName());
        QCOMPARE(records->topLevelItem(0)->text(1), QDir::toNativeSeparators(tmp.path()));
        records->setCurrentItem(records->topLevelItem(0));
        history->findChild<QPushButton *>("revealDownload")->click();
        auto *folder = qobject_cast<Browser *>(tabs->currentWidget());
        QVERIFY(folder);
        QCOMPARE(folder->folder(), tmp.path());
        QTRY_VERIFY(folder->state()["selected"].toArray().contains(saved));
        tabs->setCurrentWidget(converted);
        converted->findChild<QToolButton *>("webDownloadsButton")->click();
        QCOMPARE(tabs->currentWidget(), history);
        tabs->tabCloseRequested(tabs->currentIndex());
        tabs->setCurrentWidget(tab);
        navigate("attachment?cancel");
        QTRY_COMPARE_WITH_TIMEOUT(prompts, 2, 15000);
        QVERIFY(!QFileInfo::exists(cancelled));
        navigate("export");
        QTRY_COMPARE_WITH_TIMEOUT(get(exported), QByteArray("exported text"), 15000);
        QCOMPARE(suggested, "export.txt");
        historyButton->click();
        QCOMPARE(tabs->currentWidget(), history);
        QTRY_COMPARE(records->topLevelItemCount(), 2);
        QTRY_COMPARE(records->topLevelItem(0)->text(2), "Сохранено");
        tabs->setCurrentWidget(tab);
        navigate("slow");
        QTRY_COMPARE_WITH_TIMEOUT(prompts, 4, 15000);
        QTRY_COMPARE(records->topLevelItemCount(), 3);
        tabs->tabCloseRequested(tabs->indexOf(tab));
        QTest::qWait(50);
        QVERIFY(slowTransfer);
        slowTransfer->write("done");
        slowTransfer->disconnectFromHost();
        QTRY_COMPARE_WITH_TIMEOUT(records->topLevelItem(0)->text(2), "Сохранено", 15000);
        QCOMPARE(get(tmp.filePath("stream.bin")), QByteArray(8192, 'x') + "done");
        answer.stop();
        Window reopened(tmp.path());
        auto *restored = reopened.findChild<QWidget *>("downloadsTab")->findChild<QTreeWidget *>();
        QCOMPARE(restored->topLevelItemCount(), 3);
        QCOMPARE(restored->topLevelItem(0)->text(0), "stream.bin");
        settingsButton->click();
        option = window.findChild<QCheckBox *>("enableWebBrowser");
        QVERIFY(option && option->isChecked());
        option->click();
        QVERIFY(quickWeb->isHidden());
        QVERIFY(tabs->indexOf(tab) < 0);
        QVERIFY(tabs->indexOf(files) >= 0);
        option->click();
        QCOMPARE(window.findChild<QLabel *>("webInstallStatus")->text(), "Браузер установлен.");
    }
#endif

#ifdef CHANDA_PDF_VIEWER
    void pdfReaderAndCodex() {
#ifdef Q_OS_WIN
        const auto font = QFontDatabase::addApplicationFont(QDir(qEnvironmentVariable("SystemRoot")).filePath("Fonts/arial.ttf"));
        QVERIFY(font >= 0);
        const auto restoreFont = qScopeGuard([font] { QFontDatabase::removeApplicationFont(font); });
#endif
        QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "Listva", "Listva C++");
        prefs.remove("tabs");
        prefs.setValue("extensions/codex/enabled", true);
        qputenv("LISTVA_CODEX_EXE", QApplication::applicationFilePath().toLocal8Bit());
        const auto cleanup = qScopeGuard([&] {
            qunsetenv("LISTVA_CODEX_EXE");
            qunsetenv("CHANDA_TEST_CONTEXT_CAPTURE");
            prefs.remove("extensions/codex/enabled");
        });
        const auto pdf = tmp.filePath("Документ.pdf");
        {
            QPdfWriter writer(pdf);
            writer.setResolution(96);
            QPainter painter(&writer);
            painter.setFont(QFont("Arial", 24));
            painter.drawText(100, 100, "Selectable PDF text");
            QVERIFY(writer.newPage());
            painter.drawText(100, 100, "Next page text");
        }
        const auto scanned = tmp.filePath("Скан.pdf");
        {
            QPdfWriter writer(scanned);
            writer.setResolution(96);
            QPainter painter(&writer);
            painter.fillRect(100, 100, 250, 400, Qt::darkBlue);
        }
        Window window(tmp.path());
        window.show();
        auto *tabs = window.findChild<QTabWidget *>("mainTabs");
        auto *origin = qobject_cast<Browser *>(tabs->currentWidget());
        QVERIFY(origin);
        const auto checkDocument = [&](const QString &file, const QString &capture, bool image) {
            qputenv("CHANDA_TEST_CONTEXT_CAPTURE", capture.toLocal8Bit());
            auto *address = origin->findChild<QLineEdit *>("address");
            QVERIFY(address);
            address->setText(file);
            QTest::keyClick(address, Qt::Key_Return);
            auto *pdfTab = tabs->currentWidget();
            QCOMPARE(pdfTab->objectName(), "pdfTab");
            QVERIFY(pdfTab->findChild<QWidget *>("pdfView")->isVisible());
            auto *codex = pdfTab->findChild<QToolButton *>("sourceCodexButton");
            QVERIFY(codex && codex->isVisible() && codex->isEnabled());
            codex->click();
            QTRY_VERIFY(qobject_cast<Codex *>(tabs->currentWidget()));
            submitSource(qobject_cast<Codex *>(tabs->currentWidget()), capture);
            const auto payload = QJsonDocument::fromJson(get(capture)).object();
            QVERIFY(payload["rules"].toBool());
            QCOMPARE(payload["image"].toBool(), image);
            const auto items = payload["input"].toArray();
            QCOMPARE(items.size(), image ? 3 : 2);
            const auto context = items.first().toObject()["text"].toString();
            QVERIFY(context.contains(QFileInfo(file).fileName()));
            if (!image) {
                QVERIFY(context.contains("Selectable PDF text"));
                QVERIFY(context.contains("Next page text"));
            }
            tabs->tabCloseRequested(tabs->currentIndex());
            QCOMPARE(tabs->currentWidget(), pdfTab);
            tabs->tabCloseRequested(tabs->currentIndex());
            QCOMPARE(tabs->currentWidget(), origin);
        };
        checkDocument(pdf, tmp.filePath("pdf-text-context.json"), false);
        checkDocument(scanned, tmp.filePath("pdf-scan-context.json"), true);
    }
#endif

#ifdef CHANDA_MEDIA_PLAYER
    void optionalMediaPlayback() {
        if (!qEnvironmentVariableIsSet("CHANDA_CHECK_MEDIA"))
            QSKIP("Optional media player check");
        QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "Listva", "Listva C++");
        prefs.remove("extensions/player");
        prefs.remove("sidebar");
        Window window(tmp.path());
        window.show();
        window.findChild<QToolButton *>("settingsButton")->click();
        auto *settings = window.findChild<QDialog *>("appSettings");
        QVERIFY(settings);
        auto *enable = settings->findChild<QCheckBox *>("enableMediaPlayer");
        auto *button = window.findChild<QToolButton *>("quickPlayer");
        QVERIFY(enable && button && !enable->isChecked() && button->isHidden());
        enable->click();
#ifdef Q_OS_WIN
        auto *label = settings->findChild<QLabel *>("playerInstallStatus");
        QVERIFY(label);
        QTRY_VERIFY_WITH_TIMEOUT(label->text() == "Плеер установлен." || label->text().startsWith("Не удалось") ||
                                 label->text().startsWith("Загрузка прервалась") || label->text().startsWith("Контрольная сумма"), 180000);
        QVERIFY2(label->text() == "Плеер установлен.", qPrintable(label->text()));
#endif
        settings->close();
        auto *tabs = window.findChild<QTabWidget *>("mainTabs");
        auto *origin = qobject_cast<Browser *>(tabs->currentWidget());
        QVERIFY(origin);

        constexpr quint32 audioLength = 48000;
        QByteArray wav;
        QDataStream stream(&wav, QIODevice::WriteOnly);
        stream.setByteOrder(QDataStream::LittleEndian);
        stream.writeRawData("RIFF", 4);
        stream << quint32(audioLength + 36);
        stream.writeRawData("WAVEfmt ", 8);
        stream << quint32(16) << quint16(1) << quint16(1) << quint32(8000) << quint32(16000) << quint16(2) << quint16(16);
        stream.writeRawData("data", 4);
        stream << audioLength;
        wav.append(QByteArray(audioLength, '\0'));
        const auto audio = tmp.filePath("sample.wav");
        QVERIFY(put(audio, wav));
        const auto other = tmp.filePath("Второй.wav");
        QVERIFY(put(other, wav));
        QImage art(40, 40, QImage::Format_RGB32);
        art.fill(Qt::darkBlue);
        QVERIFY(art.save(tmp.filePath("cover.png")));
        button->click();
        auto *playlistPage = tabs->currentWidget();
        auto *playlist = playlistPage->findChild<QListWidget *>("mediaPlaylist");
        QVERIFY(playlist && playlist->count() == 0);
        const auto tabCount = tabs->count();
        tabs->setCurrentWidget(origin);
        auto *fileList = origin->findChild<QTableView *>("fileList");
        QVERIFY(fileList);
        const auto doubleClickFile = [fileList](const QString &path) {
            const auto matches = [&] {
                return fileList->model()->match(fileList->model()->index(0, 0), Qt::DisplayRole,
                    QFileInfo(path).fileName(), 1, Qt::MatchExactly);
            };
            QTRY_VERIFY(!matches().isEmpty());
            const auto index = matches().first();
            fileList->scrollTo(index);
            const auto point = fileList->visualRect(index).center();
            QTest::mouseClick(fileList->viewport(), Qt::LeftButton, Qt::NoModifier, point);
            QTest::mouseDClick(fileList->viewport(), Qt::LeftButton, Qt::NoModifier, point);
        };
        doubleClickFile(audio);
        doubleClickFile(other);
        QCOMPARE(tabs->currentWidget(), origin);
        QCOMPARE(tabs->count(), tabCount);
        QCOMPARE(playlist->count(), 2);
        auto *backend = playlistPage->findChild<QObject *>("mediaPlayback");
        QVERIFY(backend);
        QCOMPARE(backend->property("source").toUrl().toLocalFile(), audio);
        button->click();
        QCOMPARE(tabs->currentWidget(), playlistPage);
        QTRY_VERIFY(playlistPage->findChild<QLabel *>("mediaCover")->isVisible());
        QTRY_COMPARE_WITH_TIMEOUT(backend->property("source").toUrl().toLocalFile(), other, 10000);
        playlist->setCurrentRow(0);
        auto *remove = playlistPage->findChild<QToolButton *>("removeTrack");
        remove->click();
        QCOMPARE(playlist->count(), 1);
        QCOMPARE(backend->property("source").toUrl().toLocalFile(), other);
        playlist->setCurrentRow(0);
        remove->click();
        QCOMPARE(playlist->count(), 0);
        QVERIFY(backend->property("source").toUrl().isEmpty());
        QVERIFY(QFileInfo::exists(audio) && QFileInfo::exists(other));
        QVERIFY(!remove->icon().isNull() && !remove->toolTip().isEmpty());
        tabs->setCurrentWidget(origin);
        fileList->clearSelection();
        QModelIndexList tracks;
        for (const auto &file : {audio, other}) {
            const auto matches = fileList->model()->match(fileList->model()->index(0, 0), Qt::DisplayRole,
                QFileInfo(file).fileName(), 1, Qt::MatchExactly);
            QVERIFY(!matches.isEmpty());
            tracks.append(matches.first());
            fileList->selectionModel()->select(matches.first(), QItemSelectionModel::Select | QItemSelectionModel::Rows);
        }
        QVERIFY(triggerContextAction(fileList, fileList->visualRect(tracks.first()).center(), "Добавить в плей-лист"));
        QCOMPARE(playlist->count(), 2);
        QCOMPARE(tabs->currentWidget(), origin);
        button->click();
        std::unique_ptr<QMimeData> dragged(fileList->model()->mimeData(tracks));
        QDragEnterEvent enter(QPoint(2, 2), Qt::CopyAction, dragged.get(), Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(playlist->viewport(), &enter);
        QVERIFY(enter.isAccepted());
        QDropEvent drop(QPointF(2, 2), Qt::CopyAction, dragged.get(), Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(playlist->viewport(), &drop);
        QVERIFY(drop.isAccepted());
        QCOMPARE(playlist->count(), 4);
        tabs->tabCloseRequested(tabs->currentIndex());
        QCOMPARE(tabs->currentWidget(), origin);
        const auto verify = [&](const QString &file, const char *property) {
            QVERIFY(window.openMedia(file, origin));
            auto *page = tabs->currentWidget();
            QVERIFY2(page->objectName() == "mediaPage", qPrintable(window.statusBar()->currentMessage()));
            auto *player = page->findChild<QObject *>("mediaPlayback");
            QVERIFY(player);
            QTRY_VERIFY_WITH_TIMEOUT(player->property(property).toBool(), 15000);
            QTRY_VERIFY_WITH_TIMEOUT(player->property("position").toLongLong() > 0, 15000);
            tabs->tabCloseRequested(tabs->currentIndex());
            QCOMPARE(tabs->currentWidget(), origin);
        };
        verify(audio, "hasAudio");
        if (const auto tagged = qEnvironmentVariable("CHANDA_CHECK_MEDIA_COVER"); !tagged.isEmpty()) {
            QVERIFY(window.openMedia(tagged, origin));
            auto *page = tabs->currentWidget();
            auto *cover = page->findChild<QLabel *>("mediaCover");
            QVERIFY(cover);
            QTRY_VERIFY_WITH_TIMEOUT(cover->isVisible() && !cover->pixmap().isNull(), 10000);
            const auto labels = page->findChildren<QLabel *>();
            QVERIFY(std::any_of(labels.begin(), labels.end(), [](const QLabel *label) {
                return label->text() == "Test Track · Test Artist · Test Album";
            }));
            tabs->tabCloseRequested(tabs->currentIndex());
        }
        if (const auto video = qEnvironmentVariable("CHANDA_CHECK_MEDIA_VIDEO"); !video.isEmpty())
            verify(video, "hasVideo");
    }

#ifdef Q_OS_WIN
    void optionalCodexPackage() {
        if (!qEnvironmentVariableIsSet("CHANDA_CHECK_CODEX_PACKAGE"))
            QSKIP("Optional check against the downloadable Codex CLI");
        ExtensionPackage package(ExtensionPackage::Kind::Codex, this);
        package.start();
        QTRY_VERIFY_WITH_TIMEOUT(!package.busy(), 240000);
        QVERIFY2(package.ready(), qPrintable(package.message()));
        QProcess codex;
        codex.start(ExtensionPackage::codexExecutable(), {"--version"});
        QVERIFY(codex.waitForFinished(15000));
        QCOMPARE(codex.exitCode(), 0);
        QVERIFY(codex.readAllStandardOutput().contains("0.174.0"));
    }
#endif
#endif

    void installedCodexLimits() {
        if (!qEnvironmentVariableIsSet("LISTVA_CHECK_INSTALLED_CODEX"))
            QSKIP("Optional check against the installed Codex account");
        Codex client(QDir::homePath(), {}, nullptr, Codex::Mode::History);
        client.showLimits();
        auto *dialog = client.findChild<QDialog *>("codexLimits");
        QVERIFY(dialog && dialog->isVisible());
        QTRY_VERIFY_WITH_TIMEOUT(dialog->findChild<QProgressBar *>(), 25000);
        QVERIFY(dialog->findChild<QProgressBar *>()->isVisible());
    }

    void installedCodex() {
        if (!qEnvironmentVariableIsSet("LISTVA_CHECK_INSTALLED_CODEX"))
            QSKIP("Optional check against the installed Codex account");
        Codex chat(tmp.path(), {});
        chat.activate();
        QComboBox *model = nullptr;
        for (auto *combo : chat.findChildren<QComboBox *>())
            if (combo->accessibleName() == "Модель")
                model = combo;
        QVERIFY(model);
        QTRY_VERIFY_WITH_TIMEOUT(model->count() > 0, 35000);
    }
};

int main(int argc, char **argv) {
    if (argc == 2 && QByteArray(argv[1]) == "app-server")
        return mockServer();
#ifdef CHANDA_WEB_BROWSER
    QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
#endif
    QApplication app(argc, argv);
    Checks checks;
    return QTest::qExec(&checks, argc, argv);
}
#include "check.moc"
