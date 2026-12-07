#pragma once

#include "appearance.hpp"
#include <QRegularExpression>
#include <QSet>
#include <QSyntaxHighlighter>
#include <array>

enum class EditorLanguage {
    Plain, Json, Xml, Html, Markdown, Css, Cpp, Python, JavaScript, Rust, Go, Jvm,
    Shell, PowerShell, Ruby, Php, Sql, Config, Lua, CMake
};

EditorLanguage editorLanguage(const QString &path, QStringView text);
QString editorLanguageLabel(EditorLanguage language);

class EditorHighlighter final : public QSyntaxHighlighter {
public:
    EditorHighlighter(QTextDocument *document, EditorLanguage language, const QColor &background);
    void setBackground(const QColor &background);

protected:
    void highlightBlock(const QString &text) override;

private:
    using Color = Appearance::SyntaxToken;
    using enum Appearance::SyntaxToken;
    void color(qsizetype position, qsizetype length, Color kind);
    void highlightCode(const QString &text);
    void highlightMarkup(const QString &text);
    void highlightMarkdown(const QString &text);

    EditorLanguage language;
    QRegularExpression tokens;
    QSet<QString> keywords;
    QString blockCloser;
    std::array<QTextCharFormat, Appearance::syntaxColorCount> formats;
    Appearance::SyntaxColors colors;
};
