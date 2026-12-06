#pragma once

#include <QIcon>
#include <QString>
#include <array>

namespace Appearance {
enum class Icon {
    Sidebar, NewFile, NewFolder, Copy, Cut, Paste, Properties, Rename, Trash,
    CopyPath, Filter, Preview, Terminal, Codex, More, Configure
};

struct Theme {
    const char *id;
    const char *name;
    const char *background, *surface, *stripe, *border;
    const char *text, *muted, *accent, *selection, *selectionText;
    bool terminal;
};

const std::array<Theme, 4> &themes();
const Theme &theme(const QString &id);
QIcon icon(Icon shape);
void apply(const Theme &theme);
} // namespace Appearance
