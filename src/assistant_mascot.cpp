#include "assistant_mascot.hpp"
#include "bentwire_character.hpp"

#include <QApplication>
#include <QContextMenuEvent>
#include <QCursor>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QWindow>
#include <cmath>
#include <numbers>

namespace {
constexpr qreal drawingWidth = 128;
constexpr qreal drawingHeight = 152;

void drawShadow(QPainter &p) {
    QRadialGradient shadow(QPointF(63, 139), 29);
    shadow.setColorAt(0, QColor(22, 30, 45, 93));
    shadow.setColorAt(1, Qt::transparent);
    p.save();
    p.translate(0, 139);
    p.scale(1, .23);
    p.translate(0, -139);
    p.setPen(Qt::NoPen);
    p.setBrush(shadow);
    p.drawEllipse(QPointF(63, 139), 29, 29);
    p.restore();

}

void drawClip(QPainter &p) {
    QPainterPath wire(QPointF(72, 113));
    wire.lineTo(91, 47);
    wire.cubicTo(98, 25, 82, 13, 65, 16);
    wire.cubicTo(52, 18, 45, 28, 43, 40);
    wire.lineTo(30, 105);
    wire.cubicTo(23, 137, 67, 144, 74, 115);
    wire.lineTo(88, 59);
    wire.cubicTo(94, 40, 67, 34, 62, 52);
    wire.lineTo(50, 108);
    wire.cubicTo(47, 120, 61, 123, 65, 111);
    wire.lineTo(73, 78);

    QLinearGradient steel(29, 54, 91, 75);
    steel.setColorAt(0, QColor("#7a8496"));
    steel.setColorAt(.26, QColor("#f2f7ff"));
    steel.setColorAt(.49, QColor("#a5aec0"));
    steel.setColorAt(.74, QColor("#68768b"));
    steel.setColorAt(1, QColor("#e6edf9"));
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor("#263041"), 10, Qt::SolidLine, Qt::RoundCap));
    p.drawPath(wire);
    p.setPen(QPen(QBrush(steel), 7, Qt::SolidLine, Qt::RoundCap));
    p.drawPath(wire);
    p.save();
    p.translate(-1.1, -.6);
    p.setPen(QPen(QColor(246, 250, 255, 170), 1.35, Qt::SolidLine, Qt::RoundCap));
    p.drawPath(wire);
    p.restore();
    p.setPen(QPen(QColor("#ffb878"), 3.2, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(QPointF(45, 124), QPointF(53, 126));
}

void drawProfessor(QPainter &p) {
    p.setPen(QPen(QColor("#343742"), 2));
    p.setBrush(QColor("#6b826e"));
    p.drawRoundedRect(QRectF(25, 99, 78, 35), 16, 16);
    p.setBrush(QColor("#eee6d4"));
    p.drawPolygon(QPolygonF{{47, 105}, {80, 105}, {63, 130}});
    p.setBrush(QColor("#ac5b60"));
    p.drawPolygon(QPolygonF{{55, 111}, {64, 114}, {74, 109}, {74, 121}, {64, 117}, {55, 122}});

    QPainterPath hair(QPointF(33, 72));
    hair.cubicTo(16, 65, 26, 57, 14, 53);
    hair.cubicTo(26, 51, 15, 44, 13, 36);
    hair.cubicTo(29, 42, 27, 29, 21, 21);
    hair.cubicTo(38, 29, 33, 14, 44, 14);
    hair.cubicTo(51, 23, 58, 9, 64, 13);
    hair.cubicTo(72, 20, 84, 10, 89, 15);
    hair.cubicTo(90, 26, 102, 22, 111, 21);
    hair.cubicTo(103, 30, 104, 35, 116, 35);
    hair.cubicTo(113, 42, 107, 47, 117, 54);
    hair.cubicTo(102, 57, 113, 68, 96, 76);
    hair.closeSubpath();
    p.setBrush(QColor("#e9e9eb"));
    p.drawPath(hair);
    p.setBrush(QColor("#ce906c"));
    p.drawEllipse(QRectF(34, 31, 59, 79));
    p.setPen(QPen(QColor("#775447"), 1.4));
    p.drawLine(QPointF(57, 41), QPointF(70, 40));
    p.drawEllipse(QRectF(58, 70, 14, 11));
    QPainterPath moustache(QPointF(64, 84));
    moustache.cubicTo(53, 77, 45, 97, 40, 89);
    moustache.cubicTo(44, 101, 57, 93, 64, 91);
    moustache.cubicTo(76, 100, 87, 97, 89, 88);
    moustache.cubicTo(78, 94, 72, 79, 64, 84);
    p.setBrush(QColor("#f4efe7"));
    p.drawPath(moustache);
}

void drawFace(QPainter &p, qreal time, bool busy, qreal bounce, QPointF look, bool professor) {
    const qreal blinkPhase = std::fmod(time, 4.7);
    const auto openness = blinkPhase < 4.42 ? 1.0 :
        qMax(.11, std::abs(blinkPhase - 4.56) / .14);
    if (busy)
        look += QPointF(2.5 * std::sin(time * 4.2), -3);
    for (const QPointF eye : {QPointF(52, professor ? 61 : 57), QPointF(77, professor ? 60 : 54)}) {
        p.save();
        p.translate(eye);
        p.scale(1, openness);
        p.setPen(QPen(QColor("#334052"), 1.55));
        p.setBrush(QColor("#fffdf8"));
        p.drawEllipse(QPointF(), 12, 14);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#25232f"));
        const auto pupil = QPointF(2, 1) + look;
        p.drawEllipse(pupil, 4.6, 6);
        p.setBrush(Qt::white);
        p.drawEllipse(pupil - QPointF(1.25, 2), 1.5, 1.5);
        p.restore();
    }

    p.translate(0, professor ? 7 : 0);
    const auto browLift = busy ? 4.0 + 3 * std::sin(time * 6) : bounce * .45;
    QPainterPath brows(QPointF(41, 40 - browLift));
    brows.quadTo(47, 30 - browLift, 58, 35 - browLift);
    brows.moveTo(68, 34 - browLift);
    brows.quadTo(77, 27 - browLift, 85, 34 - browLift);
    p.setPen(QPen(professor ? QColor("#f2eee7") : QColor("#4b3442"), 4, Qt::SolidLine, Qt::RoundCap));
    p.setBrush(Qt::NoBrush);
    p.drawPath(brows);

    if (busy) {
        p.setPen(Qt::NoPen);
        for (int i = 0; i < 3; ++i) {
            const auto strength = (1 + std::sin(time * 7 - i)) / 2;
            p.setBrush(QColor(127, 105, 212, int(145 + strength * 100)));
            p.drawEllipse(QPointF(99 + i * 7, 23 - i * 2), 2 + strength, 2 + strength);
        }
    }
}
} // namespace

AssistantMascot::AssistantMascot()
    : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint) {
    setObjectName("assistantMascot");
    setProfessor(false);
    setToolTip("Щёлкните, чтобы открыть чат. Перетащите, чтобы переместить.");
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAttribute(Qt::WA_QuitOnClose, false);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setCursor(Qt::OpenHandCursor);
    setFixedSize(134, 158);
    clock.start();
    animation.setInterval(33);
    connect(&animation, &QTimer::timeout, this, QOverload<>::of(&QWidget::update));
}

void AssistantMascot::setProfessor(bool selected) {
    bentwire.reset();
    motion = Motion::None;
    professor = selected;
    setWindowTitle(professor ? "Эйнштейн" : "Скрепка");
    setAccessibleName(windowTitle() + ". Открыть чат помощника");
    react();
}

AssistantMascot::~AssistantMascot() = default;

bool AssistantMascot::setBentwireCharacter(const QString &name, const QString &path) {
    auto character = BentwireCharacter::load(path);
    if (!character)
        return false;
    bentwire = std::move(character);
    setWindowTitle(name);
    setAccessibleName(name + ". Открыть чат помощника");
    bentwire->play(responding ? BentwireCharacter::Action::Think : BentwireCharacter::Action::Show, clock.elapsed());
    update();
    return true;
}

void AssistantMascot::react() {
    if (clock.isValid() && clock.elapsed() - reactedAt >= 180) {
        reactedAt = clock.elapsed();
        if (bentwire && !responding && !dragged)
            bentwire->play(BentwireCharacter::Action::React, reactedAt);
        update();
    }
}

void AssistantMascot::showNear(const QWidget *anchor) {
    if (isVisible())
        return;
    auto *screen = lastPosition ? QGuiApplication::screenAt(*lastPosition + rect().center()) : nullptr;
    const auto offset = QPoint(width() + 26, height() + 24);
    if (!screen)
        screen = anchor->screen();
    if (screen) {
        const auto work = screen->availableGeometry();
        const auto desired = lastPosition && work.contains(*lastPosition + rect().center()) ?
            *lastPosition : work.bottomRight() - offset;
        lastPosition = QPoint(qBound(work.left(), desired.x(), qMax(work.left(), work.right() - width())),
                             qBound(work.top(), desired.y(), qMax(work.top(), work.bottom() - height())));
        move(*lastPosition);
    }
    show();
}

void AssistantMascot::restorePosition(const QPoint &position) {
    lastPosition = position;
}

void AssistantMascot::setResponding(bool active) {
    responding = active;
    if (bentwire) {
        bentwire->play(active ? BentwireCharacter::Action::Think : BentwireCharacter::Action::Reply, clock.elapsed());
        update();
        return;
    }
    react();
}

void AssistantMascot::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.fillRect(rect(), Qt::transparent);
    painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
    painter.setRenderHint(QPainter::Antialiasing);
    if (bentwire) {
        bentwire->draw(painter, QRectF(rect()), clock.elapsed());
        return;
    }
    painter.scale(width() / drawingWidth, height() / drawingHeight);
    const qreal time = clock.elapsed() / 1000.0;
    const auto manualTime = (clock.elapsed() - motionStarted) / 1000.0;
    if (motion != Motion::None && manualTime >= (motion == Motion::Think ? 3.0 : 1.0))
        motion = Motion::None;
    const bool thinking = motion == Motion::Think || (motion == Motion::None && responding);
    const auto sinceAction = (clock.elapsed() - reactedAt) / 570.0;
    const auto bounce = motion == Motion::Jump ? 19 * std::sin(manualTime * std::numbers::pi) :
        motion == Motion::None && sinceAction < 1 ? 12 * std::sin(sinceAction * std::numbers::pi) : 0;
    QPointF look;
    if (underMouse()) {
        const auto offset = mapFromGlobal(QCursor::pos()) - rect().center();
        look = QPointF(qBound(-4.0, offset.x() / 10.0, 4.0), qBound(-4.0, offset.y() / 10.0, 4.0));
    }
    drawShadow(painter);
    painter.translate(64, 131);
    const auto angle = motion == Motion::Nod ? 11 * std::sin(manualTime * 2 * std::numbers::pi) :
        thinking ? -7 + 7 * std::sin(time * 5) : 5 * std::sin(time * 2.8);
    painter.rotate(pressed && dragged ? 13 : angle);
    painter.translate(-64, -131 - bounce - (2 + 2 * std::sin(time * 2.8)));
    if (professor)
        drawProfessor(painter);
    else
        drawClip(painter);
    drawFace(painter, time, thinking, bounce, look, professor);
}

void AssistantMascot::enterEvent(QEnterEvent *event) {
    react();
    QWidget::enterEvent(event);
}

void AssistantMascot::showEvent(QShowEvent *event) {
    animation.start();
    if (bentwire)
        bentwire->play(responding ? BentwireCharacter::Action::Think : BentwireCharacter::Action::Show, clock.elapsed());
    else
        react();
    QWidget::showEvent(event);
}

void AssistantMascot::hideEvent(QHideEvent *event) {
    animation.stop();
    pressed = dragged = false;
    motion = Motion::None;
    if (bentwire)
        bentwire->stopManual(clock.elapsed());
    setCursor(Qt::OpenHandCursor);
    QWidget::hideEvent(event);
}

void AssistantMascot::closeEvent(QCloseEvent *event) {
    emit hideRequested();
    QWidget::closeEvent(event);
}

void AssistantMascot::moveEvent(QMoveEvent *event) {
    if (isVisible()) {
        lastPosition = pos();
        emit positionChanged();
    }
    QWidget::moveEvent(event);
}

void AssistantMascot::mousePressEvent(QMouseEvent *event) {
    if (event->button() != Qt::LeftButton)
        return;
    pressed = true;
    dragged = nativeMove = false;
    pressPoint = event->globalPosition().toPoint();
    dragOrigin = pos();
    setCursor(Qt::ClosedHandCursor);
}

void AssistantMascot::mouseMoveEvent(QMouseEvent *event) {
    if (!pressed || !(event->buttons() & Qt::LeftButton))
        return;
    const auto delta = event->globalPosition().toPoint() - pressPoint;
    if (!dragged && delta.manhattanLength() < QApplication::startDragDistance())
        return;
    if (!dragged && QGuiApplication::platformName().startsWith("wayland") && windowHandle())
        nativeMove = windowHandle()->startSystemMove();
    if (!dragged && bentwire && !responding)
        bentwire->play(BentwireCharacter::Action::Move, clock.elapsed());
    dragged = true;
    if (!nativeMove)
        move(dragOrigin + delta);
}

void AssistantMascot::mouseReleaseEvent(QMouseEvent *event) {
    if (event->button() != Qt::LeftButton || !pressed)
        return;
    pressed = false;
    setCursor(Qt::OpenHandCursor);
    if (!dragged) {
        react();
        emit chatRequested();
    } else {
        if (bentwire && !responding)
            bentwire->play(BentwireCharacter::Action::Idle, clock.elapsed());
        dragged = false;
    }
}

void AssistantMascot::keyPressEvent(QKeyEvent *event) {
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Space)
        emit chatRequested();
    else if (event->key() == Qt::Key_Escape)
        emit hideRequested();
    else
        QWidget::keyPressEvent(event);
}

void AssistantMascot::contextMenuEvent(QContextMenuEvent *event) {
    QMenu menu(this);
    auto *open = menu.addAction("Открыть чат");
    auto *switchCharacter = menu.addAction("Выбрать персонажа…");
    auto *animations = menu.addMenu("Анимации");
    animations->setObjectName("assistantAnimations");
    if (bentwire) {
        const auto names = bentwire->animationNames();
        if (names.isEmpty()) {
            animations->addAction("Нет анимаций")->setEnabled(false);
        } else {
            // Group long lists so every item is reachable without scrolling a desktop-sized menu.
            constexpr qsizetype pageSize = 18;
            for (qsizetype first = 0; first < names.size(); first += pageSize) {
                const auto last = qMin(first + pageSize, names.size());
                auto *group = names.size() <= pageSize ? animations :
                    animations->addMenu(QString("%1 – %2").arg(names.at(first), names.at(last - 1)));
                for (qsizetype i = first; i < last; ++i) {
                    const auto name = names.at(i);
                    group->addAction(QString(name).replace("&", "&&"), this, [this, name] {
                        bentwire->playNamed(name, clock.elapsed());
                        update();
                    });
                }
            }
        }
    } else {
        const QList<QPair<QString, Motion>> choices{
            {"Кивнуть", Motion::Nod}, {"Подпрыгнуть", Motion::Jump}, {"Задуматься", Motion::Think}};
        for (const auto &[label, choice] : choices) {
            animations->addAction(label, this, [this, choice] {
                motion = choice;
                motionStarted = clock.elapsed();
                update();
            });
        }
    }
    animations->addSeparator();
    animations->addAction("Остановить", this, [this] {
        motion = Motion::None;
        if (bentwire)
            bentwire->stopManual(clock.elapsed());
        update();
    });
    auto *hide = menu.addAction("Скрыть помощника");
    const auto *selected = menu.exec(event->globalPos());
    if (selected == open)
        emit chatRequested();
    else if (selected == switchCharacter)
        emit selectionRequested();
    else if (selected == hide)
        emit hideRequested();
}
