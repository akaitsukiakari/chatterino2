// SPDX-FileCopyrightText: 2018 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <pajlada/signals/signal.hpp>
#include <QElapsedTimer>
#include <QTimer>

#include <cstdint>

namespace chatterino {

constexpr long unsigned GIF_FRAME_LENGTH = 20;

/// Time between two repaints while something on screen moves on its own, like
/// emote effects do. Frames of images change less often than this, but motion
/// visibly stutters if it's drawn less often than the screen refreshes.
constexpr long unsigned SMOOTH_FRAME_LENGTH = 16;

class GIFTimer
{
public:
    void initialize();

    pajlada::Signals::NoArgSignal signal;
    long unsigned position()
    {
        return this->position_;
    }

    /// The time in milliseconds that animations have been running for. Unlike
    /// position(), this follows the actual time instead of counting frames.
    long unsigned smoothPosition() const
    {
        return this->smoothPosition_;
    }

    /// Makes the timer repaint every SMOOTH_FRAME_LENGTH for a moment. To be
    /// called whenever something is painted that uses smoothPosition().
    void requestSmoothFrames()
    {
        this->smoothUntil_ = this->smoothPosition_ + 250;
    }

    /// Moves the animations forward by `elapsed` milliseconds.
    void advance(int64_t elapsed);

    void registerOpenOverlayWindow()
    {
        this->openOverlayWindows_++;
    }

    void unregisterOpenOverlayWindow()
    {
        assert(this->openOverlayWindows_ >= 1);
        this->openOverlayWindows_--;
    }

private:
    QTimer timer;
    QElapsedTimer clock_;
    long unsigned position_{};
    long unsigned smoothPosition_{};
    long unsigned smoothUntil_{};
    size_t openOverlayWindows_ = 0;
};

}  // namespace chatterino
