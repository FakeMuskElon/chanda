#include "assistant.hpp"
#include "assistant_mascot.hpp"
#include "bentwire_character.hpp"
#include "codex.hpp"
#include "portable.hpp"

#include <QCloseEvent>
#include <QComboBox>
#include <QCoreApplication>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimer>
#include <QScreen>
#include <QSignalBlocker>
#include <QToolButton>

QString AssistantDialog::workspace() {
    if (const auto data = Portable::dataDirectory(); !data.isEmpty())
        return QDir(data).filePath("aiassist");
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
    : QDialog(parent, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint), directory(folder), lock(directory.filePath("chat.lock")) {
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
    setAttribute(Qt::WA_TranslucentBackground);
    setFixedSize(352, 257);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(25, 12, 25, 12);
    layout->setSpacing(4);
    auto *header = new QHBoxLayout;
    character = new QComboBox(this);
    character->setObjectName("assistantCharacter");
    character->setAccessibleName("Персонаж помощника");
    character->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    character->setMinimumContentsLength(12);
    character->setMaximumWidth(195);
    header->addWidget(character);
    header->addStretch();
    auto *import = new QToolButton(this);
    import->setText("+");
    import->setToolTip("Выбрать папку с персонажами Bentwire (.bwc)");
    import->setAccessibleName(import->toolTip());
    connect(import, &QToolButton::clicked, this, &AssistantDialog::chooseBentwireFolder);
    header->addWidget(import);
    auto *closeBubble = new QToolButton(this);
    closeBubble->setText("×");
    closeBubble->setToolTip("Закрыть облачко");
    closeBubble->setAccessibleName("Закрыть облачко");
    connect(closeBubble, &QToolButton::clicked, this, &QDialog::close);
    header->addWidget(closeBubble);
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
    chat = new Codex(directory.absolutePath(), saved, this, Codex::Mode::Assistant);
    layout->addWidget(chat, 1);
    mascot = std::make_unique<AssistantMascot>();
    bentwireFolder = directory.absoluteFilePath(saved["bentwireFolder"].toString("characters"));
    populateCharacters(saved["character"].toString());
    selectCharacter();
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
    connect(mascot.get(), &AssistantMascot::hideRequested, this, &AssistantDialog::dismiss);
    connect(mascot.get(), &AssistantMascot::selectionRequested, this, [this] {
        showChat();
        character->showPopup();
    });
    connect(mascot.get(), &AssistantMascot::positionChanged, this, [this] {
        if (isVisible())
            positionBubble();
        queueSave();
    });
    connect(chat, &Codex::promptEdited, mascot.get(), &AssistantMascot::react);
    connect(character, &QComboBox::currentIndexChanged, this, [this] {
        selectCharacter();
        save();
    });
}

AssistantDialog::~AssistantDialog() = default;

void AssistantDialog::showChat() {
    mascot->showNear(parentWidget() ? parentWidget() : this);
    positionBubble();
    show();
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

void AssistantDialog::noticeAction() {
    if (mascot->isVisible())
        mascot->react();
}

void AssistantDialog::populateCharacters(const QString &preferred) {
    const QSignalBlocker blocked(character);
    character->clear();
    character->addItem("Скрепка", "clip");
    character->addItem("Эйнштейн", "einstein");
    for (const auto &choice : BentwireCharacter::scan(bentwireFolder))
        character->addItem(choice.name, "bwc:" + choice.file);
    character->setCurrentIndex(qMax(0, character->findData(preferred)));
}

void AssistantDialog::chooseBentwireFolder() {
    const auto folder = QFileDialog::getExistingDirectory(this, "Папка с персонажами Bentwire",
        QFileInfo(bentwireFolder).isDir() ? bentwireFolder : directory.absolutePath());
    if (folder.isEmpty())
        return;
    const auto previousFolder = bentwireFolder;
    const auto previous = activeCharacter;
    bentwireFolder = folder;
    populateCharacters("bwc:clippit.bwc");
    if (character->count() <= 2) {
        bentwireFolder = previousFolder;
        populateCharacters(previous);
        characterError = "В выбранной папке нет читаемых файлов .bwc.";
    } else {
        {
            const QSignalBlocker blocked(character);
            if (character->currentIndex() == 0)
                character->setCurrentIndex(2);
        }
        if (!selectCharacter()) {
            bentwireFolder = previousFolder;
            populateCharacters(previous);
        }
    }
    save();
}

bool AssistantDialog::selectCharacter() {
    const auto id = character->currentData().toString();
    characterError.clear();
    if (!id.startsWith("bwc:")) {
        mascot->setProfessor(id == "einstein");
    } else if (!mascot->setBentwireCharacter(character->currentText(), QDir(bentwireFolder).filePath(id.mid(4)))) {
        characterError = "Не удалось открыть выбранного персонажа.";
        const QSignalBlocker blocked(character);
        character->setCurrentIndex(qMax(0, character->findData(activeCharacter)));
        return false;
    }
    activeCharacter = id;
    return true;
}

void AssistantDialog::positionBubble() {
    const auto pet = mascot->frameGeometry();
    const auto work = mascot->screen()->availableGeometry();
    const bool spaceRight = work.right() - pet.right() >= width();
    tailOnLeft = spaceRight || work.right() - pet.right() > pet.left() - work.left();
    const int desiredX = tailOnLeft ? pet.right() - 13 : pet.left() - width() + 13;
    const int x = qBound(work.left(), desiredX, qMax(work.left(), work.right() - width()));
    const int y = qBound(work.top(), pet.center().y() - height() / 2, qMax(work.top(), work.bottom() - height()));
    tailY = qBound(28, pet.center().y() - y, height() - 28);
    move(x, y);
    update();
}

void AssistantDialog::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.fillRect(rect(), Qt::transparent);
    painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF card = QRectF(rect()).adjusted(tailOnLeft ? 16 : 3, 3, tailOnLeft ? -3 : -16, -3);
    const qreal edge = tailOnLeft ? card.left() : card.right();
    QPainterPath shape;
    shape.addRoundedRect(card, 14, 14);
    QPainterPath tail;
    tail.moveTo(edge + (tailOnLeft ? 2 : -2), tailY - 9);
    tail.lineTo(tailOnLeft ? 3 : width() - 3, tailY);
    tail.lineTo(edge + (tailOnLeft ? 2 : -2), tailY + 9);
    tail.closeSubpath();
    painter.setBrush(palette().color(QPalette::Window));
    painter.setPen(QPen(palette().color(QPalette::Mid), 1.3));
    painter.drawPath(shape.united(tail));
}

void AssistantDialog::save() {
    if (!chat || chat->readingHistory())
        return;
    auto saved = chat->state();
    saved["character"] = activeCharacter;
    saved["bentwireFolder"] = directory.relativeFilePath(bentwireFolder);
    if (const auto position = mascot->savedPosition())
        saved["clipPosition"] = QJsonArray{position->x(), position->y()};
    const auto json = QJsonDocument(saved).toJson();
    QSaveFile file(directory.filePath("chat.json"));
    const bool savedOk = file.open(QIODevice::WriteOnly) && file.write(json) == json.size() && file.commit();
    warning->setText(savedOk ? (characterError.isEmpty() ? snapshotError : characterError) :
        "Не удалось сохранить чат помощника: " + file.errorString());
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
