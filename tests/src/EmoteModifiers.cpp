// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "messages/Emote.hpp"
#include "messages/Image.hpp"
#include "messages/layouts/MessageLayoutContext.hpp"
#include "messages/layouts/MessageLayoutElement.hpp"
#include "messages/MessageElement.hpp"
#include "mocks/BaseApplication.hpp"
#include "mocks/EmoteController.hpp"
#include "singletons/helper/GifTimer.hpp"
#include "Test.hpp"

#include <QImage>
#include <QPainter>
#include <QPixmap>

using namespace chatterino;
using namespace emote_modifiers;

namespace {

constexpr int SIZE = 20;

class MockApplication : public mock::BaseApplication
{
public:
    EmoteController *getEmotes() override
    {
        return &this->emotes;
    }

    mock::EmoteController emotes;
};

/// Each corner has a color of its own, so that flips and turns are visible.
ImagePtr makeImage()
{
    QPixmap pixmap(SIZE, SIZE);
    QPainter painter(&pixmap);
    constexpr int half = SIZE / 2;
    painter.fillRect(0, 0, half, half, Qt::red);
    painter.fillRect(half, 0, half, half, Qt::green);
    painter.fillRect(0, half, half, half, Qt::blue);
    painter.fillRect(half, half, half, half, Qt::white);
    painter.end();
    return Image::fromResourcePixmap(pixmap);
}

struct Corners {
    QColor topLeft;
    QColor topRight;
    QColor bottomLeft;
    QColor bottomRight;

    bool operator==(const Corners &) const = default;
};

class EmoteModifiers : public ::testing::Test
{
public:
    /// Draws the test image with `flags`. Returns the size it takes up and
    /// the colors in its corners.
    std::pair<QSizeF, Corners> draw(uint32_t flags,
                                    std::vector<uint32_t> layerFlags = {},
                                    QSizeF imageSize = {SIZE, SIZE})
    {
        LayeredEmoteElement creator(std::vector<LayeredEmoteElement::Emote>{},
                                    MessageElementFlag::Emote);
        LayeredImageLayoutElement element(creator, {makeImage()}, {imageSize},
                                          imageSize, flags,
                                          std::move(layerFlags));
        element.setPosition({0, 0});

        const auto size = element.getRect().size();
        QImage canvas(size.toSize(), QImage::Format_ARGB32);
        canvas.fill(Qt::black);
        QPainter painter(&canvas);
        auto &base = static_cast<MessageLayoutElement &>(element);
        base.paint(painter, {});
        base.paintAnimated(painter, 0);
        painter.end();

        constexpr int inset = 4;
        const int right = canvas.width() - 1 - inset;
        const int bottom = canvas.height() - 1 - inset;
        return {size,
                {
                    .topLeft = canvas.pixelColor(inset, inset),
                    .topRight = canvas.pixelColor(right, inset),
                    .bottomLeft = canvas.pixelColor(inset, bottom),
                    .bottomRight = canvas.pixelColor(right, bottom),
                }};
    }

    MockApplication app;

    const QColor red{Qt::red};
    const QColor green{Qt::green};
    const QColor blue{Qt::blue};
    const QColor white{Qt::white};
};

}  // namespace

TEST_F(EmoteModifiers, None)
{
    const auto [size, corners] = this->draw(0);
    EXPECT_EQ(size, QSizeF(SIZE, SIZE));
    EXPECT_EQ(corners, (Corners{red, green, blue, white}));
}

TEST_F(EmoteModifiers, Wide)
{
    for (const auto flags : {WIDE, BTTV_WIDE})
    {
        const auto [size, corners] = this->draw(flags);
        EXPECT_EQ(size, QSizeF(SIZE * 2, SIZE));
        EXPECT_EQ(corners, (Corners{red, green, blue, white}));
    }
}

TEST_F(EmoteModifiers, Flip)
{
    EXPECT_EQ(this->draw(FLIP_X).second, (Corners{green, red, white, blue}));
    EXPECT_EQ(this->draw(FLIP_Y).second, (Corners{blue, white, red, green}));
    EXPECT_EQ(this->draw(FLIP_X | FLIP_Y).second,
              (Corners{white, blue, green, red}));
}

TEST_F(EmoteModifiers, Rotate)
{
    EXPECT_EQ(this->draw(ROTATE_RIGHT).second,
              (Corners{blue, red, white, green}));
    EXPECT_EQ(this->draw(ROTATE_LEFT).second,
              (Corners{green, white, red, blue}));
}

TEST_F(EmoteModifiers, WideAndFlipped)
{
    const auto [size, corners] = this->draw(WIDE | FLIP_X);
    EXPECT_EQ(size, QSizeF(SIZE * 2, SIZE));
    EXPECT_EQ(corners, (Corners{green, red, white, blue}));
}

TEST_F(EmoteModifiers, WideDoublesWidth)
{
    // also for emotes that are already wide, like many zero-width ones
    for (const auto flags : {WIDE, BTTV_WIDE})
    {
        EXPECT_EQ(this->draw(flags, {}, QSizeF(SIZE * 3, SIZE)).first,
                  QSizeF(SIZE * 6, SIZE));
    }
}

TEST_F(EmoteModifiers, SingleLayer)
{
    const auto [size, corners] = this->draw(0, {BTTV_WIDE | FLIP_X});
    EXPECT_EQ(size, QSizeF(SIZE * 2, SIZE));
    EXPECT_EQ(corners, (Corners{green, red, white, blue}));

    // together with an effect for all layers
    EXPECT_EQ(this->draw(FLIP_Y, {FLIP_X}).second,
              (Corners{white, blue, green, red}));
}

TEST_F(EmoteModifiers, OnlyOneLayerChanges)
{
    // The top layer covers the bottom half and is flipped, the one below isn't
    LayeredEmoteElement creator(std::vector<LayeredEmoteElement::Emote>{},
                                MessageElementFlag::Emote);
    LayeredImageLayoutElement element(
        creator, {makeImage(), makeImage()},
        {QSizeF(SIZE, SIZE), QSizeF(SIZE, SIZE / 2.0)}, QSizeF(SIZE, SIZE), 0,
        {0, FLIP_X});
    element.setPosition({0, 0});

    QImage canvas(SIZE, SIZE, QImage::Format_ARGB32);
    canvas.fill(Qt::black);
    QPainter painter(&canvas);
    static_cast<MessageLayoutElement &>(element).paint(painter, {});
    painter.end();

    EXPECT_EQ(canvas.pixelColor(4, 4), red);
    EXPECT_EQ(canvas.pixelColor(SIZE - 5, 4), green);
    EXPECT_EQ(canvas.pixelColor(4, SIZE - 2), white);
    EXPECT_EQ(canvas.pixelColor(SIZE - 5, SIZE - 2), blue);
}

TEST_F(EmoteModifiers, HueFollowsTime)
{
    const auto before = this->draw(RAINBOW).second;
    EXPECT_EQ(before, (Corners{red, green, blue, white}));

    // The colors change in every frame, white stays as it is
    this->app.emotes.getGIFTimer()->advance(SMOOTH_FRAME_LENGTH);
    const auto next = this->draw(RAINBOW).second;
    EXPECT_NE(next.topLeft, before.topLeft);
    EXPECT_EQ(next.bottomRight, white);
}

TEST(GIFTimer, FollowsTime)
{
    GIFTimer timer;
    int frames = 0;
    auto connection = timer.signal.connect([&] {
        frames++;
    });

    // Image frames keep their pace, no matter how often it's repainted
    for (int i = 0; i < 100; i++)
    {
        timer.advance(16);
    }
    EXPECT_EQ(timer.smoothPosition(), 1600);
    EXPECT_EQ(timer.position(), 1600);
    EXPECT_EQ(frames, 80);

    // a late repaint doesn't slow them down
    timer.advance(50);
    EXPECT_EQ(timer.smoothPosition(), 1650);
    EXPECT_EQ(timer.position(), 1640);

    // but there is no jump after being stuck
    timer.advance(60'000);
    EXPECT_EQ(timer.smoothPosition(), 1850);
}
