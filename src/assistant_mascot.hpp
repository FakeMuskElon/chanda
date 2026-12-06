#pragma once

#include <QElapsedTimer>
#include <QTimer>
#include <QWidget>
#include <optional>

class QPainter;

class AssistantMascot final : public QWidget {
    Q_OBJECT
public:
    AssistantMascot();
    static void drawPortrait(QPainter &painter, const QRectF &bounds);
    void showNear(const QWidget *anchor);
    void restorePosition(const QPoint &position);
    std::optional<QPoint> savedPosition() const { return lastPosition; }
    void setResponding(bool active);

signals:
    void chatRequested();
    void hideRequested();
    void positionChanged();

protected:
    void paintEvent(QPaintEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void moveEvent(QMoveEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;

private:
    QElapsedTimer clock;
    QTimer animation;
    std::optional<QPoint> lastPosition;
    QPoint pressPoint, dragOrigin;
    qint64 responseEnded = -1000;
    bool pressed = false, dragged = false, nativeMove = false, responding = false;
};
