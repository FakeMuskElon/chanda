#include "editor_syntax.hpp"

#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QXmlStreamReader>

namespace {
using Lang = EditorLanguage;

struct Profile {
    const char *words;
    const char *line;
    const char *block;
    const char *end;
    const char *longQuotes;
};

const QHash<Lang, Profile> profiles{
    {Lang::Json, {"true false null", "//", "/*", "*/", ""}},
    {Lang::Css, {"important inherit initial unset revert none auto solid transparent", "", "/*", "*/", ""}},
    {Lang::Cpp, {"alignas alignof auto bool break case catch char class concept const constexpr consteval continue "
        "default delete do double else enum explicit export extern false float for friend if inline int long "
        "namespace new noexcept nullptr operator private protected public register requires return short signed "
        "sizeof static static_assert struct switch template this throw true try typedef typename union unsigned "
        "using virtual void volatile while override final import module co_await co_return co_yield",
        "//", "/*", "*/", ""}},
    {Lang::Python, {"and as assert async await break case class continue def del elif else except False finally "
        "for from global if import in is lambda match None nonlocal not or pass raise return True try while "
        "with yield self", "#", "", "", "\"\"\"|'''"}},
    {Lang::JavaScript, {"abstract as async await break case catch class const continue debugger declare default "
        "delete do else enum export extends false finally for from function get if implements import in instanceof "
        "interface let new null of private protected public readonly return set static super switch this throw "
        "true try type typeof undefined var void while with yield", "//", "/*", "*/", "`"}},
    {Lang::Rust, {"as async await break const continue crate dyn else enum extern false fn for if impl in let loop "
        "match mod move mut pub ref return self Self static struct super trait true type unsafe use where while",
        "//", "/*", "*/", ""}},
    {Lang::Go, {"break case chan const continue default defer else fallthrough false for func go goto if import "
        "interface map nil package range return select struct switch true type var", "//", "/*", "*/", "`"}},
    {Lang::Jvm, {"abstract as assert boolean break byte case catch char class companion const continue data default "
        "do double else enum extends false final finally float for fun if implements import in instanceof int "
        "interface internal long native new null object override package private protected public return sealed "
        "short static super switch synchronized this throw throws trait true try val var void volatile when while",
        "//", "/*", "*/", "\"\"\""}},
    {Lang::Shell, {"alias break case continue do done elif else esac export fi for function if in local readonly "
        "return select set then time trap typeset unset until while", "#", "", "", ""}},
    {Lang::PowerShell, {"begin break catch class continue data do dynamicparam else elseif end enum exit filter "
        "finally for foreach from function if in param process return switch throw trap try until using var while",
        "#", "<#", "#>", ""}},
    {Lang::Ruby, {"alias and begin break case class def defined do else elsif end ensure false for if in module "
        "next nil not or redo rescue retry return self super then true undef unless until when while yield",
        "#", "", "", ""}},
    {Lang::Php, {"abstract array as break case catch class const continue declare default do echo else elseif "
        "enum extends false final finally fn for foreach function if implements include interface match namespace "
        "new null private protected public require return static switch throw trait true try use var while yield",
        "//|#", "/*", "*/", ""}},
    {Lang::Sql, {"add all alter and as asc begin between by case check column commit constraint create database "
        "default delete desc distinct drop else end exists false foreign from full group having in index inner "
        "insert into is join key left like limit not null offset on or order outer primary references right "
        "rollback select set table then true union unique update values view when where with",
        "--", "/*", "*/", ""}},
    {Lang::Config, {"true false null yes no on off", "#|;", "", "", "\"\"\"|'''"}},
    {Lang::Lua, {"and break do else elseif end false for function goto if in local nil not or repeat return then "
        "true until while", "--", "--[[", "]]", ""}},
    {Lang::CMake, {"add_custom_command add_executable add_library add_subdirectory cmake_minimum_required "
        "elseif else endforeach endfunction endif endmacro endwhile find_package foreach function if include "
        "install list macro message option project return set target_compile_definitions target_include_directories "
        "target_link_libraries unset while", "#", "#[[", "]]", ""}}
};

QString alternatives(const char *source) {
    QStringList parts = QString::fromLatin1(source).split('|', Qt::SkipEmptyParts);
    for (auto &part : parts)
        part = QRegularExpression::escape(part);
    return parts.join('|');
}
} // namespace

EditorLanguage editorLanguage(const QString &path, QStringView text) {
    const QFileInfo file(path);
    const auto name = file.fileName().toLower();
    const auto suffix = file.suffix().toLower();
    if (name == "cmakelists.txt")
        return Lang::CMake;
    if (name == "makefile" || name == "dockerfile" || name == ".bashrc" || name == ".zshrc")
        return Lang::Shell;
    static const QHash<QString, Lang> extensions{
        {"json", Lang::Json}, {"jsonc", Lang::Json}, {"geojson", Lang::Json}, {"ipynb", Lang::Json},
        {"jsonl", Lang::Json}, {"ndjson", Lang::Json},
        {"xml", Lang::Xml}, {"svg", Lang::Xml}, {"xsl", Lang::Xml}, {"xslt", Lang::Xml},
        {"xsd", Lang::Xml}, {"xhtml", Lang::Xml}, {"xaml", Lang::Xml}, {"plist", Lang::Xml},
        {"rss", Lang::Xml}, {"atom", Lang::Xml}, {"ui", Lang::Xml}, {"qrc", Lang::Xml},
        {"htm", Lang::Html}, {"html", Lang::Html}, {"md", Lang::Markdown}, {"markdown", Lang::Markdown},
        {"css", Lang::Css}, {"scss", Lang::Css}, {"less", Lang::Css},
        {"c", Lang::Cpp}, {"cpp", Lang::Cpp}, {"cc", Lang::Cpp}, {"cxx", Lang::Cpp},
        {"h", Lang::Cpp}, {"hpp", Lang::Cpp}, {"hh", Lang::Cpp}, {"hxx", Lang::Cpp},
        {"cs", Lang::Cpp}, {"m", Lang::Cpp}, {"mm", Lang::Cpp},
        {"py", Lang::Python}, {"pyw", Lang::Python}, {"js", Lang::JavaScript}, {"mjs", Lang::JavaScript},
        {"cjs", Lang::JavaScript}, {"jsx", Lang::JavaScript}, {"ts", Lang::JavaScript}, {"tsx", Lang::JavaScript},
        {"rs", Lang::Rust}, {"go", Lang::Go}, {"java", Lang::Jvm},
        {"kt", Lang::Jvm}, {"kts", Lang::Jvm}, {"scala", Lang::Jvm}, {"gradle", Lang::Jvm},
        {"sh", Lang::Shell}, {"bash", Lang::Shell}, {"zsh", Lang::Shell}, {"fish", Lang::Shell},
        {"ps1", Lang::PowerShell}, {"psm1", Lang::PowerShell}, {"psd1", Lang::PowerShell},
        {"rb", Lang::Ruby}, {"php", Lang::Php}, {"sql", Lang::Sql}, {"lua", Lang::Lua},
        {"yml", Lang::Config}, {"yaml", Lang::Config}, {"toml", Lang::Config}, {"ini", Lang::Config},
        {"conf", Lang::Config}, {"cfg", Lang::Config}, {"cmake", Lang::CMake}};
    if (const auto detected = extensions.constFind(suffix); detected != extensions.cend())
        return *detected;
    text = text.trimmed();
    if (text.startsWith(u"#!")) {
        const auto newline = text.indexOf(u'\n');
        const auto line = newline == -1 ? text : text.first(newline);
        if (line.contains(u"python"))
            return Lang::Python;
        if (line.contains(u"node"))
            return Lang::JavaScript;
        if (line.contains(u"ruby"))
            return Lang::Ruby;
        if (line.contains(u"pwsh"))
            return Lang::PowerShell;
        if (line.contains(u"sh") || line.contains(u"fish"))
            return Lang::Shell;
    }
    if (text.startsWith(u'<')) {
        if (text.startsWith(u"<?xml"))
            return Lang::Xml;
        if (text.startsWith(u"<!DOCTYPE html", Qt::CaseInsensitive) || text.startsWith(u"<html", Qt::CaseInsensitive))
            return Lang::Html;
        QXmlStreamReader reader(text);
        while (!reader.atEnd()) {
            if (reader.readNext() == QXmlStreamReader::StartElement)
                return Lang::Xml;
        }
    }
    if ((text.startsWith(u'{') || text.startsWith(u'[')) && !QJsonDocument::fromJson(text.toUtf8()).isNull())
        return Lang::Json;
    return Lang::Plain;
}

QString editorLanguageLabel(EditorLanguage language) {
    switch (language) {
    case Lang::Plain: return {};
    case Lang::Json: return "JSON";
    case Lang::Xml: return "XML";
    case Lang::Html: return "HTML";
    case Lang::Markdown: return "Markdown";
    case Lang::Css: return "CSS";
    case Lang::Cpp: return "C / C++ / C#";
    case Lang::Python: return "Python";
    case Lang::JavaScript: return "JavaScript / TypeScript";
    case Lang::Rust: return "Rust";
    case Lang::Go: return "Go";
    case Lang::Jvm: return "Java / Kotlin / Scala";
    case Lang::Shell: return "Shell";
    case Lang::PowerShell: return "PowerShell";
    case Lang::Ruby: return "Ruby";
    case Lang::Php: return "PHP";
    case Lang::Sql: return "SQL";
    case Lang::Config: return "Конфигурация";
    case Lang::Lua: return "Lua";
    case Lang::CMake: return "CMake";
    }
    return {};
}

EditorHighlighter::EditorHighlighter(QTextDocument *document, EditorLanguage language, const QColor &background)
    : QSyntaxHighlighter(document), language(language) {
    if (const auto profile = profiles.constFind(language); profile != profiles.cend()) {
        const auto words = QString::fromLatin1(profile->words).split(' ', Qt::SkipEmptyParts);
        keywords = QSet<QString>(words.cbegin(), words.cend());
        QStringList groups;
        if (language == Lang::Cpp) {
            groups << QStringLiteral(R"cpp(^[ \t]*(?<include>#[ \t]*(?:include_next|include|import|embed)\b)[ \t]*(?<header><[^>\n]+>|"[^"\n]+"))cpp")
                   << QStringLiteral(R"cpp(^[ \t]*(?<directive>#[ \t]*[A-Za-z_][A-Za-z_0-9]*))cpp");
        }
        if (*profile->block)
            groups << "(?<block>" + QRegularExpression::escape(QString::fromLatin1(profile->block)) + ")";
        if (*profile->line)
            groups << "(?<line>" + alternatives(profile->line) + ").*";
        if (*profile->longQuotes)
            groups << "(?<quoted>" + alternatives(profile->longQuotes) + ")";
        groups << QStringLiteral(R"syn((?<literal>"(?:[^"\\]|\\.)*(?:"|\\?$)|'(?:[^'\\]|\\.)*(?:'|\\?$)))syn")
               << QStringLiteral(R"syn((?<number>\b(?:0[xX][\da-fA-F_]+|0[bB][01_]+|\d[\d_]*(?:\.\d[\d_]*)?(?:[eE][+-]?\d+)?)))syn")
               << QStringLiteral(R"syn((?<word>[\p{L}_$][\p{L}\p{N}_$]*))syn")
               << QStringLiteral(R"syn((?<symbol>[{}\[\]<>:;,=]))syn");
        tokens = QRegularExpression(groups.join('|'));
        tokens.optimize();
        blockCloser = QString::fromLatin1(profile->end);
    }
    setBackground(background);
}

void EditorHighlighter::setBackground(const QColor &background) {
    const bool dark = qGray(background.rgb()) < 128;
    if (colorsReady && darkness == dark)
        return;
    darkness = dark;
    colorsReady = true;
    const std::array<QColor, ColorCount> palette = dark ?
        std::array<QColor, ColorCount>{QColor("#cba9ff"), QColor("#a6db95"), QColor("#ffc284"),
            QColor("#96aca6"), QColor("#8fd6fd"), QColor("#c1cbd2")} :
        std::array<QColor, ColorCount>{QColor("#673ab7"), QColor("#2c683f"), QColor("#a04a23"),
            QColor("#626e68"), QColor("#005994"), QColor("#445964")};
    for (size_t i = 0; i < formats.size(); ++i)
        formats[i].setForeground(palette[i]);
    formats[Comment].setFontItalic(true);
    formats[Keyword].setFontWeight(QFont::DemiBold);
    rehighlight();
}

void EditorHighlighter::color(qsizetype position, qsizetype length, Color kind) {
    setFormat(int(position), int(length), formats[kind]);
}

void EditorHighlighter::highlightBlock(const QString &text) {
    setCurrentBlockState(0);
    if (language == Lang::Xml || language == Lang::Html)
        highlightMarkup(text);
    else if (language == Lang::Markdown)
        highlightMarkdown(text);
    else if (language != Lang::Plain)
        highlightCode(text);
}

void EditorHighlighter::highlightCode(const QString &text) {
    const QStringList endMarkers{QString{}, blockCloser, "\"\"\"", "'''", "`"};
    const auto following = [&text](qsizetype end) {
        while (end < text.size() && text.at(end).isSpace())
            ++end;
        return end < text.size() ? text.at(end) : QChar{};
    };
    qsizetype offset = 0;
    int state = qMax(0, previousBlockState());
    while (offset < text.size() || state) {
        if (state) {
            const auto &marker = endMarkers.at(state);
            const auto close = text.indexOf(marker, offset);
            const auto end = close == -1 ? text.size() : close + marker.size();
            color(offset, end - offset, state == 1 ? Comment : Literal);
            if (close == -1) {
                setCurrentBlockState(state);
                return;
            }
            offset = end;
            state = 0;
        }
        const auto match = tokens.match(text, offset);
        if (!match.hasMatch())
            break;
        const auto start = match.capturedStart();
        offset = match.capturedEnd();
        if (match.capturedStart("include") >= 0) {
            color(match.capturedStart("include"), match.capturedLength("include"), Keyword);
            color(match.capturedStart("header"), match.capturedLength("header"), Literal);
        } else if (match.capturedStart("directive") >= 0) {
            color(match.capturedStart("directive"), match.capturedLength("directive"), Keyword);
        } else if (match.capturedStart("line") >= 0) {
            color(start, text.size() - start, Comment);
        } else if (match.capturedStart("block") >= 0 || match.capturedStart("quoted") >= 0) {
            state = match.capturedStart("block") >= 0 ? 1 : endMarkers.indexOf(match.captured("quoted"), 2);
            color(start, offset - start, state == 1 ? Comment : Literal);
        } else if (match.capturedStart("literal") >= 0) {
            color(start, offset - start, language == Lang::Json && following(offset) == u':' ? Name : Literal);
        } else if (match.capturedStart("number") >= 0) {
            color(start, offset - start, Number);
        } else if (match.capturedStart("symbol") >= 0) {
            color(start, offset - start, Punctuation);
        } else {
            const auto word = match.captured();
            const bool insensitive = language == Lang::Sql || language == Lang::PowerShell || language == Lang::CMake;
            if (keywords.contains(insensitive ? word.toLower() : word))
                color(start, offset - start, Keyword);
            else if (const auto next = following(offset); next == u'(' ||
                     (language == Lang::Config && (next == u'=' || next == u':')))
                color(start, offset - start, Name);
        }
    }
}

void EditorHighlighter::highlightMarkup(const QString &text) {
    enum State { Outside, Tag, Double, Single, CommentState, Cdata, Instruction };
    static const QRegularExpression outside(R"xml(<!--|<!\[CDATA\[|<\?|</?[\w:.-]+|<![\w:.-]+|&[#\w:.-]+;)xml");
    static const QRegularExpression inside(R"xml("[^"]*"?|'[^']*'?|[\w:.-]+|/?>|=)xml");
    static const QHash<int, QString> endings{
        {Double, "\""}, {Single, "'"}, {CommentState, "-->"}, {Cdata, "]]>"}, {Instruction, "?>"}};
    int state = qMax(0, previousBlockState());
    qsizetype offset = 0;
    while (offset < text.size() || state >= Double) {
        if (state >= Double) {
            const auto &ending = endings[state];
            const auto last = text.indexOf(ending, offset);
            const auto end = last < 0 ? text.size() : last + ending.size();
            color(offset, end - offset, state == CommentState ? Comment : state == Instruction ? Name : Literal);
            if (last < 0) {
                setCurrentBlockState(state);
                return;
            }
            offset = end;
            state = state == Double || state == Single ? Tag : Outside;
        }
        const auto match = (state == Tag ? inside : outside).match(text, offset);
        if (!match.hasMatch())
            break;
        const auto token = match.capturedView();
        const auto start = match.capturedStart();
        offset = match.capturedEnd();
        auto kind = Name;
        if (state == Tag) {
            if (token.endsWith(u'>')) {
                state = Outside;
                kind = Keyword;
            } else if (token.startsWith(u'"') || token.startsWith(u'\'')) {
                kind = Literal;
                if (token.size() == 1 || token.back() != token.front())
                    state = token.front() == u'"' ? Double : Single;
            } else if (token == u"=") {
                kind = Punctuation;
            }
        } else if (token.startsWith(u'<')) {
            state = token == u"<!--" ? CommentState : token == u"<![CDATA[" ? Cdata :
                token == u"<?" ? Instruction : Tag;
            kind = state == CommentState ? Comment : state == Cdata ? Literal : Keyword;
        }
        color(start, offset - start, kind);
    }
    setCurrentBlockState(state);
}

void EditorHighlighter::highlightMarkdown(const QString &text) {
    const auto trimmed = QStringView(text).trimmed();
    const int fence = trimmed.startsWith(u"```") ? 1 : trimmed.startsWith(u"~~~") ? 2 : 0;
    if (previousBlockState() > 0) {
        color(0, text.size(), Literal);
        setCurrentBlockState(fence == previousBlockState() ? 0 : previousBlockState());
        return;
    }
    if (fence) {
        color(0, text.size(), Name);
        setCurrentBlockState(fence);
        return;
    }
    static const QRegularExpression heading(R"(^\s{0,3}(?:#{1,6}\s|>))");
    static const QRegularExpression span(R"md(`[^`]+`|\*\*[^*]+\*\*|!?\[[^\]]+\]\([^)]*\))md");
    if (heading.match(text).hasMatch())
        color(0, text.size(), Keyword);
    auto matches = span.globalMatch(text);
    while (matches.hasNext()) {
        const auto part = matches.next();
        color(part.capturedStart(), part.capturedLength(), part.capturedView().startsWith(u'`') ? Literal : Name);
    }
}
