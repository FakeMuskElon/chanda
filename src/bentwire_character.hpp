#pragma once

#include <QHash>
#include <QImage>
#include <QList>
#include <QStringList>
#include <memory>

class QPainter;

class BentwireCharacter {
public:
    enum class Action { Show, Idle, React, Think, Reply, Move };
    struct Choice { QString file, name; };

    static QList<Choice> scan(const QString &folder);
    static std::unique_ptr<BentwireCharacter> load(const QString &archive);
    QStringList animationNames() const;
    void playNamed(const QString &name, qint64 now);
    bool playingManually() const { return manual; }
    void stopManual(qint64 now);
    void play(Action action, qint64 now);
    void draw(QPainter &painter, const QRectF &bounds, qint64 now);

private:
    struct Layer { int sheet; QRect source; QRectF destination; };
    struct Branch { int target, chance, daypart = -1; };
    struct Frame { QList<Layer> layers; QList<Branch> branches; int duration = 0; };
    using Animation = QList<Frame>;

    QStringList candidates(Action action) const;
    void start(const Animation &animation, qint64 now);
    void advance(qint64 now);

    QSize canvas;
    QList<QImage> sheets;
    QList<Layer> rest;
    QHash<QString, Animation> animations;
    QStringList names;
    QHash<QString, QStringList> states;
    QString officeIdle;
    bool office = false;
    bool manual = false;
    Action action = Action::Idle;
    const Animation *playing = nullptr;
    qsizetype frame = 0;
    qint64 nextFrame = 0;
};
