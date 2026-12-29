// SPDX-FileCopyrightText: 2018 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "singletons/helper/GifTimer.hpp"

#include "Application.hpp"
#include "singletons/Settings.hpp"
#include "singletons/WindowManager.hpp"

#include <QApplication>

#include <algorithm>

namespace chatterino {

void GIFTimer::initialize()
{
    this->timer.setInterval(GIF_FRAME_LENGTH);
    this->timer.setTimerType(Qt::PreciseTimer);

    getSettings()->animateEmotes.connect([this](bool enabled, auto) {
        if (enabled)
        {
            this->clock_.start();
            this->timer.start();
        }
        else
        {
            this->timer.stop();
        }
    });

    QObject::connect(&this->timer, &QTimer::timeout, [this] {
        if (getSettings()->animationsWhenFocused &&
            this->openOverlayWindows_ == 0 &&
            QApplication::activeWindow() == nullptr)
        {
            this->clock_.start();
            return;
        }

        this->advance(this->clock_.restart());

        const auto interval = static_cast<int>(
            this->smoothPosition_ < this->smoothUntil_ ? SMOOTH_FRAME_LENGTH
                                                       : GIF_FRAME_LENGTH);
        if (this->timer.interval() != interval)
        {
            this->timer.setInterval(interval);
        }

        getApp()->getWindows()->repaintGifEmotes();
    });
}

void GIFTimer::advance(int64_t elapsed)
{
    // Don't try to catch up if the application was stuck for longer.
    constexpr int64_t maxElapsed = 200;

    this->smoothPosition_ += std::clamp<int64_t>(elapsed, 0, maxElapsed);
    while (this->smoothPosition_ - this->position_ >= GIF_FRAME_LENGTH)
    {
        this->position_ += GIF_FRAME_LENGTH;
        this->signal.invoke();
    }
}

}  // namespace chatterino
