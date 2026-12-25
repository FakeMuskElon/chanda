#include "appearance.hpp"

#include <QApplication>
#include <QFontDatabase>
#include <QPainter>
#include <QPainterPath>
#include <QStyle>
#include <QStyleFactory>

namespace Appearance {
namespace {
void drawIcon(QPainter &painter, Icon shape) {
    const auto line = [&painter](std::initializer_list<QPointF> points) {
        painter.drawPolyline(points.begin(), qsizetype(points.size()));
    };
    const auto rect = [&painter](qreal x, qreal y, qreal width, qreal height) {
        painter.drawRoundedRect(QRectF(x, y, width, height), 1.8, 1.8);
    };
    const auto circle = [&painter](qreal x, qreal y, qreal radius) {
        painter.drawEllipse(QPointF(x, y), radius, radius);
    };
    const auto dot = [&painter](qreal x, qreal y) { painter.drawPoint(QPointF(x, y)); };
    const auto plus = [&line](qreal x, qreal y) {
        line({{x - 3, y}, {x + 3, y}});
        line({{x, y - 3}, {x, y + 3}});
    };
    switch (shape) {
    case Icon::Sidebar:
        rect(3, 4, 18, 16);
        line({{9, 4}, {9, 20}});
        line({{5.5, 8}, {6.5, 8}});
        line({{5.5, 11}, {6.5, 11}});
        break;
    case Icon::NewFile:
        line({{5, 2.8}, {14, 2.8}, {19, 7.8}, {19, 21}, {5, 21}, {5, 2.8}});
        line({{14, 2.8}, {14, 8}, {19, 8}});
        plus(12, 14.5);
        break;
    case Icon::NewFolder:
        line({{3, 19.5}, {3, 5}, {9.5, 5}, {12, 7.5}, {21, 7.5}, {21, 19.5}, {3, 19.5}});
        plus(12, 13.5);
        break;
    case Icon::Copy:
        line({{3.5, 15}, {3.5, 3.5}, {15, 3.5}});
        rect(8, 8, 12.5, 12.5);
        break;
    case Icon::Cut:
        circle(6, 6, 2.75);
        circle(6, 18, 2.75);
        line({{8, 8}, {20.5, 20.5}});
        line({{8, 16}, {20.5, 3.5}});
        break;
    case Icon::Paste:
        line({{8.5, 5}, {5, 5}, {5, 21}, {19, 21}, {19, 5}, {15.5, 5}});
        rect(8.5, 2.8, 7, 4.2);
        line({{8.5, 12}, {15.5, 12}});
        line({{8.5, 16}, {15.5, 16}});
        break;
    case Icon::Properties:
        circle(12, 12, 9);
        dot(12, 7.5);
        line({{12, 11}, {12, 16.5}});
        break;
    case Icon::Rename:
        line({{4, 19}, {5, 14}, {16, 3}, {20, 7}, {9, 18}, {4, 19}});
        line({{13.5, 5.5}, {17.5, 9.5}});
        line({{13, 20.5}, {20, 20.5}});
        break;
    case Icon::Trash:
        line({{3, 6}, {21, 6}});
        line({{9, 6}, {9, 3}, {15, 3}, {15, 6}});
        line({{5.5, 6}, {7, 21}, {17, 21}, {18.5, 6}});
        line({{12, 10}, {12, 17}});
        break;
    case Icon::CopyPath: {
        painter.save();
        painter.translate(12, 12);
        painter.rotate(-45);
        QPainterPath links;
        links.moveTo(-2, -3.5);
        links.lineTo(-5.5, -3.5);
        links.cubicTo(-10.2, -3.5, -10.2, 3.5, -5.5, 3.5);
        links.lineTo(-2, 3.5);
        links.moveTo(2, -3.5);
        links.lineTo(5.5, -3.5);
        links.cubicTo(10.2, -3.5, 10.2, 3.5, 5.5, 3.5);
        links.lineTo(2, 3.5);
        painter.drawPath(links);
        line({{-4, 0}, {4, 0}});
        painter.restore();
        break;
    }
    case Icon::Filter:
        line({{3, 4.5}, {21, 4.5}, {14, 12}, {14, 18}, {10, 20}, {10, 12}, {3, 4.5}});
        break;
    case Icon::Preview: {
        QPainterPath eye(QPointF(2.5, 12));
        eye.cubicTo(7, 4, 17, 4, 21.5, 12);
        eye.cubicTo(17, 20, 7, 20, 2.5, 12);
        painter.drawPath(eye);
        circle(12, 12, 2.5);
        break;
    }
    case Icon::Terminal:
        rect(2.5, 4.5, 19, 15);
        line({{6, 8.5}, {9.5, 12}, {6, 15.5}});
        line({{12.5, 15.5}, {17.5, 15.5}});
        break;
    case Icon::Codex:
        break;
    case Icon::More:
        painter.setPen(QPen(painter.pen().color(), 2.9, Qt::SolidLine, Qt::RoundCap));
        dot(5.5, 12);
        dot(12, 12);
        dot(18.5, 12);
        break;
    case Icon::Configure:
        line({{3, 6}, {8, 6}});
        line({{12, 6}, {21, 6}});
        circle(10, 6, 2);
        line({{3, 12}, {14, 12}});
        line({{18, 12}, {21, 12}});
        circle(16, 12, 2);
        line({{3, 18}, {7, 18}});
        line({{11, 18}, {21, 18}});
        circle(9, 18, 2);
        break;
    }
}
} // namespace

QIcon icon(Icon shape) {
    if (shape == Icon::Codex)
        return QIcon(":/assets/codex.png");

    QIcon result;
    const auto palette = QApplication::palette();
    for (const int size : {18, 36, 54}) {
        for (const auto mode : {QIcon::Normal, QIcon::Disabled}) {
            QPixmap image(size, size);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            painter.setRenderHint(QPainter::Antialiasing);
            const auto color = mode == QIcon::Disabled ? palette.color(QPalette::Disabled, QPalette::ButtonText)
                                                       : palette.color(QPalette::Link);
            painter.setPen(QPen(color, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter.scale(size / 24.0, size / 24.0);
            drawIcon(painter, shape);
            painter.end();
            result.addPixmap(image, mode);
        }
    }
    return result;
}

QIcon entryIcon(bool folder) {
    if (QLatin1StringView(themeForBackground(qApp->palette().color(QPalette::Base)).id) == "aminka")
        return QIcon(folder ? ":/aminka/folder.svg" : ":/aminka/file.svg");
    return qApp->style()->standardIcon(folder ? QStyle::SP_DirIcon : QStyle::SP_FileIcon);
}

const ThemeList &themes() {
    static const ThemeList choices{{
        {"light", "Светлая", "#f4f6f1", "#ffffff", "#f5f8f3", "#d4ddd4",
            "#26362d", "#51695c", "#2b6b4d", "#cfe8d8", "#26362d", false,
            {"#6840a0", "#2b6b4d", "#a04a23", "#576c61", "#005994", "#445964"}},
        {"dark", "Тёмная", "#171e1d", "#202827", "#232d2a", "#39443f",
            "#e4ece6", "#a5b7ad", "#74c49c", "#345744", "#e4ece6", false,
            {"#cba9ff", "#a6db95", "#ffc284", "#96aca6", "#8fd6fd", "#c1cbd2"}},
        {"norton", "Norton Commander", "#080f39", "#091c6a", "#122979", "#55c8d6",
            "#e2f5ff", "#abc7ed", "#8ff1fa", "#67e4e6", "#061a49", true,
            {"#81f1ff", "#ffed9b", "#ffc3e5", "#a0b7e5", "#a9f6c6", "#cedcff"}},
        {"matrix", "Матрица", "#030b07", "#06100a", "#0a1a10", "#285634",
            "#a4f3af", "#7da88b", "#5dff88", "#145227", "#e0ffe6", true,
            {"#5dff88", "#c4f99a", "#e1ffbb", "#7da88b", "#76e8be", "#8eba98"}},
        {"aminka", "Aminka", "#20152f", "#2c1e42", "#32234b", "#594072",
            "#fff1e8", "#c5afd9", "#d4b0ff", "#7045a1", "#fff7ef", false,
            {"#e6b2ff", "#ffcbba", "#ff92ba", "#baa5d1", "#b6c8ff", "#e7d4ff"}}
    }};
    return choices;
}

const Theme &theme(const QString &id) {
    for (const auto &candidate : themes())
        if (id == candidate.id)
            return candidate;
    return themes().at(1);
}

const Theme &themeForBackground(const QColor &background) {
    for (const auto &candidate : themes())
        if (background == QColor(candidate.surface))
            return candidate;
    return themes().at(qGray(background.rgb()) < 128 ? 1 : 0);
}

SyntaxColors syntaxColors(const QColor &background) {
    const auto &matching = themeForBackground(background);
    SyntaxColors colors;
    for (size_t i = 0; i < colors.size(); ++i)
        colors[i] = QColor(matching.syntax[i]);
    return colors;
}

void apply(const Theme &colors) {
    static const QFont desktopFont = [] {
        const auto font = QApplication::font();
        qApp->setStyle(QStyleFactory::create("Fusion"));
        return font;
    }();

    QFont font = colors.terminal ? QFontDatabase::systemFont(QFontDatabase::FixedFont) : desktopFont;
    if (colors.terminal) {
        font.setStyleHint(QFont::Monospace);
        if (desktopFont.pointSizeF() > 0)
            font.setPointSizeF(desktopFont.pointSizeF());
    }

    QPalette palette = qApp->style()->standardPalette();
    palette.setColor(QPalette::Window, QColor(colors.background));
    palette.setColor(QPalette::Base, QColor(colors.surface));
    palette.setColor(QPalette::AlternateBase, QColor(colors.stripe));
    palette.setColor(QPalette::WindowText, QColor(colors.text));
    palette.setColor(QPalette::Text, QColor(colors.text));
    palette.setColor(QPalette::Button, QColor(colors.surface));
    palette.setColor(QPalette::ButtonText, QColor(colors.text));
    palette.setColor(QPalette::Highlight, QColor(colors.selection));
    palette.setColor(QPalette::HighlightedText, QColor(colors.selectionText));
    palette.setColor(QPalette::PlaceholderText, QColor(colors.muted));
    palette.setColor(QPalette::Disabled, QPalette::Text, QColor(colors.muted));
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(colors.muted));
    palette.setColor(QPalette::ToolTipBase, QColor(colors.surface));
    palette.setColor(QPalette::ToolTipText, QColor(colors.text));
    palette.setColor(QPalette::Link, QColor(colors.accent));

    QString css = QString(R"(
        QLabel#brand { font-size: 23px; font-weight: 650; color: %1; }
        QLabel#sidebarHeading { color: %2; font-weight: 600; padding-left: 4px; }
        QLabel#previewTitle { font-size: 16px; font-weight: 600; }
        QLabel#listingStatus { color: %2; padding: 3px 4px; }
        QListWidget { background: transparent; padding: 0; }
        QListWidget::item { min-height: 28px; padding-left: 4px; border-radius: %8px; }
        QListWidget#outgoingToCards::item, QListWidget#outgoingCcCards::item {
            padding: 3px 8px; margin-right: 4px; border: 1px solid %4; background: %5; color: %1; }
        QListWidget#outgoingToCards::item:hover, QListWidget#outgoingCcCards::item:hover {
            background: %3; border-color: %1; }
        QListWidget#outgoingToCards::item:selected, QListWidget#outgoingCcCards::item:selected {
            background: %6; color: %7; }
        QListWidget::item:hover, QToolButton:hover, QPushButton:hover { background: %3; }
        QToolButton, QPushButton { border: 1px solid %4; background: %5;
            border-radius: %8px; padding: 5px 8px; }
        QPushButton#codexChoice:checked { border: 2px solid %6; background: %3; }
        QToolButton:pressed, QPushButton:pressed { background: %6; color: %7; }
        QToolButton:disabled, QPushButton:disabled { color: %2; }
        QToolButton#qt_toolbar_ext_button { padding: 0; border: 0; }
        QFrame#performanceWidget { background: %5; border: 1px solid %4; border-radius: %8px; }
        QFrame#performanceWidget QToolButton { padding: 0px 4px; }
        QToolButton#quickCodexLimits { padding: 5px 4px; }
        QFrame#performanceWidget QProgressBar, QDialog#codexLimits QProgressBar { background: %3; border: 0; }
        QFrame#performanceWidget QProgressBar::chunk, QDialog#codexLimits QProgressBar::chunk { background: %1; }
        QDialog#codexLimits QLabel#limitReset { color: %2; }
        QLineEdit, QComboBox { min-height: 23px; border: 1px solid %4;
            border-radius: %8px; padding: 3px 7px; background: %5; }
        QLineEdit:focus, QComboBox:focus, QPushButton:focus, QToolButton:focus { border-color: %1; }
        QTabBar::tab { background: %5; border: 1px solid %4; border-radius: %8px;
            padding: 6px 12px; margin-right: 3px; min-width: 46px; }
        QTabBar::tab:selected { background: %6; color: %7; border-color: %1; }
        QTabWidget::pane { border: 0; top: 3px; }
        QToolBar { border: 0; spacing: 4px; padding: 1px 0; }
        QToolBar#fileActions > QToolButton { padding: 4px 6px; }
        QToolBar#fileActions > QToolButton::menu-indicator { image: none; }
        QHeaderView::section { border: 0; border-right: 1px solid %4;
            border-bottom: 1px solid %4; padding: 6px; background: %3; }
        QTableView, QTreeView, QTextBrowser, QPlainTextEdit { border: 1px solid %4;
            border-radius: %8px; }
        QMenu { background: %5; border: 1px solid %4; }
        QMenu::item:selected { background: %6; color: %7; }
        QSplitter::handle { background: %4; }
        QSplitter::handle:horizontal { width: 2px; margin: 3px 0; }
        QSplitter::handle:vertical { height: 2px; margin: 0 3px; }
        QStatusBar { color: %2; }
    )").arg(colors.accent, colors.muted, colors.stripe, colors.border, colors.surface,
             colors.selection, colors.selectionText, colors.terminal ? "0" : "5");

    if (colors.terminal) {
        css += QString(R"(
            QWidget#fileSidebar { border-left: 1px solid %1; }
            QStatusBar { border-top: 1px solid %1; }
            QScrollBar:vertical { background: %2; width: 11px; }
            QScrollBar:horizontal { background: %2; height: 11px; }
            QScrollBar::handle { background: %1; min-height: 20px; min-width: 20px; }
            QScrollBar::handle:hover { background: %3; }
            QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
            QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
        )").arg(colors.border, colors.background, colors.accent);
    }
    const QString id = colors.id;
    if (id == "norton") {
        css += R"(
            QTableView#fileList, QTreeView#codexFileTree, QTextBrowser#codexTranscript {
                border: 3px double #55c8d6;
            }
            QHeaderView::section { background: #102a84; color: #b7f5ff; }
            QToolBar#fileActions { border-bottom: 1px solid #55c8d6; padding-bottom: 4px; }
        )";
    } else if (id == "matrix") {
        css += R"(
            QTableView#fileList, QTreeView#codexFileTree, QTextBrowser#codexTranscript {
                border-left: 3px solid #2aaa52;
            }
            QHeaderView::section { color: #73e990; }
            QLabel#brand { color: #8aff9f; }
        )";
    } else if (id == "aminka") {
        palette.setColor(QPalette::LinkVisited, QColor("#f6a0c5"));
        palette.setColor(QPalette::BrightText, QColor("#ff9abc"));
        palette.setColor(QPalette::Light, QColor("#786098"));
        palette.setColor(QPalette::Midlight, QColor("#604782"));
        palette.setColor(QPalette::Mid, QColor(colors.border));
        palette.setColor(QPalette::Dark, QColor("#1b1129"));
        palette.setColor(QPalette::Shadow, QColor("#110b20"));
        css += R"(
            QLabel#brand, QLabel#previewTitle { color: #ffe4d7; }
            QLabel#sidebarHeading { color: #f3acca; }
            QLabel#listingStatus { color: #cfb8e3; }
            QToolButton, QPushButton, QLineEdit, QComboBox, QTabBar::tab { border-radius: 8px; }
            QToolButton:hover, QPushButton:hover, QListWidget::item:hover, QTabBar::tab:!selected:hover {
                background: #483068; border-color: #b48bdf;
            }
            QToolButton:pressed, QPushButton:pressed, QToolButton#navigationToggle:checked {
                background: #583380; border-color: #cb99fa;
            }
            QToolButton#sectionQuick, QToolButton#sectionFavorites, QToolButton#sectionExtensions {
                background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #503373, stop:1 #36234f);
                color: #ffe6e2; border-color: #664587; font-weight: 600;
            }
            QToolButton#sectionQuick:hover, QToolButton#sectionFavorites:hover, QToolButton#sectionExtensions:hover {
                border-color: #e5b3ff;
            }
            QTabBar::tab:selected {
                background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #68409b, stop:1 #823e79);
                border-color: #d29ae7; color: #fff3e8;
            }
            QTabBar::close-button { image: url(:/aminka/close.svg); border-radius: 7px; margin-right: 4px; }
            QTabBar::tab { margin-left: 2px; padding-right: 16px; }
            QWidget#textEditor QToolBar { icon-size: 18px; }
            QComboBox::drop-down { border: none; width: 22px; }
            QComboBox::down-arrow { image: url(:/aminka/chevron.svg); width: 14px; height: 14px; }
            QTabBar::close-button:hover { background: #a53162; }
            QHeaderView::section { color: #f0d7ff; background: #402960; border-color: #634888; }
            QTableView#fileList::item:hover:!selected, QTreeView::item:hover:!selected { background: #483168; }
            QTableView#fileList::item:selected { background: palette(highlight); color: palette(highlighted-text); }
            QSplitter::handle { background: transparent; }
            QScrollBar:vertical { width: 10px; background: #271a39; }
            QScrollBar:horizontal { height: 10px; background: #271a39; }
            QScrollBar::handle { background: #795799; border-radius: 5px; min-height: 22px; min-width: 22px; }
            QScrollBar::handle:hover { background: #b689df; }
            QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
            QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
        )";
    }

    qApp->setFont(font);
    qApp->setPalette(palette);
    qApp->setStyleSheet(css);
}
} // namespace Appearance
