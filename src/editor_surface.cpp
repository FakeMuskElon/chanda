#include "editor_surface.hpp"

#include <QMouseEvent>
#include <QPainter>
#include <QTextBlock>
#include <QTextLayout>
#include <algorithm>
#include <utility>

namespace {
constexpr int marginWidth = 22;

template<typename Record>
void jsonRanges(QStringView text, const Record &record) {
    QList<QPair<qsizetype, QChar>> stack;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const auto token = text[i];
        if (token == u'"') {
            for (++i; i < text.size() && text[i] != u'"'; ++i)
                if (text[i] == u'\\')
                    ++i;
        } else if (token == u'/' && i + 1 < text.size()) {
            if (text[i + 1] == u'/') {
                const auto end = text.indexOf(u'\n', i + 2);
                i = end < 0 ? text.size() : end;
            } else if (text[i + 1] == u'*') {
                const auto end = text.indexOf(u"*/", i + 2);
                i = end < 0 ? text.size() : end + 1;
            }
        } else if (token == u'{' || token == u'[') {
            stack.append({i, token});
        } else if (token == u'}' || token == u']') {
            const auto open = token == u'}' ? u'{' : u'[';
            if (!stack.isEmpty() && stack.last().second == open)
                record(stack.takeLast().first, i);
            else
                stack.clear();
        }
    }
}

bool xmlName(QChar ch) {
    return ch.isLetterOrNumber() || ch.isMark() || ch == u':' || ch == u'_' || ch == u'-' || ch == u'.';
}

qsizetype xmlTagEnd(QStringView text, qsizetype start, bool declaration) {
    QChar quote;
    int subset = 0;
    for (auto i = start; i < text.size(); ++i) {
        const auto ch = text[i];
        if (!quote.isNull()) {
            if (ch == quote)
                quote = {};
        } else if (ch == u'"' || ch == u'\'') {
            quote = ch;
        } else if (declaration && ch == u'[') {
            ++subset;
        } else if (declaration && ch == u']' && subset > 0) {
            --subset;
        } else if (declaration && ch == u'<' && text.sliced(i).startsWith(u"<!--")) {
            const auto end = text.indexOf(u"-->", i + 4);
            if (end < 0)
                return -1;
            i = end + 2;
        } else if (ch == u'>' && subset == 0) {
            return i;
        } else if (!declaration && ch == u'<') {
            return -1;
        }
    }
    return -1;
}

template<typename Record>
void xmlRanges(QStringView text, const Record &record) {
    QList<QPair<qsizetype, QStringView>> stack;
    qsizetype from = 0;
    while ((from = text.indexOf(u'<', from)) >= 0) {
        const auto start = from++;
        const auto rest = text.sliced(start);
        const auto closing = rest.startsWith(u"</");
        const auto declaration = rest.startsWith(u"<!");
        const QStringView marker = rest.startsWith(u"<!--") ? QStringView(u"-->") :
            rest.startsWith(u"<![CDATA[") ? QStringView(u"]]>") :
            rest.startsWith(u"<?") ? QStringView(u"?>") : QStringView{};
        if (!marker.isEmpty()) {
            const auto end = text.indexOf(marker, start + (marker == u"?>" ? 2 : marker == u"-->" ? 4 : 9));
            if (end < 0)
                break;
            from = end + marker.size();
            continue;
        }
        const auto begin = from + (closing ? 1 : 0);
        auto nameEnd = begin;
        while (nameEnd < text.size() && xmlName(text[nameEnd]))
            ++nameEnd;
        if (!declaration && nameEnd == begin)
            continue;
        const auto end = xmlTagEnd(text, nameEnd, declaration);
        if (end < 0)
            continue;
        from = end + 1;
        if (declaration)
            continue;
        const auto name = text.sliced(begin, nameEnd - begin);
        auto beforeEnd = end - 1;
        while (beforeEnd > nameEnd && text[beforeEnd].isSpace())
            --beforeEnd;
        if (closing) {
            if (!stack.isEmpty() && stack.last().second == name)
                record(stack.takeLast().first, start);
            else
                stack.clear();
        } else if (text[beforeEnd] != u'/') {
            stack.append({start, name});
        }
    }
}
} // namespace

class FoldMargin final : public QWidget {
public:
    explicit FoldMargin(EditorSurface *surface) : QWidget(surface), surface(surface) {
        setObjectName("editorFoldMargin");
        setAccessibleName("Сворачивание блоков");
        setMouseTracking(true);
    }

protected:
    void paintEvent(QPaintEvent *event) override { surface->paintMargin(event); }
    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton)
            surface->toggleAt(qRound(event->position().y()));
    }
    void mouseMoveEvent(QMouseEvent *event) override {
        const auto row = surface->blockAt(qRound(event->position().y()));
        const auto region = surface->regions.constFind(row);
        if (region == surface->regions.cend()) {
            unsetCursor();
            setToolTip({});
            return;
        }
        setCursor(Qt::PointingHandCursor);
        setToolTip(surface->folded.contains(row) ?
            QString("Развернуть блок · скрыто строк: %1").arg(region->lastHidden - row) : "Свернуть блок");
    }

private:
    EditorSurface *surface;
};

EditorSurface::EditorSurface(QWidget *parent) : QPlainTextEdit(parent), margin(new FoldMargin(this)) {
    margin->hide();
    refreshTimer.setSingleShot(true);
    refreshTimer.setInterval(110);
    connect(&refreshTimer, &QTimer::timeout, this, &EditorSurface::rebuild);
    connect(document(), &QTextDocument::contentsChange, this, [this](int, int removed, int added) {
        if ((removed || added) && (language == EditorLanguage::Json || language == EditorLanguage::Xml))
            refreshTimer.start();
    });
    connect(this, &QPlainTextEdit::updateRequest, margin, [this](const QRect &, int) {
        margin->update();
    });
}

EditorLanguage EditorSurface::configureSyntax(const QString &path, QStringView text) {
    language = editorLanguage(path, text);
    delete highlighter;
    highlighter = nullptr;
    if (language != EditorLanguage::Plain)
        highlighter = new EditorHighlighter(document(), language, palette().color(QPalette::Base));
    const bool folds = language == EditorLanguage::Json || language == EditorLanguage::Xml;
    margin->setVisible(folds);
    setViewportMargins(folds ? marginWidth : 0, 0, 0, 0);
    placeMargin();
    folded.clear();
    rebuild();
    return language;
}

void EditorSurface::rebuild() {
    refreshTimer.stop();
    regions.clear();
    if (language != EditorLanguage::Json && language != EditorLanguage::Xml) {
        applyFolds();
        return;
    }
    const auto text = toPlainText();
    QList<qsizetype> beginnings{0};
    for (qsizetype i = 0; i < text.size(); ++i)
        if (text.at(i) == u'\n')
            beginnings.append(i + 1);
    const auto line = [&beginnings](qsizetype position) {
        return int(std::upper_bound(beginnings.cbegin(), beginnings.cend(), position) - beginnings.cbegin()) - 1;
    };
    const auto add = [this, &line](qsizetype opening, qsizetype closing) {
        const int row = line(opening);
        const int last = line(closing) - 1;
        if (last > row && (!regions.contains(row) || last > regions.value(row).lastHidden))
            regions[row] = {int(opening), last};
    };
    if (language == EditorLanguage::Json)
        jsonRanges(text, add);
    else
        xmlRanges(text, add);
    QMap<int, QTextCursor> kept;
    for (const auto &cursor : std::as_const(folded)) {
        const auto row = cursor.blockNumber();
        const auto region = regions.constFind(row);
        if (region != regions.cend() && cursor.position() == region->opening)
            kept.insert(row, cursor);
    }
    folded = std::move(kept);
    applyFolds();
}

void EditorSurface::applyFolds() {
    if (!hasHiddenBlocks && folded.isEmpty()) {
        margin->update();
        return;
    }
    hasHiddenBlocks = !folded.isEmpty();
    int hiddenUntil = -1;
    int firstChange = -1;
    int lastChange = 0;
    auto next = folded.cbegin();
    for (auto block = document()->begin(); block.isValid(); block = block.next()) {
        const auto row = block.blockNumber();
        const bool visible = row > hiddenUntil;
        if (block.isVisible() != visible) {
            block.setVisible(visible);
            block.setLineCount(visible ? qMax(1, block.layout()->lineCount()) : 0);
            if (firstChange < 0)
                firstChange = block.position();
            lastChange = block.position() + block.length();
        }
        if (next != folded.cend() && next.key() == row) {
            hiddenUntil = qMax(hiddenUntil, regions.value(row).lastHidden);
            ++next;
        }
    }
    if (firstChange >= 0) {
        document()->markContentsDirty(firstChange, lastChange - firstChange);
        auto *layout = qobject_cast<QPlainTextDocumentLayout *>(document()->documentLayout());
        layout->documentSizeChanged(layout->documentSize());
        layout->requestUpdate();
        auto block = textCursor().block();
        if (!block.isVisible()) {
            while (block.isValid() && !block.isVisible())
                block = block.previous();
            QTextCursor cursor(block);
            cursor.movePosition(QTextCursor::EndOfBlock);
            setTextCursor(cursor);
        }
    }
    margin->update();
}

void EditorSurface::foldAll(bool collapse) {
    if (refreshTimer.isActive())
        rebuild();
    folded.clear();
    if (collapse) {
        for (auto it = regions.cbegin(); it != regions.cend(); ++it) {
            QTextCursor beginning(document());
            beginning.setPosition(it->opening);
            folded.insert(it.key(), beginning);
        }
    }
    applyFolds();
}

void EditorSurface::reveal(const QTextCursor &cursor) {
    if (refreshTimer.isActive())
        rebuild();
    const int row = document()->findBlock(cursor.selectionStart()).blockNumber();
    const int last = document()->findBlock(cursor.selectionEnd()).blockNumber();
    bool changed = false;
    for (auto it = folded.begin(); it != folded.end() && it.key() < last;) {
        if (regions.value(it.key()).lastHidden >= row) {
            it = folded.erase(it);
            changed = true;
        } else {
            ++it;
        }
    }
    if (changed)
        applyFolds();
}

void EditorSurface::placeMargin() {
    const auto area = viewport()->geometry();
    margin->setGeometry(area.left() - marginWidth, area.top(), marginWidth, area.height());
}

void EditorSurface::paintEvent(QPaintEvent *event) {
    QPlainTextEdit::paintEvent(event);
    if (folded.isEmpty())
        return;
    QPainter painter(viewport());
    painter.setRenderHint(QPainter::Antialiasing);
    const auto width = fontMetrics().horizontalAdvance(u'…') + 8;
    for (auto block = firstVisibleBlock(); block.isValid(); block = block.next()) {
        if (!block.isVisible())
            continue;
        if (blockBoundingGeometry(block).translated(contentOffset()).top() > event->rect().bottom())
            break;
        if (!folded.contains(block.blockNumber()))
            continue;
        QTextCursor end(block);
        end.movePosition(QTextCursor::EndOfBlock);
        const auto endRect = cursorRect(end);
        const QRect badge(endRect.right() + 5, endRect.top(), width, endRect.height());
        painter.setBrush(palette().color(QPalette::AlternateBase));
        painter.setPen(Qt::NoPen);
        painter.drawRoundedRect(badge, 3, 3);
        painter.setPen(palette().color(QPalette::Link));
        painter.drawText(badge, Qt::AlignCenter, "…");
    }
}

void EditorSurface::resizeEvent(QResizeEvent *event) {
    QPlainTextEdit::resizeEvent(event);
    placeMargin();
}

void EditorSurface::changeEvent(QEvent *event) {
    QPlainTextEdit::changeEvent(event);
    if (highlighter && event->type() == QEvent::PaletteChange)
        highlighter->setBackground(palette().color(QPalette::Base));
}

int EditorSurface::blockAt(int y) const {
    for (auto block = firstVisibleBlock(); block.isValid(); block = block.next()) {
        if (!block.isVisible())
            continue;
        const auto rect = blockBoundingGeometry(block).translated(contentOffset());
        if (rect.top() > y)
            break;
        if (y < rect.bottom())
            return block.blockNumber();
    }
    return -1;
}

void EditorSurface::toggleAt(int y) {
    if (refreshTimer.isActive())
        rebuild();
    const int row = blockAt(y);
    const auto region = regions.constFind(row);
    if (region == regions.cend())
        return;
    if (!folded.remove(row)) {
        QTextCursor cursor(document());
        cursor.setPosition(region->opening);
        folded.insert(row, cursor);
    }
    applyFolds();
}

void EditorSurface::paintMargin(QPaintEvent *event) {
    QPainter painter(margin);
    painter.fillRect(event->rect(), palette().color(QPalette::AlternateBase));
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    for (auto block = firstVisibleBlock(); block.isValid(); block = block.next()) {
        if (!block.isVisible())
            continue;
        const auto top = blockBoundingGeometry(block).translated(contentOffset()).top();
        if (top > event->rect().bottom())
            break;
        const auto row = block.blockNumber();
        if (!regions.contains(row))
            continue;
        painter.setBrush(palette().color(folded.contains(row) ? QPalette::Link : QPalette::Text));
        const auto center = top + fontMetrics().height() / 2.0;
        if (folded.contains(row))
            painter.drawPolygon(QPolygonF{{8, center - 4}, {8, center + 4}, {14, center}});
        else
            painter.drawPolygon(QPolygonF{{7, center - 2}, {15, center - 2}, {11, center + 3}});
    }
}
