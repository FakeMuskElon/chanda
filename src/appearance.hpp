#pragma once

#include <QColor>
#include <QIcon>
#include <QString>
#include <array>

namespace Appearance {
enum class Icon {
    Sidebar, NewFile, NewFolder, Copy, Cut, Paste, Properties, Rename, Trash,
    CopyPath, Filter, Preview, Terminal, Codex, More, Configure
};

enum class SyntaxToken { Keyword, Literal, Number, Comment, Name, Punctuation, Count };
constexpr auto syntaxColorCount = static_cast<std::size_t>(SyntaxToken::Count);
using SyntaxColors = std::array<QColor, syntaxColorCount>;

struct Theme {
    const char *id;
    const char *name;
    const char *background, *surface, *stripe, *border;
    const char *text, *muted, *accent, *selection, *selectionText;
    bool terminal;
    std::array<const char *, syntaxColorCount> syntax;
};

using ThemeList = std::array<Theme, 5>;
const ThemeList &themes();
const Theme &theme(const QString &id);
const Theme &themeForBackground(const QColor &background);
SyntaxColors syntaxColors(const QColor &background);
QIcon icon(Icon shape);
QIcon entryIcon(bool folder);
void apply(const Theme &theme);
} // namespace Appearance
