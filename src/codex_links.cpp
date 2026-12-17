#include "codex_links.hpp"

#include <QAbstractTextDocumentLayout>
#include <QDir>
#include <QFileInfo>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSyntaxHighlighter>
#include <QTextBlock>
#include <QTextBrowser>
#include <QUrl>

namespace {
QUrl targetUrl(QString target, const QString &folder, bool markdown) {
    if (target.startsWith("www.", Qt::CaseInsensitive))
        target.prepend("https://");
    const QUrl url(target);
    if (url.scheme() == "https" || url.scheme() == "http")
        return url.isValid() && !url.host().isEmpty() ? url : QUrl{};

    static const QRegularExpression drive(R"(^/?[A-Za-z]:[/\\])");
    if (url.isLocalFile()) {
        target = url.toLocalFile();
    } else {
        if (!url.scheme().isEmpty() && !drive.match(target).hasMatch())
            return {};
        // Strip a source location before decoding, so an encoded '#' stays part of the filename.
        static const QRegularExpression location(R"((?::\d+(?::\d+)?|#L\d+(?:-L\d+)?)$)");
        target.remove(location);
        if (markdown)
            target = QUrl::fromPercentEncoding(target.toUtf8());
    }
    if (target.isEmpty() || target.startsWith('#'))
        return {};
#ifdef Q_OS_WIN
    if (target.startsWith('/') && drive.match(target).hasMatch())
        target.remove(0, 1);
#endif
    if (target.startsWith("~/"))
        target = QDir::home().filePath(target.mid(2));
    return QUrl::fromLocalFile(QDir::cleanPath(QDir(folder).absoluteFilePath(QDir::fromNativeSeparators(target))));
}

QString trimPunctuation(QString text) {
    auto excessRound = text.count(')') - text.count('(');
    auto excessSquare = text.count(']') - text.count('[');
    while (!text.isEmpty()) {
        const auto last = text.back();
        if (QStringLiteral(".,;:!?»…").contains(last) ||
            (last == ')' && excessRound-- > 0) || (last == ']' && excessSquare-- > 0))
            text.chop(1);
        else
            break;
    }
    return text;
}

class QuoteStyle : public QSyntaxHighlighter {
public:
    QuoteStyle(QWidget *widget, QTextDocument *doc) : QSyntaxHighlighter(doc), owner(widget) {
        widget->installEventFilter(this);
    }
protected:
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (watched==owner && event->type()==QEvent::PaletteChange)
            rehighlight();
        return false;
    }
    void highlightBlock(const QString &line) override {
        for (qsizetype start=0; start<line.size();) {
            const auto next=line.indexOf(QChar::LineSeparator,start);
            if (QStringView(line).mid(start).startsWith(u"> "))
                setFormat(start,(next<0 ? line.size() : next)-start,owner->palette().link().color());
            if (next<0) break;
            start=next+1;
        }
    }
private:
    QWidget *owner;
};

// Use document layout formats so hovering a link leaves the selection and pinned heading intact.
class LinkStyle final : public QuoteStyle {
public:
    explicit LinkStyle(QTextBrowser *view) : QuoteStyle(view,view->document()), view(view) {
        view->viewport()->setMouseTracking(true);
        view->viewport()->installEventFilter(this);
    }

private:
    bool eventFilter(QObject *watched, QEvent *event) override {
        QuoteStyle::eventFilter(watched,event);
        if (watched == view->viewport() && (event->type() == QEvent::MouseMove || event->type() == QEvent::Leave)) {
            QTextBlock block;
            int position = -1;
            if (event->type() == QEvent::MouseMove) {
                const auto point = static_cast<QMouseEvent *>(event)->position().toPoint();
                if (!view->anchorAt(point).isEmpty()) {
                    position = view->document()->documentLayout()->hitTest(
                        point + QPoint(view->horizontalScrollBar()->value(), view->verticalScrollBar()->value()), Qt::ExactHit);
                    block = view->document()->findBlock(position);
                }
            }
            if (position != hoverPosition || block != hoverBlock) {
                const auto old = hoverBlock;
                hoverPosition = position;
                hoverBlock = block;
                if (old.isValid() && old != block)
                    rehighlightBlock(old);
                if (block.isValid())
                    rehighlightBlock(block);
            }
        }
        return false;
    }

    void highlightBlock(const QString &line) override {
        QuoteStyle::highlightBlock(line);
        const auto block = currentBlock();
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto part = it.fragment();
            if (part.charFormat().anchorHref().isEmpty())
                continue;
            const bool hovered = block == hoverBlock && part.contains(hoverPosition);
            QTextCharFormat style;
            style.setForeground(hovered ? view->palette().highlightedText() : view->palette().link());
            if (hovered)
                style.setBackground(view->palette().highlight());
            setFormat(part.position() - block.position(), part.length(), style);
        }
    }

    QTextBrowser *view;
    QTextBlock hoverBlock;
    int hoverPosition = -1;
};
}

void CodexLinks::installStyle(QTextBrowser *view) {
    new LinkStyle(view);
}

void CodexLinks::installQuoteStyle(QPlainTextEdit *editor) {
    new QuoteStyle(editor,editor->document());
}

QString CodexLinks::toHtml(const QString &message, const QString &folder, const ImageRenderer &image) {
    // Recognise labelled links before bare addresses. Delimiters allow spaces in file paths.
    static const QRegularExpression tokens(QStringLiteral(
        R"rx((?<image>!)?\[(?<label>[^\]\n]*)\]\((?:<(?<angle>[^>\n]+)>|(?<dest>(?:[^()\n]++|\((?&dest)\))*+))\))rx"
        R"rx(|<(?<autolink>(?:https?://|file://|[A-Za-z]:[/\\])[^<>\n]+)>)rx"
        R"rx(|(?<quote>[\x60"'])(?<quoted>(?:[A-Za-z]:[/\\]|[/\\]|\.\.?[/\\]|~/|[\w.-]+[/\\])[^\n\x60"']+|[\w.-]+(?: [\w.-]+)*\.[\w-]+)\k<quote>)rx"
        R"rx(|(?<![\w:</\\])(?<bare>(?:https?://|www\.|file://|[A-Za-z]:[/\\]|[/\\]{2}|\.\.?[/\\]|~/|/|[\w.-]+[/\\])[^\s<>"'\x60]+))rx"
        R"rx(|(?<![\w:/\\])(?<filename>[\w-][\w.-]*\.[\w-]+)(?![\w/\\]))rx"),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    QString html;
    qsizetype start = 0;
    auto matches = tokens.globalMatch(message);
    while (matches.hasNext()) {
        const auto m = matches.next();
        const bool markdown = m.hasCaptured("label");
        const bool quoted = m.hasCaptured("quoted");
        QString target;
        if (markdown)
            target = m.hasCaptured("angle") ? m.captured("angle") : m.captured("dest");
        else if (quoted)
            target = m.captured("quoted");
        else if (m.hasCaptured("autolink"))
            target = m.captured("autolink");
        else if (m.hasCaptured("filename")) {
            target = m.captured("filename");
            if (!QFileInfo::exists(QDir(folder).filePath(target)))
                continue;
        }
        else
            target = trimPunctuation(m.captured("bare"));
        const auto url = targetUrl(target, folder, markdown);
        if (url.isEmpty())
            continue;
        const auto begin = quoted ? m.capturedStart("quoted") : m.capturedStart();
        html += QStringView(message).mid(start, begin - start).toString().toHtmlEscaped();
        const auto label = markdown && !m.captured("label").isEmpty() ? m.captured("label") : target;
        if (m.hasCaptured("image") && image) {
            const auto preview = image(url, label);
            if (!preview.isEmpty()) {
                html += preview;
                start = m.capturedEnd();
                continue;
            }
        } else if (m.hasCaptured("image")) {
            html += '!';
        }
        const auto hint = url.isLocalFile() ? QDir::toNativeSeparators(url.toLocalFile()) : url.toDisplayString();
        html += "<a href=\"" + url.toString(QUrl::FullyEncoded).toHtmlEscaped() + "\" title=\"" +
                hint.toHtmlEscaped() + "\">" + label.toHtmlEscaped() + "</a>";
        start = markdown || m.hasCaptured("autolink") ? m.capturedEnd() : begin + target.size();
    }
    html += message.mid(start).toHtmlEscaped();
    return html.replace('\n', "<br>");
}
