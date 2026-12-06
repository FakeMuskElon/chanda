#include "assistant_mascot.hpp"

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

namespace {
constexpr qreal width = 128;
constexpr qreal height = 152;

void drawClip(QPainter &p, const QRectF &bounds, qreal time, bool busy, qreal bounce, QPointF look) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(bounds.topLeft());
    const auto scale = qMin(bounds.width() / width, bounds.height() / height);
    p.translate((bounds.width() - width * scale) / 2, (bounds.height() - height * scale) / 2);
    p.scale(scale, scale);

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

    p.translate(64, 118);
    p.rotate(busy ? -7 + 4 * std::sin(time * 4.5) : 1.8 * std::sin(time * 2.5));
    p.translate(-64, -118 - bounce - (1 + std::sin(time * 2.5)));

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

    const qreal blinkPhase = std::fmod(time, 4.7);
    const auto openness = blinkPhase < 4.42 ? 1.0 :
        qMax(.11, std::abs(blinkPhase - 4.56) / .14);
    if (busy)
        look += QPointF(1.7 * std::sin(time * 3.2), -2.7);
    for (const QPointF eye : {QPointF(52, 57), QPointF(77, 54)}) {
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

    const auto browLift = busy ? 4.0 + 1.7 * std::sin(time * 4) : bounce * .23;
    QPainterPath brows(QPointF(41, 40 - browLift));
    brows.quadTo(47, 30 - browLift, 58, 35 - browLift);
    brows.moveTo(68, 34 - browLift);
    brows.quadTo(77, 27 - browLift, 85, 34 - browLift);
    p.setPen(QPen(QColor("#4b3442"), 4, Qt::SolidLine, Qt::RoundCap));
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
    p.restore();
}
} // namespace

AssistantMascot::AssistantMascot()
    : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint) {
    setObjectName("assistantMascot");
    setWindowTitle("Скрепка");
    setAccessibleName("Скрепка. Открыть чат помощника");
    setToolTip("Щёлкните, чтобы открыть чат. Перетащите, чтобы переместить.");
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAttribute(Qt::WA_QuitOnClose, false);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::OpenHandCursor);
    setFixedSize(134, 158);
    clock.start();
    animation.setInterval(33);
    connect(&animation, &QTimer::timeout, this, QOverload<>::of(&QWidget::update));
}

void AssistantMascot::drawPortrait(QPainter &painter, const QRectF &bounds) {
    drawClip(painter, bounds, 0, false, 0, {});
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
    if (responding && !active)
        responseEnded = clock.elapsed();
    responding = active;
    update();
}

void AssistantMascot::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    const auto time = clock.elapsed();
    const auto sinceReply = (time - responseEnded) / 650.0;
    const auto bounce = sinceReply < 1 ? 7 * std::sin(sinceReply * 3.141592653589793) : 0;
    QPointF look;
    if (underMouse()) {
        const auto offset = mapFromGlobal(QCursor::pos()) - rect().center();
        look = QPointF(qBound(-2.0, offset.x() / 25.0, 2.0), qBound(-2.0, offset.y() / 25.0, 2.0));
    }
    drawClip(painter, QRectF(rect()), time / 1000.0, responding, bounce, look);
}

void AssistantMascot::showEvent(QShowEvent *event) {
    animation.start();
    QWidget::showEvent(event);
}

void AssistantMascot::hideEvent(QHideEvent *event) {
    animation.stop();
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
    dragged = true;
    if (!nativeMove)
        move(dragOrigin + delta);
}

void AssistantMascot::mouseReleaseEvent(QMouseEvent *event) {
    if (event->button() != Qt::LeftButton || !pressed)
        return;
    pressed = false;
    setCursor(Qt::OpenHandCursor);
    if (!dragged)
        emit chatRequested();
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
    auto *hide = menu.addAction("Скрыть Скрепку");
    const auto *selected = menu.exec(event->globalPos());
    if (selected == open)
        emit chatRequested();
    else if (selected == hide)
        emit hideRequested();
}
