// SPDX-FileCopyrightText: 2018 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "messages/layouts/MessageLayoutElement.hpp"

#include "Application.hpp"
#include "controllers/emotes/EmoteController.hpp"
#include "messages/Emote.hpp"
#include "messages/Image.hpp"
#include "messages/layouts/MessageLayoutContext.hpp"
#include "messages/MessageElement.hpp"
#include "providers/twitch/TwitchEmotes.hpp"
#include "singletons/helper/GifTimer.hpp"
#include "singletons/Settings.hpp"
#include "util/DebugCount.hpp"

#include <QCache>
#include <QCoreApplication>
#include <QDebug>
#include <QHash>
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QTransform>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <numbers>
#include <utility>

namespace {

const QChar RTL_EMBED(0x202B);

void alignRectBottomCenter(QRectF &rect, const QRectF &reference)
{
    QPointF newCenter(reference.center().x(),
                      reference.bottom() - (rect.height() / 2.0));
    rect.moveCenter(newCenter);
}

}  // namespace

namespace chatterino {

const QRectF &MessageLayoutElement::getRect() const
{
    return this->rect_;
}

MessageLayoutElement::MessageLayoutElement(MessageElement &creator, QSizeF size)
    : rect_(QPointF{}, size)
    , creator_(creator)
{
    DebugCount::increase(DebugObject::MessageLayoutElement);
}

MessageLayoutElement::~MessageLayoutElement()
{
    DebugCount::decrease(DebugObject::MessageLayoutElement);
}

MessageElement &MessageLayoutElement::getCreator() const
{
    return this->creator_;
}

void MessageLayoutElement::setPosition(QPointF point)
{
    this->rect_.moveTopLeft(point);
}

bool MessageLayoutElement::hasTrailingSpace() const
{
    return this->trailingSpace;
}

size_t MessageLayoutElement::getLine() const
{
    return this->line_;
}

void MessageLayoutElement::setLine(size_t line)
{
    this->line_ = line;
}

MessageLayoutElement *MessageLayoutElement::setTrailingSpace(bool value)
{
    this->trailingSpace = value;

    return this;
}

MessageLayoutElement *MessageLayoutElement::setLink(const Link &link)
{
    this->link_ = link;
    return this;
}

MessageLayoutElement *MessageLayoutElement::setText(const QString &_text)
{
    this->text_ = _text;
    return this;
}

Link MessageLayoutElement::getLink() const
{
    if (this->link_)
    {
        return *this->link_;
    }
    return this->creator_.getLink();
}

const QString &MessageLayoutElement::getText() const
{
    return this->text_;
}

FlagsEnum<MessageElementFlag> MessageLayoutElement::getFlags() const
{
    return this->creator_.getFlags();
}

int MessageLayoutElement::getWordId() const
{
    return this->wordId_;
}

void MessageLayoutElement::setWordId(int wordId)
{
    this->wordId_ = wordId;
}

//
// IMAGE
//

ImageLayoutElement::ImageLayoutElement(MessageElement &creator, ImagePtr image,
                                       QSizeF size)
    : MessageLayoutElement(creator, size)
    , image_(std::move(image))
{
    this->trailingSpace = creator.hasTrailingSpace();
}

void ImageLayoutElement::addCopyTextToString(QString &str, uint32_t from,
                                             uint32_t to) const
{
    const auto *emoteElement =
        dynamic_cast<EmoteElement *>(&this->getCreator());
    if (emoteElement)
    {
        str += emoteElement->getEmote()->getCopyString();
        str = TwitchEmotes::cleanUpEmoteCode(str);
        if (this->hasTrailingSpace() && to >= 2)
        {
            str += ' ';
        }
    }
}

size_t ImageLayoutElement::getSelectionIndexCount() const
{
    return this->trailingSpace ? 2 : 1;
}

void ImageLayoutElement::paint(QPainter &painter,
                               const MessageColors & /*messageColors*/)
{
    if (this->image_ == nullptr)
    {
        return;
    }

    auto pixmap = this->image_->pixmapOrLoad();
    if (pixmap && !this->image_->animated())
    {
        // fourtf: make it use qreal values
        painter.drawPixmap(QRectF(this->getRect()), *pixmap, QRectF());
    }
}

bool ImageLayoutElement::paintAnimated(QPainter &painter, qreal yOffset)
{
    if (this->image_ == nullptr)
    {
        return false;
    }

    if (this->image_->animated())
    {
        if (auto pixmap = this->image_->pixmapOrLoad())
        {
            auto rect = this->getRect();
            rect.moveTop(rect.y() + yOffset);
            painter.drawPixmap(QRectF(rect), *pixmap, QRectF());
            return true;
        }
    }
    return false;
}

int ImageLayoutElement::getMouseOverIndex(QPointF /*abs*/) const
{
    return 0;
}

qreal ImageLayoutElement::getXFromIndex(size_t index)
{
    if (index <= 0)
    {
        return this->getRect().left();
    }
    else if (index == 1)
    {
        // fourtf: remove space width
        return this->getRect().right();
    }
    else
    {
        return this->getRect().right();
    }
}

//
// MODIFIER IMAGE
//

ModifierImageLayoutElement::ModifierImageLayoutElement(MessageElement &creator,
                                                       EmotePtr modifier,
                                                       ImagePtr image,
                                                       QSizeF size)
    : ImageLayoutElement(creator, std::move(image), size)
    , modifier_(std::move(modifier))
{
}

const EmotePtr &ModifierImageLayoutElement::modifier() const
{
    return this->modifier_;
}

//
// LAYERED IMAGE
//

namespace {

/// The room an emote takes with the emote effects `flags`: the wide ones
/// make it wider, the others stay within what it had.
QSizeF modifierLayoutSize(QSizeF contentSize, uint32_t flags)
{
    using namespace chatterino::emote_modifiers;

    if ((flags & (WIDE | BTTV_WIDE)) != 0)
    {
        return {contentSize.width() * 2.0, contentSize.height()};
    }
    return contentSize;
}

/// How far the rainbow and party effects have turned the colors, in degrees.
qreal hueRotation(uint32_t flags, unsigned long time)
{
    using namespace chatterino::emote_modifiers;

    if ((flags & (RAINBOW | PARTY)) == 0)
    {
        return 0.0;
    }
    const auto duration = (flags & PARTY) != 0 ? 1500UL : 2000UL;
    return static_cast<qreal>(time % duration) * 360.0 /
           static_cast<qreal>(duration);
}

struct FilterColor {
    float red;
    float green;
    float blue;

    void clamp()
    {
        this->red = std::clamp(this->red, 0.F, 255.F);
        this->green = std::clamp(this->green, 0.F, 255.F);
        this->blue = std::clamp(this->blue, 0.F, 255.F);
    }

    float luminance() const
    {
        return (0.2126F * this->red) + (0.7152F * this->green) +
               (0.0722F * this->blue);
    }

    void sepia(float amount)
    {
        const auto [r, g, b] = *this;
        this->red += ((0.393F * r) + (0.769F * g) + (0.189F * b) - r) * amount;
        this->green +=
            ((0.349F * r) + (0.686F * g) + (0.168F * b) - g) * amount;
        this->blue += ((0.272F * r) + (0.534F * g) + (0.131F * b) - b) * amount;
        this->clamp();
    }

    void saturate(float amount)
    {
        const auto gray = this->luminance();
        this->red = gray + ((this->red - gray) * amount);
        this->green = gray + ((this->green - gray) * amount);
        this->blue = gray + ((this->blue - gray) * amount);
        this->clamp();
    }

    void scale(float amount)
    {
        this->red *= amount;
        this->green *= amount;
        this->blue *= amount;
        this->clamp();
    }

    void contrast(float amount)
    {
        this->red = ((this->red - 127.5F) * amount) + 127.5F;
        this->green = ((this->green - 127.5F) * amount) + 127.5F;
        this->blue = ((this->blue - 127.5F) * amount) + 127.5F;
        this->clamp();
    }
};

/// Applies the parts of the color effects that don't change over time.
QImage applyColorEffects(QImage image, uint32_t flags)
{
    using namespace chatterino::emote_modifiers;

    image = std::move(image).convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < image.height(); ++y)
    {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
        auto *line = reinterpret_cast<QRgb *>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x)
        {
            const auto pixel = line[x];
            const auto alpha = qAlpha(pixel);
            if (alpha == 0)
            {
                continue;
            }

            FilterColor color{
                .red = static_cast<float>(qRed(pixel)),
                .green = static_cast<float>(qGreen(pixel)),
                .blue = static_cast<float>(qBlue(pixel)),
            };
            if ((flags & CURSED) != 0)
            {
                const auto gray = color.luminance();
                color = {.red = gray, .green = gray, .blue = gray};
                color.scale(0.7F);
                color.contrast(2.5F);
            }
            if ((flags & HYPER_RED) != 0)
            {
                color.scale(0.2F);
                color.sepia(1.0F);
                color.scale(2.2F);
                color.contrast(3.0F);
                color.saturate(8.0F);
            }
            if ((flags & PARTY) != 0)
            {
                color.sepia(0.5F);
                color.saturate(2.5F);
            }
            line[x] = qRgba(static_cast<int>(color.red + 0.5F),
                            static_cast<int>(color.green + 0.5F),
                            static_cast<int>(color.blue + 0.5F), alpha);
        }
    }
    return std::move(image).convertToFormat(
        QImage::Format_ARGB32_Premultiplied);
}

/// Turns the colors like hue-rotate() in CSS, which the effects use in the
/// browser. It's done for every frame, so it has to be quick.
QImage rotateHue(QImage image, qreal degrees)
{
    image =
        std::move(image).convertToFormat(QImage::Format_ARGB32_Premultiplied);

    const auto radians = degrees * std::numbers::pi / 180.0;
    const auto cos = std::cos(radians);
    const auto sin = std::sin(radians);
    constexpr int one = 1 << 12;
    const auto fixed = [](qreal value) {
        return static_cast<int>(std::lround(value * one));
    };
    const std::array<int, 9> matrix{
        fixed(0.213 + (cos * 0.787) - (sin * 0.213)),
        fixed(0.715 - (cos * 0.715) - (sin * 0.715)),
        fixed(0.072 - (cos * 0.072) + (sin * 0.928)),
        fixed(0.213 - (cos * 0.213) + (sin * 0.143)),
        fixed(0.715 + (cos * 0.285) + (sin * 0.140)),
        fixed(0.072 - (cos * 0.072) - (sin * 0.283)),
        fixed(0.213 - (cos * 0.213) - (sin * 0.787)),
        fixed(0.715 - (cos * 0.715) + (sin * 0.715)),
        fixed(0.072 + (cos * 0.928) + (sin * 0.072)),
    };

    for (int y = 0; y < image.height(); ++y)
    {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
        auto *line = reinterpret_cast<QRgb *>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x)
        {
            const auto pixel = line[x];
            const int alpha = qAlpha(pixel);
            const int red = qRed(pixel);
            const int green = qGreen(pixel);
            const int blue = qBlue(pixel);
            const auto channel = [&](size_t row) {
                const auto value = (matrix[row] * red) +
                                   (matrix[row + 1] * green) +
                                   (matrix[row + 2] * blue) + (one / 2);
                // The colors are premultiplied, so alpha is the highest value.
                return std::clamp(value / one, 0, alpha);
            };
            line[x] = qRgba(channel(0), channel(3), channel(6), alpha);
        }
    }
    return image;
}

struct ColorEffectKey {
    qint64 pixmapCacheKey{};
    uint32_t flags{};

    bool operator==(const ColorEffectKey &) const = default;
};

size_t qHash(ColorEffectKey key, size_t seed = 0) noexcept
{
    return qHashMulti(seed, key.pixmapCacheKey, key.flags);
}

/// The results of applyColorEffects, by the frame they were made from.
QCache<ColorEffectKey, QPixmap> &colorEffectCache()
{
    constexpr int maxKiB = 16 * 1024;
    static QCache<ColorEffectKey, QPixmap> cache{maxKiB};
    static const bool registered = [] {
        // Pixmaps can't outlive the application.
        qAddPostRoutine([] {
            cache.clear();
        });
        return true;
    }();
    (void)registered;
    return cache;
}

/// `source` with the color effects in `flags`. `hue` is from hueRotation().
QPixmap applyColorModifiers(const QPixmap &source, uint32_t flags, qreal hue)
{
    using namespace chatterino::emote_modifiers;

    if (source.isNull() || (flags & COLORS) == 0)
    {
        return source;
    }

    auto result = source;
    if (const auto fixedFlags = flags & (PARTY | HYPER_RED | CURSED);
        fixedFlags != 0)
    {
        const ColorEffectKey key{
            .pixmapCacheKey = source.cacheKey(),
            .flags = fixedFlags,
        };
        auto &cache = colorEffectCache();
        if (const auto *cached = cache.object(key))
        {
            result = *cached;
        }
        else
        {
            result = QPixmap::fromImage(
                applyColorEffects(source.toImage(), fixedFlags));
            result.setDevicePixelRatio(source.devicePixelRatio());
            const auto bytes =
                static_cast<qsizetype>(result.width()) * result.height() * 4;
            cache.insert(key, new QPixmap(result), (bytes / 1024) + 1);
        }
    }
    if (hue != 0.0)
    {
        result = QPixmap::fromImage(rotateHue(result.toImage(), hue));
        result.setDevicePixelRatio(source.devicePixelRatio());
    }
    return result;
}

/// How an emote is moved and faded by its effects.
struct ModifierPose {
    QTransform transform;
    qreal opacity = 1.0;
};

/// The pose of an emote at `rect` with the emote effects `flags`. If it isn't
/// animated, the effects that move are left out.
ModifierPose modifierPose(uint32_t flags, const QRectF &contentRect,
                          bool animate, unsigned long time)
{
    using namespace chatterino::emote_modifiers;

    const auto animatedFlags = animate ? flags : 0;
    const auto cycle = [](unsigned long position, unsigned long duration) {
        return static_cast<qreal>(position % duration) /
               static_cast<qreal>(duration);
    };
    constexpr qreal pi = std::numbers::pi;

    qreal scaleX = 1.0;
    if ((flags & (WIDE | BTTV_WIDE)) != 0)
    {
        scaleX = 2.0;
    }
    qreal scaleY = 1.0;
    if ((flags & FLIP_X) != 0)
    {
        scaleX = -scaleX;
    }
    if ((flags & FLIP_Y) != 0)
    {
        scaleY = -scaleY;
    }

    qreal rotation = 0.0;
    if ((flags & ROTATE_90) != 0)
    {
        rotation += 90.0;
    }
    if ((flags & ROTATE_LEFT) != 0)
    {
        rotation -= 90.0;
    }
    if ((flags & ROTATE_RIGHT) != 0)
    {
        rotation += 90.0;
    }
    if ((animatedFlags & SPIN) != 0)
    {
        rotation += cycle(time, 1500) * 360.0;
    }

    QPointF translation;
    if ((animatedFlags & SLIDE) != 0)
    {
        const auto duration = static_cast<unsigned long>(
            std::clamp(contentRect.width() / 32.0 * 500.0, 250.0, 2000.0));
        translation.rx() += std::sin(cycle(time, duration) * pi * 2.0) *
                            contentRect.width() * 0.28;
    }
    if ((animatedFlags & (HYPER_RED | SHAKE)) != 0)
    {
        static constexpr std::array<QPointF, 10> ffzShake{
            QPointF{-2, 1}, QPointF{3, -2}, QPointF{-1, -3}, QPointF{2, 2},
            QPointF{-3, 0}, QPointF{1, 3},  QPointF{3, 1},   QPointF{-2, -1},
            QPointF{0, 2},  QPointF{1, -2},
        };
        translation += ffzShake.at((time / 10U) % ffzShake.size());
    }
    if ((animatedFlags & BTTV_SHAKE) != 0)
    {
        static constexpr std::array<QPointF, 10> bttvShakeSteps{
            QPointF{-1, 0}, QPointF{2, -1},  QPointF{-2, 1}, QPointF{1, 2},
            QPointF{0, -2}, QPointF{-2, -1}, QPointF{2, 1},  QPointF{-1, 2},
            QPointF{1, -1}, QPointF{0, 0},
        };
        translation += bttvShakeSteps.at((time / 50U) % bttvShakeSteps.size());
    }

    qreal opacity = 1.0;
    qreal animatedScaleX = 1.0;
    qreal animatedScaleY = 1.0;
    const bool appears = (animatedFlags & APPEAR) != 0;
    const bool leaves = (animatedFlags & LEAVE) != 0;
    const auto enter = [&](qreal progress) {
        progress = std::clamp(progress, 0.0, 1.0);
        const auto eased = 1.0 - std::pow(1.0 - progress, 3.0);
        opacity = progress;
        animatedScaleX = animatedScaleY =
            eased + (std::sin(progress * pi) * 0.04);
        translation.rx() -= (1.0 - eased) * contentRect.width() * 0.65;
    };
    const auto leave = [&](qreal progress) {
        progress = std::clamp(progress, 0.0, 1.0);
        const auto remaining = 1.0 - progress;
        opacity = remaining;
        animatedScaleX = remaining * std::cos(progress * pi);
        animatedScaleY = remaining;
        translation.rx() -= progress * contentRect.width() * 0.65;
    };
    if (appears && leaves)
    {
        const auto progress = cycle(time, 6000);
        if (progress < 0.1 || progress >= 0.925)
        {
            opacity = 0.0;
            animatedScaleX = animatedScaleY = 0.0;
        }
        else if (progress < 0.325)
        {
            enter((progress - 0.1) / 0.225);
        }
        else if (progress >= 0.7)
        {
            leave((progress - 0.7) / 0.225);
        }
    }
    else if (appears)
    {
        const auto progress = cycle(time, 3000);
        if (progress < 0.2)
        {
            opacity = 0.0;
            animatedScaleX = animatedScaleY = 0.0;
        }
        else if (progress < 0.65)
        {
            enter((progress - 0.2) / 0.45);
        }
    }
    else if (leaves)
    {
        const auto progress = cycle(time, 3000);
        if (progress >= 0.85)
        {
            opacity = 0.0;
            animatedScaleX = animatedScaleY = 0.0;
        }
        else if (progress >= 0.4)
        {
            leave((progress - 0.4) / 0.45);
        }
    }
    if ((animatedFlags & JAM) != 0)
    {
        const auto beat = std::sin(cycle(time, 600) * pi * 2.0);
        scaleX *= 1.0 + (beat * 0.08);
        scaleY *= 1.0 - (beat * 0.12);
        translation +=
            QPointF(beat * 3.0, std::cos(cycle(time, 600) * pi * 2.0) * 4.0);
        rotation += -2.5 + (beat * 5.5);
    }
    if ((animatedFlags & BOUNCE) != 0)
    {
        const auto progress = cycle(time, 500);
        const auto squash = std::sin(progress * pi);
        scaleX *= 1.0 + (squash * 0.2);
        scaleY *= 1.0 - (squash * 0.65);
        if (progress >= 0.25 && progress < 0.75)
        {
            scaleX = -scaleX;
        }
    }
    scaleX *= animatedScaleX;
    scaleY *= animatedScaleY;

    QTransform transform;
    auto origin = contentRect.center();
    if ((animatedFlags & BOUNCE) != 0)
    {
        origin.setY(contentRect.bottom());
    }
    transform.translate(origin.x() + translation.x(),
                        origin.y() + translation.y());
    transform.rotate(rotation);
    transform.scale(scaleX, scaleY);
    transform.translate(-origin.x(), -origin.y());

    return {
        .transform = transform,
        .opacity = std::clamp(opacity, 0.0, 1.0),
    };
}

/// The size of the box around all layers, with the effects of each layer.
QSizeF layersSize(const std::vector<QSizeF> &sizes, QSizeF largestSize,
                  const std::vector<uint32_t> &layerFlags)
{
    for (size_t i = 0; i < std::min(sizes.size(), layerFlags.size()); i++)
    {
        largestSize =
            largestSize.expandedTo(modifierLayoutSize(sizes[i], layerFlags[i]));
    }
    return largestSize;
}

}  // namespace

LayeredImageLayoutElement::LayeredImageLayoutElement(
    MessageElement &creator, std::vector<ImagePtr> images,
    std::vector<QSizeF> sizes, QSizeF largestSize, uint32_t modifierFlags,
    std::vector<uint32_t> layerFlags)
    : MessageLayoutElement(
          creator,
          modifierLayoutSize(layersSize(sizes, largestSize, layerFlags),
                             modifierFlags))
    , images_(std::move(images))
    , sizes_(std::move(sizes))
    , contentSize_(layersSize(this->sizes_, largestSize, layerFlags))
    , modifierFlags_(modifierFlags)
    , layerFlags_(std::move(layerFlags))
{
    this->layerFlags_.resize(this->images_.size());
    assert(this->images_.size() == this->sizes_.size());
    this->trailingSpace = creator.hasTrailingSpace();
}

bool LayeredImageLayoutElement::removesPreviousSpace() const
{
    return (this->modifierFlags_ & emote_modifiers::ZERO_SPACE) != 0;
}

void LayeredImageLayoutElement::addCopyTextToString(QString &str, uint32_t from,
                                                    uint32_t to) const
{
    const auto *layeredEmoteElement =
        dynamic_cast<LayeredEmoteElement *>(&this->getCreator());
    if (layeredEmoteElement)
    {
        // cleaning is taken care in call
        str += layeredEmoteElement->getCleanCopyString();
        if (this->hasTrailingSpace() && to >= 2)
        {
            str += ' ';
        }
    }
}

size_t LayeredImageLayoutElement::getSelectionIndexCount() const
{
    return this->trailingSpace ? 2 : 1;
}

void LayeredImageLayoutElement::paint(QPainter &painter,
                                      const MessageColors & /*messageColors*/)
{
    if (this->isModified())
    {
        // Something that moves is drawn in paintAnimated, in every frame.
        if (!this->needsAnimatedPaint())
        {
            this->paintModified(painter, 0);
        }
        return;
    }

    auto fullRect = QRectF(this->getRect());

    for (size_t i = 0; i < this->images_.size(); ++i)
    {
        auto &img = this->images_[i];
        if (img == nullptr)
        {
            continue;
        }

        auto pixmap = img->pixmapOrLoad();
        if (img->animated())
        {
            // As soon as we see an animated emote layer, we can stop rendering
            // the static emotes. The paintAnimated function will render any
            // static emotes layered on top of the first seen animated emote.
            return;
        }

        if (pixmap)
        {
            // Matching the web chat behavior, we center the emote within the overall
            // binding box. E.g. small overlay emotes like cvMask will sit in the direct
            // center of even wide emotes.
            auto &size = this->sizes_[i];
            QRectF destRect(0, 0, size.width(), size.height());
            alignRectBottomCenter(destRect, fullRect);

            painter.drawPixmap(destRect, *pixmap, QRectF());
        }
    }
}

bool LayeredImageLayoutElement::isModified() const
{
    const auto changesDrawing = [](uint32_t flags) {
        return (flags & ~emote_modifiers::ZERO_SPACE) != 0;
    };
    return changesDrawing(this->modifierFlags_) ||
           std::ranges::any_of(this->layerFlags_, changesDrawing);
}

bool LayeredImageLayoutElement::hasMovingEffect() const
{
    const auto moves = [](uint32_t flags) {
        return (flags & emote_modifiers::ANIMATED) != 0;
    };
    return moves(this->modifierFlags_) ||
           std::ranges::any_of(this->layerFlags_, moves);
}

bool LayeredImageLayoutElement::needsAnimatedPaint() const
{
    if (getSettings()->animateEmotes && this->hasMovingEffect())
    {
        return true;
    }
    return std::ranges::any_of(this->images_, [](const auto &image) {
        return image != nullptr && image->animated();
    });
}

void LayeredImageLayoutElement::paintModified(QPainter &painter, qreal yOffset)
{
    using namespace emote_modifiers;

    auto fullRect = QRectF(this->getRect());
    fullRect.translate(0, yOffset);
    QRectF contentRect(QPointF{}, this->contentSize_);
    contentRect.moveCenter(fullRect.center());

    const bool animate = getSettings()->animateEmotes;
    unsigned long time = 0;
    if (animate)
    {
        auto *timer = getApp()->getEmotes()->getGIFTimer();
        if (this->hasMovingEffect())
        {
            timer->requestSmoothFrames();
        }
        time = timer->smoothPosition();
    }
    const auto pose =
        modifierPose(this->modifierFlags_, contentRect, animate, time);

    painter.save();
    const auto baseOpacity = painter.opacity() * pose.opacity;
    painter.setWorldTransform(pose.transform, true);
    const auto baseTransform = painter.worldTransform();
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    for (size_t i = 0; i < this->images_.size(); ++i)
    {
        const auto &img = this->images_[i];
        if (img == nullptr)
        {
            continue;
        }
        if (auto pixmap = img->pixmapOrLoad())
        {
            // Like without effects, each layer is centered at the bottom of
            // the box around all of them.
            const auto &size = this->sizes_[i];
            QRectF destRect(0, 0, size.width(), size.height());
            alignRectBottomCenter(destRect, contentRect);

            const auto layerPose =
                modifierPose(this->layerFlags_[i], destRect, animate, time);
            painter.setOpacity(baseOpacity * layerPose.opacity);
            painter.setWorldTransform(layerPose.transform * baseTransform);

            const auto flags = this->modifierFlags_ | this->layerFlags_[i];
            painter.drawPixmap(
                destRect,
                applyColorModifiers(*pixmap, flags,
                                    hueRotation(animate ? flags : 0, time)),
                QRectF());
        }
    }
    painter.restore();
}

bool LayeredImageLayoutElement::paintAnimated(QPainter &painter, qreal yOffset)
{
    if (this->isModified())
    {
        if (!this->needsAnimatedPaint())
        {
            return false;
        }
        this->paintModified(painter, yOffset);
        return true;
    }

    auto fullRect = QRectF(this->getRect());
    fullRect.moveTop(fullRect.y() + yOffset);
    bool animatedFlag = false;

    for (size_t i = 0; i < this->images_.size(); ++i)
    {
        auto &img = this->images_[i];
        if (img == nullptr)
        {
            continue;
        }

        // If we have a static emote layered on top of an animated emote, we need
        // to render the static emote again after animating anything below it.
        if (img->animated() || animatedFlag)
        {
            if (auto pixmap = img->pixmapOrLoad())
            {
                // Matching the web chat behavior, we center the emote within the overall
                // binding box. E.g. small overlay emotes like cvMask will sit in the direct
                // center of even wide emotes.
                auto &size = this->sizes_[i];
                QRectF destRect(0, 0, size.width(), size.height());
                alignRectBottomCenter(destRect, fullRect);

                painter.drawPixmap(destRect, *pixmap, QRectF());
                animatedFlag = true;
            }
        }
    }
    return animatedFlag;
}

int LayeredImageLayoutElement::getMouseOverIndex(QPointF /*abs*/) const
{
    return 0;
}

qreal LayeredImageLayoutElement::getXFromIndex(size_t index)
{
    if (index <= 0)
    {
        return this->getRect().left();
    }
    else if (index == 1)
    {
        // fourtf: remove space width
        return this->getRect().right();
    }
    else
    {
        return this->getRect().right();
    }
}

//
// IMAGE WITH BACKGROUND
//
ImageWithBackgroundLayoutElement::ImageWithBackgroundLayoutElement(
    MessageElement &creator, ImagePtr image, QSizeF size, QColor color)
    : ImageLayoutElement(creator, std::move(image), size)
    , color_(color)
{
}

void ImageWithBackgroundLayoutElement::paint(
    QPainter &painter, const MessageColors & /*messageColors*/)
{
    if (this->image_ == nullptr)
    {
        return;
    }

    auto pixmap = this->image_->pixmapOrLoad();
    if (pixmap && !this->image_->animated())
    {
        painter.fillRect(QRectF(this->getRect()), this->color_);

        // fourtf: make it use qreal values
        painter.drawPixmap(QRectF(this->getRect()), *pixmap, QRectF());
    }
}

//
// IMAGE WITH CIRCLE BACKGROUND
//
ImageWithCircleBackgroundLayoutElement::ImageWithCircleBackgroundLayoutElement(
    MessageElement &creator, ImagePtr image, const QSize &imageSize,
    QColor color, int padding)
    : ImageLayoutElement(creator, image,
                         imageSize + QSize(padding, padding) * 2)
    , color_(color)
    , imageSize_(imageSize)
    , padding_(padding)
{
}

void ImageWithCircleBackgroundLayoutElement::paint(
    QPainter &painter, const MessageColors & /*messageColors*/)
{
    if (this->image_ == nullptr)
    {
        return;
    }

    auto pixmap = this->image_->pixmapOrLoad();
    if (pixmap && !this->image_->animated())
    {
        QRectF boxRect(this->getRect());
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QBrush(this->color_, Qt::SolidPattern));
        painter.drawEllipse(boxRect);

        QRectF imgRect;
        imgRect.setTopLeft(boxRect.topLeft());
        imgRect.setSize(this->imageSize_);
        imgRect.translate(this->padding_, this->padding_);

        painter.drawPixmap(imgRect, *pixmap, QRectF());
    }
}

//
// TEXT
//

TextLayoutElement::TextLayoutElement(MessageElement &_creator, QString &_text,
                                     QSizeF size, QColor _color,
                                     FontStyle _style, float _scale)
    : MessageLayoutElement(_creator, size)
    , color_(_color)
    , style_(_style)
    , scale_(_scale)
{
    this->setText(_text);
}

void TextLayoutElement::addCopyTextToString(QString &str, uint32_t from,
                                            uint32_t to) const
{
    str += this->getText().mid(from, to - from);

    if (this->hasTrailingSpace() && to > this->getText().length())
    {
        str += ' ';
    }
}

size_t TextLayoutElement::getSelectionIndexCount() const
{
    return this->getText().length() + (this->trailingSpace ? 1 : 0);
}

void TextLayoutElement::paint(QPainter &painter,
                              const MessageColors & /*messageColors*/)
{
    auto *app = getApp();
    QString text = this->getText();
    if (text.isRightToLeft() || this->reversedNeutral)
    {
        text.prepend(RTL_EMBED);
    }

    painter.setPen(this->color_);

    painter.setFont(app->getFonts()->getFont(this->style_, this->scale_));

    painter.drawText(
        QRectF(this->getRect().x(), this->getRect().y(), 10000, 10000), text,
        QTextOption(Qt::AlignLeft | Qt::AlignTop));
}

bool TextLayoutElement::paintAnimated(QPainter & /*painter*/, qreal /*yOffset*/)
{
    return false;
}

int TextLayoutElement::getMouseOverIndex(QPointF abs) const
{
    if (abs.x() < this->getRect().left())
    {
        return 0;
    }

    auto *app = getApp();

    auto metrics = app->getFonts()->getFontMetrics(this->style_, this->scale_);
    auto x = this->getRect().left();

    for (auto i = 0; i < this->getText().size(); i++)
    {
        auto &&text = this->getText();
        auto width = metrics.horizontalAdvance(this->getText()[i]);

        // accept mouse to be at only 50%+ of character width to increase index
        if (x + (width * 0.5) > abs.x())
        {
            if (text.size() > i + 1 &&
                QChar::isLowSurrogate(static_cast<char32_t>(text[i].unicode())))
            {
                i++;
            }

            return i;
        }

        x += width;
    }

    //    if (this->hasTrailingSpace() && abs.x() < this->getRect().right())
    //    {
    //        return this->getSelectionIndexCount() - 1;
    //    }

    return this->getSelectionIndexCount() - (this->hasTrailingSpace() ? 1 : 0);
}

qreal TextLayoutElement::getXFromIndex(size_t index)
{
    auto *app = getApp();

    auto metrics = app->getFonts()->getFontMetrics(this->style_, this->scale_);

    if (index <= 0)
    {
        return this->getRect().left();
    }
    else if (index < static_cast<size_t>(this->getText().size()))
    {
        qreal x = 0;
        for (size_t i = 0; i < index; i++)
        {
            x += metrics.horizontalAdvance(
                this->getText()[static_cast<QString::size_type>(i)]);
        }
        return x + this->getRect().left();
    }
    else
    {
        return this->getRect().right();
    }
}

// TEXT ICON
TextIconLayoutElement::TextIconLayoutElement(MessageElement &creator,
                                             const QString &_line1,
                                             const QString &_line2,
                                             float _scale, QSizeF size)
    : MessageLayoutElement(creator, size)
    , scale(_scale)
    , line1(_line1)
    , line2(_line2)
{
}

void TextIconLayoutElement::addCopyTextToString(QString &str, uint32_t from,
                                                uint32_t to) const
{
}

size_t TextIconLayoutElement::getSelectionIndexCount() const
{
    return this->trailingSpace ? 2 : 1;
}

void TextIconLayoutElement::paint(QPainter &painter,
                                  const MessageColors &messageColors)
{
    auto *app = getApp();

    QFont font = app->getFonts()->getFont(FontStyle::Tiny, this->scale);

    painter.setPen(messageColors.systemText);
    painter.setFont(font);

    QTextOption option;
    option.setAlignment(Qt::AlignHCenter);

    if (this->line2.isEmpty())
    {
        painter.drawText(this->getRect(), this->line1, option);
    }
    else
    {
        painter.drawText(
            QPointF{
                this->getRect().x(),
                this->getRect().y() + (this->getRect().height() / 2),
            },
            this->line1);
        painter.drawText(
            QPointF{
                this->getRect().x(),
                this->getRect().y() + this->getRect().height(),
            },
            this->line2);
    }
}

bool TextIconLayoutElement::paintAnimated(QPainter & /*painter*/,
                                          qreal /*yOffset*/)
{
    return false;
}

int TextIconLayoutElement::getMouseOverIndex(QPointF /*abs*/) const
{
    return 0;
}

qreal TextIconLayoutElement::getXFromIndex(size_t index)
{
    if (index <= 0)
    {
        return this->getRect().left();
    }
    else if (index == 1)
    {
        // fourtf: remove space width
        return this->getRect().right();
    }
    else
    {
        return this->getRect().right();
    }
}

ReplyCurveLayoutElement::ReplyCurveLayoutElement(MessageElement &creator,
                                                 qreal width, float thickness,
                                                 float radius,
                                                 float neededMargin)
    : MessageLayoutElement(creator, QSizeF(width, 0))
    , pen_(QColor("#888"), thickness, Qt::SolidLine, Qt::RoundCap)
    , radius_(radius)
    , neededMargin_(neededMargin)
{
}

void ReplyCurveLayoutElement::paint(QPainter &painter,
                                    const MessageColors & /*messageColors*/)
{
    QRectF paintRect(this->getRect());
    QPainterPath path;

    QRectF curveRect = paintRect.marginsRemoved(QMarginsF(
        this->neededMargin_, this->neededMargin_, 0, this->neededMargin_));

    // Make sure that our curveRect can always fit the radius curve
    if (curveRect.height() < this->radius_)
    {
        curveRect.setTop(curveRect.top() -
                         (this->radius_ - curveRect.height()));
    }

    QPointF bStartPoint(curveRect.left(), curveRect.top() + this->radius_);
    QPointF bEndPoint(curveRect.left() + this->radius_, curveRect.top());
    QPointF bControlPoint(curveRect.topLeft());

    // Draw line from bottom left to curve
    path.moveTo(curveRect.bottomLeft());
    path.lineTo(bStartPoint);

    // Draw curve path
    path.quadTo(bControlPoint, bEndPoint);

    // Draw line from curve to top right
    path.lineTo(curveRect.topRight());

    // Render curve
    painter.setPen(this->pen_);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.drawPath(path);
}

bool ReplyCurveLayoutElement::paintAnimated(QPainter & /*painter*/,
                                            qreal /*yOffset*/)
{
    return false;
}

int ReplyCurveLayoutElement::getMouseOverIndex(QPointF /*abs*/) const
{
    return 0;
}

qreal ReplyCurveLayoutElement::getXFromIndex(size_t index)
{
    if (index <= 0)
    {
        return this->getRect().left();
    }

    return this->getRect().right();
}

void ReplyCurveLayoutElement::addCopyTextToString(QString &str, uint32_t from,
                                                  uint32_t to) const
{
}

size_t ReplyCurveLayoutElement::getSelectionIndexCount() const
{
    return 1;
}

}  // namespace chatterino
