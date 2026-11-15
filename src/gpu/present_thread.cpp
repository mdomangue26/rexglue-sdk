/**
 * @file        gpu/present_thread.cpp
 * @brief       The present thread of GraphicsSystem
 *
 * @copyright   Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *              All rights reserved.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include <algorithm>
#include <cmath>
#include <thread>

#include <rex/logging/log_category.h>
#include <rex/platform/thread.h>

#include "gpu/graphics_state.h"

namespace rex::gpu {

namespace {

constexpr u32 kFrameWaitMs = 100;
constexpr auto kSkipDelay = std::chrono::milliseconds(5);
constexpr auto kSleepStep = std::chrono::milliseconds(20);

void SleepUntil(std::chrono::steady_clock::time_point deadline, const std::stop_token& stop) {
  while (!stop.stop_requested()) {
    const auto now = std::chrono::steady_clock::now();
    if (now >= deadline) {
      return;
    }
    std::this_thread::sleep_for(
        std::min<std::chrono::steady_clock::duration>(deadline - now, kSleepStep));
  }
}

/**
 * Holds a new title frame back until a fixed offset after the guest vblank it follows, like the
 * console's display flip, so frames reach the screen at even intervals however unevenly the
 * command processor finishes them.
 */
class GuestVblankPacer {
 public:
  void Wait(const FrameStatus& status, std::chrono::microseconds offset_setting,
            const std::stop_token& stop) {
    using Clock = std::chrono::steady_clock;
    const Clock::duration period = status.vblank_period;
    if (period <= Clock::duration::zero() || status.vblank_time == Clock::time_point{}) {
      last_target_ = {};
      return;
    }
    Clock::duration offset = period;
    if (offset_setting.count() > 0) {
      offset = std::min<Clock::duration>(offset_setting, period);
    }
    // The next present moment after the last one, anchored to the latest due vblank time.
    Clock::time_point target = status.vblank_time + offset;
    while (target <= last_target_ + period / 2) {
      target += period;
    }
    const Clock::time_point now = Clock::now();
    if (target - now > period * 2) {
      // The guest clock stalled or jumped: present now and resynchronize on the next frame.
      last_target_ = {};
      return;
    }
    // Sleep until shortly before the target and spin the rest: waking on a timer alone lands
    // tens to hundreds of microseconds late. On the Steam Deck CPU time comes out of the GPU's
    // power budget, so the spin stays short.
#if REX_PLATFORM_WIN32
    constexpr auto kWakeAhead = std::chrono::microseconds(1000);
#else
    constexpr auto kWakeAhead = std::chrono::microseconds(200);
#endif
    if (target - now > kWakeAhead) {
      rex::platform::SleepFor(
          std::chrono::duration_cast<std::chrono::microseconds>(target - now - kWakeAhead));
    }
    while (Clock::now() < target && !stop.stop_requested()) {
      std::this_thread::yield();
    }
    last_target_ = target;
  }

 private:
  std::chrono::steady_clock::time_point last_target_{};
};

/** Logs the intervals between paced presents every 5 seconds. */
class PacingStats {
 public:
  void Present(const FrameStatus& status) {
    using Clock = std::chrono::steady_clock;
    const Clock::time_point now = Clock::now();
    if (last_vblank_ != Clock::time_point{} && status.vblank_period > Clock::duration::zero()) {
      const auto vblanks = (status.vblank_time - last_vblank_) / status.vblank_period;
      if (vblanks > 1) {
        repeated_vblanks_ += static_cast<u32>(vblanks - 1);
      }
    }
    last_vblank_ = status.vblank_time;
    if (last_present_ != Clock::time_point{}) {
      const f64 ms = std::chrono::duration<f64, std::milli>(now - last_present_).count();
      sum_ms_ += ms;
      square_sum_ms_ += ms * ms;
      max_ms_ = std::max(max_ms_, ms);
      ++presents_;
    }
    last_present_ = now;
    if (window_start_ == Clock::time_point{}) {
      window_start_ = now;
    }
    if (now - window_start_ >= std::chrono::seconds(5) && presents_) {
      const f64 mean = sum_ms_ / presents_;
      const f64 stdev = std::sqrt(std::max(0.0, square_sum_ms_ / presents_ - mean * mean));
      REXGPU_INFO(
          "Paced presentation 5s: {} frames, interval {:.3f} ms mean, {:.3f} ms stdev, {:.3f} ms "
          "max, {} vblanks without a new frame",
          presents_, mean, stdev, max_ms_, repeated_vblanks_);
      presents_ = repeated_vblanks_ = 0;
      sum_ms_ = square_sum_ms_ = max_ms_ = 0.0;
      window_start_ = now;
    }
  }

 private:
  std::chrono::steady_clock::time_point last_present_{}, last_vblank_{}, window_start_{};
  u32 presents_ = 0, repeated_vblanks_ = 0;
  f64 sum_ms_ = 0.0, square_sum_ms_ = 0.0, max_ms_ = 0.0;
};

}  // namespace

void GraphicsSystem::State::PresentLoop(const std::stop_token& stop) {
  auto next_present = std::chrono::steady_clock::now();
  GuestVblankPacer pacer;
  PacingStats pacing_stats;
  while (!stop.stop_requested()) {
    const rex::gpu::FrameStatus status = driver->WaitForFrame(kFrameWaitMs);
    const GraphicsSettings& settings = owner.GetSettings();
    const bool paced = status.new_frame && settings.present_pace_to_guest_vblank.Get();
    if (status.new_frame) {
      CountFrame();
    }
    if (paced) {
      pacer.Wait(status, std::chrono::microseconds(settings.present_pacing_offset_us.Get()), stop);
    }

    bool resize = false;
    u32 new_width = 0;
    u32 new_height = 0;
    {
      std::lock_guard lock(resize_mutex);
      resize = resize_pending;
      new_width = width;
      new_height = height;
      resize_pending = false;
    }
    if (resize) {
      driver->ResizeSurface(new_width, new_height);
    }

    if (!driver->BeginPresent()) {
      SleepUntil(std::chrono::steady_clock::now() + kSkipDelay, stop);
      continue;
    }
    {
      std::lock_guard lock(hook_mutex);
      if (overlay_hook) {
        overlay_hook(*driver);
      }
    }
    driver->EndPresent();
    if (paced && settings.present_pacing_stats.Get()) {
      pacing_stats.Present(status);
    }

    const f64 limit = owner.GetSettings().frame_limit.Get();
    const auto now = std::chrono::steady_clock::now();
    if (limit > 0.0) {
      const auto period = std::chrono::duration_cast<std::chrono::steady_clock::duration>(
          std::chrono::duration<f64>(1.0 / limit));
      next_present += period;
      if (next_present + period < now) {
        next_present = now;
      }
      SleepUntil(next_present, stop);
    } else {
      next_present = now;
    }
  }
}

}  // namespace rex::gpu
