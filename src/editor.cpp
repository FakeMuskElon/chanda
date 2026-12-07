#include "editor.hpp"
#include "editor_surface.hpp"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QShortcut>
#include <QStyle>
#include <QToolBar>
#include <QToolButton>
#include <memory>
#include <optional>

namespace {
constexpr qint64 textLimit = 16 * 1024 * 1024;
const QString limitMessage = QStringLiteral("Размер файла превышает 16 МиБ.");

QByteArray hash(const QByteArray &bytes) {
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
}

std::optional<QByteArray> fileHash(const QString &path) {
    if (!QFileInfo::exists(path))
        return QByteArray{};
    if (!QFileInfo(path).isFile())
        return std::nullopt;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > textLimit)
        return std::nullopt;
    const auto bytes = file.read(textLimit + 1);
    if (file.error() != QFileDevice::NoError || bytes.size() > textLimit)
        return std::nullopt;
    return hash(bytes);
}

QString documentText(const QPlainTextEdit &edit) {
    auto text = edit.document()->toRawText();
    return text.replace(QChar::ParagraphSeparator, '\n');
}

bool hasBinaryControls(QStringView text) {
    for (const auto ch : text)
        if (ch.category() == QChar::Other_Control && ch != '\n' && ch != '\r' && ch != '\t' && ch != '\f')
            return true;
    return false;
}
} // namespace

TextEditor::TextEditor(const QString &path, QWidget *parent)
    : QWidget(parent), filePath(path) {
    setObjectName("textEditor");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 3, 0, 0);
    layout->setSpacing(6);
    auto *toolbar = new QToolBar(this);
    toolbar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    layout->addWidget(toolbar);

    edit = new EditorSurface(this);
    edit->setObjectName("editorText");
    edit->setAccessibleName("Текст файла");
    edit->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    edit->setLineWrapMode(QPlainTextEdit::NoWrap);
    edit->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(edit, &QWidget::customContextMenuRequested, this, [this](const QPoint &point) {
        const std::unique_ptr<QMenu> menu(edit->createStandardContextMenu());
        menu->addSeparator();
        menu->addAction("Копировать путь", this, [this] {
            QApplication::clipboard()->setText(QDir::toNativeSeparators(filePath));
        });
        menu->exec(edit->viewport()->mapToGlobal(point));
    });
    setFocusProxy(edit);

    auto action = [this, toolbar](const QString &label, QStyle::StandardPixmap icon, const QKeySequence &keys) {
        auto *item = toolbar->addAction(style()->standardIcon(icon), label);
        item->setShortcut(keys);
        item->setShortcutContext(Qt::WidgetWithChildrenShortcut);
        addAction(item);
        return item;
    };
    saveAction = action("Сохранить", QStyle::SP_DialogSaveButton, QKeySequence::Save);
    saveAction->setObjectName("editorSave");
    saveAction->setEnabled(false);
    connect(saveAction, &QAction::triggered, this, &TextEditor::save);

    auto *undo = toolbar->addAction("Отменить");
    auto *redo = toolbar->addAction("Повторить");
    undo->setEnabled(false);
    redo->setEnabled(false);
    connect(undo, &QAction::triggered, edit, &QPlainTextEdit::undo);
    connect(redo, &QAction::triggered, edit, &QPlainTextEdit::redo);
    connect(edit, &QPlainTextEdit::undoAvailable, undo, &QAction::setEnabled);
    connect(edit, &QPlainTextEdit::redoAvailable, redo, &QAction::setEnabled);
    toolbar->addSeparator();
    auto *search = action("Найти", QStyle::SP_FileDialogContentsView, QKeySequence::Find);
    connect(search, &QAction::triggered, this, &TextEditor::showFind);
    auto *wrap = toolbar->addAction("Перенос строк");
    wrap->setCheckable(true);
    connect(wrap, &QAction::toggled, this, [this](bool enabled) {
        edit->setLineWrapMode(enabled ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap);
    });
    auto *structure = new QToolButton(toolbar);
    structure->setText("Структура");
    structure->setPopupMode(QToolButton::InstantPopup);
    auto *foldMenu = new QMenu(structure);
    auto *foldAll = foldMenu->addAction("Свернуть все", this, [this] { edit->foldAll(true); });
    foldAll->setObjectName("editorFoldAll");
    auto *unfoldAll = foldMenu->addAction("Развернуть все", this, [this] { edit->foldAll(false); });
    unfoldAll->setObjectName("editorUnfoldAll");
    structure->setMenu(foldMenu);
    structureAction = toolbar->insertWidget(wrap, structure);
    structureAction->setVisible(false);

    findBar = new QWidget(this);
    findBar->setObjectName("editorFindBar");
    auto *findLayout = new QHBoxLayout(findBar);
    findLayout->setContentsMargins(0, 0, 0, 0);
    query = new QLineEdit(findBar);
    query->setObjectName("editorFind");
    query->setAccessibleName("Поиск в тексте");
    query->setPlaceholderText("Найти в тексте");
    auto *previous = new QPushButton("Назад", findBar);
    auto *next = new QPushButton("Далее", findBar);
    findStatus = new QLabel(findBar);
    auto *hide = new QToolButton(findBar);
    hide->setIcon(style()->standardIcon(QStyle::SP_DialogCloseButton));
    hide->setToolTip("Закрыть поиск (Esc)");
    hide->setAccessibleName("Закрыть поиск");
    findLayout->addWidget(query, 1);
    findLayout->addWidget(previous);
    findLayout->addWidget(next);
    findLayout->addWidget(findStatus);
    findLayout->addWidget(hide);
    layout->addWidget(findBar);
    findBar->hide();
    connect(query, &QLineEdit::returnPressed, this, [this] { find(false); });
    connect(query, &QLineEdit::textChanged, findStatus, &QLabel::clear);
    connect(next, &QPushButton::clicked, this, [this] { find(false); });
    connect(previous, &QPushButton::clicked, this, [this] { find(true); });
    const auto hideFind = [this] {
        findBar->hide();
        closeFind->setEnabled(false);
        focusText();
    };
    closeFind = new QShortcut(QKeySequence(Qt::Key_Escape), this, hideFind);
    closeFind->setContext(Qt::WidgetWithChildrenShortcut);
    closeFind->setEnabled(false);
    connect(hide, &QToolButton::clicked, this, hideFind);
    auto *findNext = new QShortcut(QKeySequence::FindNext, this, [this] { find(false); });
    auto *findPrevious = new QShortcut(QKeySequence::FindPrevious, this, [this] { find(true); });
    findNext->setContext(Qt::WidgetWithChildrenShortcut);
    findPrevious->setContext(Qt::WidgetWithChildrenShortcut);

    layout->addWidget(edit, 1);
    auto *footer = new QHBoxLayout;
    auto *position = new QLabel(this);
    position->setObjectName("listingStatus");
    format = new QLabel(this);
    format->setObjectName("listingStatus");
    footer->addWidget(position, 1);
    footer->addWidget(format);
    layout->addLayout(footer);
    const auto updatePosition = [this, position] {
        const auto cursor = edit->textCursor();
        position->setText(QString("Строка %1 · Столбец %2")
                              .arg(cursor.blockNumber() + 1).arg(cursor.positionInBlock() + 1));
    };
    connect(edit, &QPlainTextEdit::cursorPositionChanged, this, updatePosition);
    updatePosition();
    connect(edit->document(), &QTextDocument::modificationChanged, this, [this](bool modified) {
        saveAction->setEnabled(modified);
        emit titleChanged(title());
    });
}

QString TextEditor::load() {
    if (!QFileInfo(filePath).isFile())
        return "Файл недоступен.";
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly))
        return file.errorString();
    if (file.size() > textLimit)
        return limitMessage;
    const auto bytes = file.read(textLimit + 1);
    if (file.error() != QFileDevice::NoError)
        return file.errorString();
    if (bytes.size() > textLimit)
        return limitMessage;

    const auto detected = QStringConverter::encodingForData(bytes);
    bom = bytes.startsWith("\xEF\xBB\xBF") || bytes.startsWith("\xFF\xFE") ||
          bytes.startsWith("\xFE\xFF") || bytes.startsWith(QByteArrayView("\0\0\xFE\xFF", 4));
    encoding = bom ? detected.value_or(QStringConverter::Utf8) : QStringConverter::Utf8;
    QStringDecoder decoder(encoding, QStringConverter::Flag::Stateless);
    QString text = decoder(bytes);
    if (decoder.hasError())
        return "Файл не является текстом в UTF-8 или Unicode с BOM.";
    if (hasBinaryControls(text))
        return "Файл содержит двоичные данные.";

    const auto firstCr = text.indexOf('\r');
    const auto firstLf = text.indexOf('\n');
    if (firstCr >= 0 && (firstLf < 0 || firstCr < firstLf))
        eol = firstLf == firstCr + 1 ? "\r\n" : "\r";
    const auto crlf = text.count("\r\n");
    mixedEol = (crlf > 0) + (text.count('\r') > crlf) + (text.count('\n') > crlf) > 1;
    text.replace("\r\n", "\n");
    text.replace('\r', '\n');
    edit->setPlainText(text);
    if (documentText(*edit) != text)
        return "Файл содержит разделители строк, которые редактор не может сохранить.";
    const auto language = edit->configureSyntax(filePath, text);
    syntaxName = editorLanguageLabel(language);
    structureAction->setVisible(language == EditorLanguage::Json || language == EditorLanguage::Xml);
    diskHash = hash(bytes);
    updateFormat();
    return {};
}

QString TextEditor::path() const { return filePath; }
QString TextEditor::title() const { return QFileInfo(filePath).fileName() + (modified() ? " *" : ""); }
bool TextEditor::modified() const { return edit->document()->isModified(); }
void TextEditor::focusText() { edit->setFocus(); }

bool TextEditor::save() {
    if (!modified())
        return true;
    const auto warn = [this](const QString &error) {
        QMessageBox::warning(this, "Не удалось сохранить файл", error);
        return false;
    };
    auto text = documentText(*edit);
    if (hasBinaryControls(text))
        return warn("Текст содержит двоичные данные.");
    if (eol != "\n")
        text.replace("\n", eol);
    QStringEncoder encoder(encoding, bom ? QStringConverter::Flag::WriteBom : QStringConverter::Flag::Default);
    const QByteArray bytes = encoder(text);
    if (encoder.hasError())
        return warn("Не удалось закодировать текст.");
    if (bytes.size() > textLimit)
        return warn(limitMessage);

    const auto current = fileHash(filePath);
    if (!current)
        return warn("Не удалось проверить содержимое файла на диске.");
    if (*current != diskHash) {
        QMessageBox prompt(QMessageBox::Warning, "Файл изменился на диске",
                           QString("Файл «%1» был изменён, перемещён или удалён. Записать текущий текст по тому же пути?")
                               .arg(QDir::toNativeSeparators(filePath)), QMessageBox::NoButton, this);
        prompt.setTextFormat(Qt::PlainText);
        auto *replace = prompt.addButton("Записать", QMessageBox::AcceptRole);
        auto *cancel = prompt.addButton("Отмена", QMessageBox::RejectRole);
        prompt.setDefaultButton(cancel);
        prompt.setEscapeButton(cancel);
        prompt.exec();
        if (prompt.clickedButton() != replace)
            return false;
    }

    QSaveFile file(filePath);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size())
        return warn(file.errorString());
    if (fileHash(filePath) != current)
        return warn("Файл на диске изменился во время сохранения. Повторите сохранение для проверки новой версии.");
    if (!file.commit())
        return warn(file.errorString());

    diskHash = hash(bytes);
    mixedEol = false;
    updateFormat();
    edit->document()->setModified(false);
    emit saved(filePath);
    return true;
}

bool TextEditor::confirmClose() {
    if (!modified())
        return true;
    QMessageBox prompt(QMessageBox::Warning, "Несохранённые изменения",
                       QString("Сохранить изменения в файле «%1»?").arg(QFileInfo(filePath).fileName()),
                       QMessageBox::NoButton, this);
    prompt.setTextFormat(Qt::PlainText);
    auto *keep = prompt.addButton("Сохранить", QMessageBox::AcceptRole);
    auto *discard = prompt.addButton("Не сохранять", QMessageBox::DestructiveRole);
    auto *cancel = prompt.addButton("Отмена", QMessageBox::RejectRole);
    prompt.setDefaultButton(keep);
    prompt.setEscapeButton(cancel);
    prompt.exec();
    return prompt.clickedButton() == discard || (prompt.clickedButton() == keep && save());
}

void TextEditor::showFind() {
    findBar->show();
    closeFind->setEnabled(true);
    const auto selection = edit->textCursor().selectedText();
    if (!selection.isEmpty() && !selection.contains(QChar::ParagraphSeparator))
        query->setText(selection);
    query->selectAll();
    query->setFocus();
}

void TextEditor::find(bool backwards) {
    if (query->text().isEmpty()) {
        showFind();
        return;
    }
    findBar->show();
    closeFind->setEnabled(true);
    const auto flags = backwards ? QTextDocument::FindBackward : QTextDocument::FindFlags{};
    const auto original = edit->textCursor();
    auto match = edit->document()->find(query->text(), original, flags);
    if (match.isNull())
        match = edit->document()->find(query->text(), backwards ? edit->document()->characterCount() - 1 : 0, flags);
    if (!match.isNull()) {
        edit->reveal(match);
        edit->setTextCursor(match);
        edit->ensureCursorVisible();
    }
    findStatus->setText(match.isNull() ? "Совпадений нет" : "");
}

void TextEditor::updateFormat() {
    const QString ending = eol == "\r\n" ? "CRLF" : eol == "\r" ? "CR" : "LF";
    format->setText(QString::fromLatin1(QStringConverter::nameForEncoding(encoding))
                    + (bom ? " BOM" : "") + " · "
                    + (mixedEol ? "Смешанные окончания строк → " + ending + " при сохранении" : ending)
                    + (syntaxName.isEmpty() ? QString{} : " · " + syntaxName));
}
