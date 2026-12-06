#include "assistant.hpp"
#include "assistant_mascot.hpp"
#include "codex.hpp"

#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QCoreApplication>
#include <QFile>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimer>
#include <QWindow>

namespace {
class Portrait final : public QWidget {
public:
    explicit Portrait(QWidget *parent) : QWidget(parent) {
        setFixedSize(72, 72);
        setCursor(Qt::OpenHandCursor);
        setToolTip("Перетащите персонажа, чтобы переместить окно");
    }

    void setProfessor(bool selected) {
        professor = selected;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.translate(4, 4);
        p.setPen(Qt::NoPen);
        p.setBrush(professor ? QColor("#efcfac") : QColor("#ddd9ee"));
        p.drawRoundedRect(QRectF(0, 0, 64, 64), 20, 20);
        if (professor)
            drawProfessor(p);
        else
            AssistantMascot::drawPortrait(p, QRectF(2, 1, 60, 62));
    }

    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() != Qt::LeftButton)
            return;
        dragOffset = event->globalPosition().toPoint() - window()->frameGeometry().topLeft();
        auto *handle = window()->windowHandle();
        dragging = !handle || !handle->startSystemMove();
    }

    void mouseMoveEvent(QMouseEvent *event) override {
        if (dragging && (event->buttons() & Qt::LeftButton))
            window()->move(event->globalPosition().toPoint() - dragOffset);
    }

    void mouseReleaseEvent(QMouseEvent *) override { dragging = false; }

private:
    static void drawProfessor(QPainter &p) {
        QPainterPath hair(QPointF(13, 30));
        hair.cubicTo(6, 25, 17, 18, 12, 12);
        hair.cubicTo(20, 17, 18, 5, 26, 9);
        hair.cubicTo(32, 3, 35, 10, 40, 7);
        hair.cubicTo(41, 15, 54, 9, 51, 19);
        hair.cubicTo(59, 23, 57, 34, 47, 39);
        hair.lineTo(16, 39);
        hair.closeSubpath();
        p.setBrush(QColor("#faf1e7"));
        p.drawPath(hair);
        p.setBrush(QColor("#654b75"));
        p.drawRoundedRect(QRectF(15, 43, 35, 14), 7, 7);
        p.setBrush(QColor("#ab673e"));
        p.drawEllipse(QRectF(19, 17, 28, 33));
        p.setBrush(QColor("#fbefdf"));
        p.drawEllipse(QRectF(23, 26, 9, 8));
        p.drawEllipse(QRectF(35, 26, 9, 8));
        p.setBrush(QColor("#30262c"));
        p.drawEllipse(QRectF(27, 28, 3, 4));
        p.drawEllipse(QRectF(39, 28, 3, 4));
        p.setBrush(QColor("#faf1e7"));
        p.drawEllipse(QRectF(23, 36, 12, 5));
        p.drawEllipse(QRectF(32, 36, 12, 5));
    }

    QPoint dragOffset;
    bool dragging = false, professor = false;
};
} // namespace

QString AssistantDialog::workspace() {
    for (QDir candidate : {QDir(QCoreApplication::applicationDirPath()), QDir::current()}) {
        do {
            if (candidate.exists("aiassist/README.md") && candidate.exists("src/codex.cpp"))
                return candidate.filePath("aiassist");
        } while (candidate.cdUp());
    }
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath("aiassist");
}

bool AssistantDialog::ownsThread(const QString &folder, const QString &id) {
    const auto path = workspace();
    if (id.isEmpty() || QDir(folder) != QDir(path))
        return false;
    QFile file(QDir(path).filePath("chat.json"));
    return file.open(QIODevice::ReadOnly) &&
        QJsonDocument::fromJson(file.readAll()).object()["thread"].toString() == id;
}

AssistantDialog::AssistantDialog(const QString &folder, QWidget *parent)
    : QDialog(parent, Qt::Tool), directory(folder), lock(directory.filePath("chat.lock")) {
    if (!QDir().mkpath(directory.absolutePath())) {
        openingError = "Не удалось создать папку помощника: " + directory.absolutePath();
        return;
    }
    lock.setStaleLockTime(0);
    if (!lock.tryLock()) {
        openingError = lock.error() == QLockFile::LockFailedError ? "Помощник уже открыт в другом окне чанды." :
            "Не удалось открыть хранилище помощника: " + directory.absolutePath();
        return;
    }
    setObjectName("aiAssistant");
    setWindowTitle("Помощь чанды");
    resize(620, 550);
    auto *layout = new QVBoxLayout(this);
    auto *header = new QHBoxLayout;
    auto *portrait = new Portrait(this);
    header->addWidget(portrait);
    character = new QComboBox(this);
    character->setObjectName("assistantCharacter");
    character->setAccessibleName("Персонаж помощника");
    character->addItem("Скрепка", "clip");
    character->addItem("Эйнштейн", "einstein");
    header->addWidget(character);
    showClip = new QCheckBox("Скрепка на экране", this);
    showClip->setObjectName("showAssistantMascot");
    header->addWidget(showClip);
    header->addStretch();
    layout->addLayout(header);
    warning = new QLabel(this);
    warning->setTextFormat(Qt::PlainText);
    warning->setWordWrap(true);
    warning->hide();
    layout->addWidget(warning);

    QJsonObject saved;
    QFile file(directory.filePath("chat.json"));
    if (file.exists()) {
        QJsonParseError parse;
        if (file.open(QIODevice::ReadOnly))
            saved = QJsonDocument::fromJson(file.readAll(), &parse).object();
        if (saved.isEmpty()) {
            openingError = "Не удалось прочитать сохранённый чат помощника: " + file.fileName();
            return;
        }
    }
    character->setCurrentIndex(qMax(0, character->findData(saved["character"].toString())));
    portrait->setProfessor(character->currentIndex() == 1);
    showClip->setVisible(character->currentIndex() == 0);
    showClip->setChecked(saved["showClip"].toBool(true));
    restoreGeometry(QByteArray::fromBase64(saved["geometry"].toString().toLatin1()));
    chat = new Codex(directory.absolutePath(), saved, this, Codex::Mode::Assistant);
    layout->addWidget(chat, 1);
    mascot = std::make_unique<AssistantMascot>();
    const auto position = saved["clipPosition"].toArray();
    if (position.size() == 2 && position[0].isDouble() && position[1].isDouble())
        mascot->restorePosition(QPoint(position[0].toInt(), position[1].toInt()));
    autosave = new QTimer(this);
    autosave->setInterval(300);
    autosave->setSingleShot(true);
    connect(autosave, &QTimer::timeout, this, &AssistantDialog::save);
    connect(chat, &Codex::stateChanged, this, &AssistantDialog::queueSave);
    connect(chat, &Codex::threadIdentified, this, &AssistantDialog::save);
    connect(chat, &Codex::rolloutAvailable, this, &AssistantDialog::copyRollout);
    connect(chat, &Codex::respondingChanged, mascot.get(), &AssistantMascot::setResponding);
    connect(mascot.get(), &AssistantMascot::chatRequested, this, &AssistantDialog::showChat);
    connect(mascot.get(), &AssistantMascot::hideRequested, showClip, [this] { showClip->setChecked(false); });
    connect(mascot.get(), &AssistantMascot::positionChanged, this, &AssistantDialog::queueSave);
    connect(showClip, &QCheckBox::toggled, this, [this] {
        updateMascot();
        save();
    });
    connect(character, &QComboBox::currentIndexChanged, this, [this, portrait](int index) {
        portrait->setProfessor(index == 1);
        showClip->setVisible(index == 0);
        updateMascot();
        save();
    });
}

AssistantDialog::~AssistantDialog() = default;

void AssistantDialog::showChat() {
    show();
    updateMascot();
    raise();
    activateWindow();
    chat->activate();
    chat->setFocus();
}

void AssistantDialog::dismiss() {
    save();
    mascot->hide();
    hide();
}

void AssistantDialog::queueSave() {
    if (!autosave->isActive())
        autosave->start();
}

void AssistantDialog::updateMascot() {
    if (character->currentIndex() == 0 && showClip->isChecked())
        mascot->showNear(this);
    else
        mascot->hide();
}

void AssistantDialog::save() {
    if (!chat || chat->readingHistory())
        return;
    auto saved = chat->state();
    saved["character"] = character->currentData().toString();
    saved["geometry"] = QString::fromLatin1(saveGeometry().toBase64());
    saved["showClip"] = showClip->isChecked();
    if (const auto position = mascot->savedPosition())
        saved["clipPosition"] = QJsonArray{position->x(), position->y()};
    const auto json = QJsonDocument(saved).toJson();
    QSaveFile file(directory.filePath("chat.json"));
    const bool savedOk = file.open(QIODevice::WriteOnly) && file.write(json) == json.size() && file.commit();
    warning->setText(savedOk ? snapshotError : "Не удалось сохранить чат помощника: " + file.errorString());
    warning->setVisible(!warning->text().isEmpty());
}

void AssistantDialog::copyRollout(const QString &path) {
    const QFileInfo original(path);
    const auto target = directory.filePath("conversation.jsonl");
    if (!original.isAbsolute() || original.suffix() != "jsonl" || original == QFileInfo(target))
        return;
    QFile source(path);
    QSaveFile copy(target);
    bool copied = source.open(QIODevice::ReadOnly) && copy.open(QIODevice::WriteOnly);
    while (copied && !source.atEnd()) {
        const auto block = source.read(64 * 1024);
        copied = !block.isEmpty() && copy.write(block) == block.size();
    }
    copied = copied && copy.commit();
    snapshotError = copied ? QString{} : "Не удалось обновить копию истории Codex в aiassist.";
    save();
}

void AssistantDialog::closeEvent(QCloseEvent *event) {
    save();
    QDialog::closeEvent(event);
}
