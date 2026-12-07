#include "bentwire_character.hpp"
#include "files.hpp"

#include <QBuffer>
#include <QDir>
#include <QImageReader>
#include <QPainter>
#include <QRandomGenerator>
#include <QTime>
#include <toml.hpp>

namespace {
constexpr int manifestLimit = 8 * 1024 * 1024;
constexpr int sheetLimit = 32 * 1024 * 1024;

QString string(const toml::node &node) {
    const auto value = node.value<std::string_view>().value_or(std::string_view{});
    return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

template<typename View>
QString string(const View &view) {
    const auto *node = view.node();
    return node ? string(*node) : QString{};
}

QSize dimensions(const toml::array *pair) {
    if (!pair || pair->size() != 2)
        return {};
    return {(*pair)[0].value_or(0), (*pair)[1].value_or(0)};
}

toml::table manifest(const QString &path) {
    const auto bytes = Files::archiveMember(path, "character.toml", manifestLimit);
    return toml::parse(std::string_view(bytes.constData(), bytes.size()));
}

QImage sheetImage(const QString &archive, const QString &name) {
    auto bytes = Files::archiveMember(archive, name, sheetLimit);
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer, "png");
    const auto size = reader.size();
    if (size.isEmpty() || qint64(size.width()) * size.height() > 32'000'000)
        return {};
    return reader.read();
}
} // namespace

QList<BentwireCharacter::Choice> BentwireCharacter::scan(const QString &folder) {
    QList<Choice> choices;
    for (const auto &file : QDir(folder).entryInfoList({"*.bwc"}, QDir::Files, QDir::Name | QDir::IgnoreCase)) {
        try {
            const auto data = manifest(file.absoluteFilePath());
            if (data["format"].value_or(0) != 1)
                continue;
            QString name;
            if (const auto *info = data["character"]["info"].as_array()) {
                for (const auto &entry : *info) {
                    if (const auto *row = entry.as_table()) {
                        const auto language = string((*row)["lang"]);
                        const auto label = string((*row)["name"]).simplified();
                        if (!label.isEmpty() && (name.isEmpty() || language == "en" || language.startsWith("en-")))
                            name = label;
                    }
                }
            }
            if (name.isEmpty())
                name = file.completeBaseName();
            else if (name.compare(file.completeBaseName(), Qt::CaseInsensitive) != 0)
                name = QString("%1 (%2)").arg(name, file.completeBaseName());
            choices.append({file.fileName(), name.left(100)});
        } catch (const toml::parse_error &) {
            continue;
        }
    }
    return choices;
}

std::unique_ptr<BentwireCharacter> BentwireCharacter::load(const QString &archive) {
    try {
        const auto data = manifest(archive);
        const auto family = string(data["family"]);
        const auto canvas = dimensions(data["character"]["canvas"].as_array());
        const auto *sheets = data["sheets"].as_array();
        if (data["format"].value_or(0) != 1 || (family != "agent" && family != "office97") ||
            canvas.isEmpty() || !sheets)
            return {};
        auto character = std::make_unique<BentwireCharacter>();
        character->canvas = canvas;
        character->office = family == "office97";

        struct Grid { int index, columns, count; QSize cell; const toml::array *sizes; };
        QHash<QString, Grid> grids;
        qint64 pixels = 0;
        for (const auto &entry : *sheets) {
            const auto *sheet = entry.as_table();
            if (!sheet)
                return {};
            const auto id = string((*sheet)["id"]);
            const auto cell = dimensions((*sheet)["cell"].as_array());
            const auto count = (*sheet)["count"].value_or(0);
            auto image = sheetImage(archive, string((*sheet)["file"]));
            pixels += qint64(image.width()) * image.height();
            if (id.isEmpty() || grids.contains(id) || cell.isEmpty() || image.isNull() || count <= 0 ||
                pixels > 50'000'000)
                return {};
            const auto columns = image.width() / cell.width();
            if (qint64(columns) * (image.height() / cell.height()) < count)
                return {};
            grids.insert(id, {int(character->sheets.size()), columns, count, cell, (*sheet)["sizes"].as_array()});
            character->sheets.append(std::move(image));
        }

        const auto readLayers = [&grids](const toml::array *layers) {
            QList<Layer> result;
            if (!layers)
                return result;
            for (const auto &entry : *layers) {
                const auto *rect = entry.as_array();
                if (rect && rect->size() != 3 && rect->size() != 5)
                    continue;
                const auto reference = rect ? string((*rect)[0]) : string(entry);
                const auto separator = reference.lastIndexOf(':');
                bool number = false;
                const auto tile = reference.mid(separator + 1).toInt(&number);
                const auto grid = grids.constFind(reference.left(separator));
                if (separator <= 0 || !number || grid == grids.cend() || tile < 0 || tile >= grid->count)
                    continue;
                auto size = grid->cell;
                if (grid->sizes && size_t(tile) < grid->sizes->size()) {
                    const auto actual = dimensions((*grid->sizes)[tile].as_array());
                    if (actual.isEmpty() || actual.width() > size.width() || actual.height() > size.height())
                        continue;
                    size = actual;
                }
                const QPoint origin((tile % grid->columns) * grid->cell.width(),
                                    (tile / grid->columns) * grid->cell.height());
                const QPoint position(rect ? (*rect)[1].value_or(0) : 0, rect ? (*rect)[2].value_or(0) : 0);
                const QSize target = rect && rect->size() == 5 ?
                    QSize((*rect)[3].value_or(0), (*rect)[4].value_or(0)) : size;
                if (!target.isEmpty())
                    result.append({grid->index, QRect(origin, size), QRectF(QRect(position, target))});
            }
            return result;
        };

        QHash<int, QList<Layer>> poses;
        if (const auto *table = data["poses"].as_table()) {
            for (const auto &[id, layers] : *table) {
                bool valid = false;
                const auto key = QString::fromUtf8(id.str().data(), id.str().size()).toInt(&valid);
                if (valid)
                    poses.insert(key, readLayers(layers.as_array()));
            }
        }
        character->rest = poses.value(data["office97"]["rest_pose"].value_or(-1));
        character->officeIdle = string(data["office97"]["idle"]).toLower();

        QList<Layer> firstPicture;
        if (const auto *animations = data["animations"].as_array()) {
            for (const auto &entry : *animations) {
                const auto *animation = entry.as_table();
                if (!animation)
                    continue;
                const auto *frames = (*animation)["frames"].as_array();
                const auto label = string((*animation)["name"]);
                const auto name = label.toLower();
                if (!frames || frames->empty() || name.isEmpty() || character->animations.contains(name))
                    continue;
                Animation result;
                for (const auto &raw : *frames) {
                    const auto *frame = raw.as_table();
                    Frame current;
                    if (frame) {
                        current.duration = qBound(0, (*frame)["ms"].value_or(100), 60000);
                        current.layers = (*frame)["pose"] ? poses.value((*frame)["pose"].value_or(-1)) :
                            readLayers((*frame)["layers"].as_array());
                        if (const auto *branches = (*frame)["branch"].as_array()) {
                            for (const auto &node : *branches) {
                                const auto *branch = node.as_array();
                                if (!branch || branch->size() < 2)
                                    continue;
                                const int target = (*branch)[0].value_or(-1);
                                if (target < 0 || size_t(target) >= frames->size())
                                    continue;
                                if (branch->size() == 3 && string((*branch)[1]) == "daypart")
                                    current.branches.append({target, 0, (*branch)[2].value_or(-1)});
                                else if (branch->size() == 2)
                                    current.branches.append({target, (*branch)[1].value_or(0)});
                            }
                        }
                    }
                    if (firstPicture.isEmpty() && !current.layers.isEmpty())
                        firstPicture = current.layers;
                    if (name == "restpose" && character->rest.isEmpty())
                        character->rest = current.layers;
                    result.append(std::move(current));
                }
                character->animations.insert(name, std::move(result));
                character->names.append(label);
            }
        }
        if (const auto *states = data["states"].as_table()) {
            for (const auto &[key, node] : *states) {
                const auto *values = node.as_array();
                if (!values)
                    continue;
                QStringList names;
                for (const auto &value : *values) {
                    const auto name = string(value).toLower();
                    if (character->animations.contains(name))
                        names.append(name);
                }
                character->states.insert(QString::fromUtf8(key.str().data(), key.str().size()).toLower(), names);
            }
        }
        if (character->rest.isEmpty())
            character->rest = firstPicture;
        return character->rest.isEmpty() ? nullptr : std::move(character);
    } catch (const toml::parse_error &) {
        return {};
    }
}

QStringList BentwireCharacter::candidates(Action event) const {
    switch (event) {
    case Action::Show: return {"showing", "show", "greeting", "greet"};
    case Action::Idle: return {officeIdle, "idlinglevel1", "idle1_1", "blink"};
    case Action::React: return {"alert", "getattention", "listening", "wave"};
    case Action::Think: return {"thinking", "think", "processing", "searching", "writing"};
    case Action::Reply: return {"explain", "acknowledge", "pleased", "gestureup"};
    case Action::Move: return {"movingright", "moveright", "lookright", "gestureright"};
    }
    return {};
}

void BentwireCharacter::play(Action event, qint64 now) {
    action = event;
    if (manual)
        return;
    playing = nullptr;
    frame = 0;
    nextFrame = now + 380;
    for (const auto &key : candidates(event)) {
        const auto choices = states.constFind(key);
        const auto name = choices != states.cend() && !choices->isEmpty() ?
            choices->at(QRandomGenerator::global()->bounded(int(choices->size()))) : key;
        const auto animation = animations.constFind(name);
        if (animation != animations.cend()) {
            start(animation.value(), now);
            break;
        }
    }
}

QStringList BentwireCharacter::animationNames() const {
    auto sorted = names;
    sorted.sort(Qt::CaseInsensitive);
    return sorted;
}

void BentwireCharacter::playNamed(const QString &name, qint64 now) {
    const auto animation = animations.constFind(name.toLower());
    if (animation == animations.cend())
        return;
    manual = true;
    start(animation.value(), now);
}

void BentwireCharacter::stopManual(qint64 now) {
    if (manual) {
        manual = false;
        play(action == Action::Think ? Action::Think : Action::Idle, now);
    }
}

void BentwireCharacter::start(const Animation &animation, qint64 now) {
    playing = &animation;
    frame = 0;
    nextFrame = now + playing->first().duration;
}

void BentwireCharacter::advance(qint64 now) {
    auto *random = QRandomGenerator::global();
    for (int steps = 0; playing && now >= nextFrame && steps < 80; ++steps) {
        const auto &current = playing->at(frame);
        auto target = frame + 1;
        auto roll = office ? 0 : random->bounded(100);
        for (const auto &branch : current.branches) {
            bool taken;
            if (branch.daypart >= 0) {
                const auto hour = QTime::currentTime().hour();
                const auto period = hour < 5 || hour >= 22 ? 3 : hour < 10 ? 0 : hour < 18 ? 1 : 2;
                taken = period == branch.daypart;
            } else if (office) {
                taken = branch.chance > 0 && random->bounded(32768) < branch.chance;
            } else {
                taken = roll < branch.chance;
                roll -= qMax(0, branch.chance);
            }
            if (taken) {
                target = branch.target;
                break;
            }
        }
        if (target >= playing->size()) {
            playing = nullptr;
            manual = false;
            nextFrame = now + (action == Action::Think ? 180 : 750);
            break;
        }
        frame = target;
        const auto &upcoming = playing->at(frame);
        nextFrame += upcoming.duration == 0 && !office && !upcoming.layers.isEmpty() ?
            32 : upcoming.duration;
    }
    if (!playing && now >= nextFrame)
        play(action == Action::Think ? Action::Think : Action::Idle, now);
}

void BentwireCharacter::draw(QPainter &painter, const QRectF &bounds, qint64 now) {
    advance(now);
    const auto scale = qMin(bounds.width() / canvas.width(), bounds.height() / canvas.height());
    painter.save();
    painter.translate(bounds.center() - QPointF(canvas.width() * scale / 2, canvas.height() * scale / 2));
    painter.scale(scale, scale);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    const auto &layers = playing ? playing->at(frame).layers : rest;
    for (const auto &layer : layers)
        painter.drawImage(layer.destination, sheets.at(layer.sheet), layer.source);
    painter.restore();
}
