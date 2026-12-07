#pragma once

#include <QElapsedTimer>
#include <QTimer>
#include <QWidget>
#include <memory>
#include <optional>

class BentwireCharacter;

class AssistantMascot final : public QWidget {
    Q_OBJECT
public:
    AssistantMascot();
    ~AssistantMascot() override;
    void setProfessor(bool selected);
    bool setBentwireCharacter(const QString &name, const QString &path);
    void react();
    void showNear(const QWidget *anchor);
    void restorePosition(const QPoint &position);
    std::optional<QPoint> savedPosition() const { return lastPosition; }
    void setResponding(bool active);

signals:
    void chatRequested();
    void selectionRequested();
    void hideRequested();
    void positionChanged();

protected:
    void paintEvent(QPaintEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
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
    enum class Motion { None, Nod, Jump, Think };
    QElapsedTimer clock;
    QTimer animation;
    std::unique_ptr<BentwireCharacter> bentwire;
    std::optional<QPoint> lastPosition;
    QPoint pressPoint, dragOrigin;
    qint64 reactedAt = -1000;
    qint64 motionStarted = 0;
    Motion motion = Motion::None;
    bool pressed = false, dragged = false, nativeMove = false, responding = false, professor = false;
};
