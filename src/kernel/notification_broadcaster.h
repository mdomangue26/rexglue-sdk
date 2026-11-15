/**
 * @file        kernel/notification_broadcaster.h
 *
 * @copyright   Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *              All rights reserved.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#pragma once

#include <functional>
#include <vector>

#include <rex/platform/lock_order.h>
#include <rex/kernel/object/notification_broadcaster.h>

#include "kernel/object_table.h"

namespace rex::kernel {

class KernelSettings;

class NotificationBroadcaster final : public INotificationBroadcaster {
 public:
  /**
   * @param table The object table the listeners live in.
   * @param settings Returns the kernel settings, or null when there are none.
   */
  NotificationBroadcaster(ObjectTable& table, std::function<const KernelSettings*()> settings);

  [[nodiscard]] Result<X_HANDLE> AddNotifyListener(u64 mask, u32 max_version) override;
  void BroadcastNotification(XNotificationID id, u32 data) override;

  /** Forgets every listener. */
  void Shutdown();

 private:
  void RegisterNotifyListener(u32 address, NotifyListenerObject& listener);

  ObjectTable& table_;
  std::function<const KernelSettings*()> settings_;
  rex::platform::RankedMutex mutex_{rex::platform::LockRank::kLeaf};
  /**
   * Guest addresses of the listener bodies. A broadcast drops one entry per address whose object
   * has left, so a new listener at a reused address keeps its own entry.
   */
  std::vector<u32> listeners_;
  bool has_notified_startup_ = false;
  bool has_notified_live_startup_ = false;
};

}  // namespace rex::kernel
