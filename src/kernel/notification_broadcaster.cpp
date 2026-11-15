#include "kernel/notification_broadcaster.h"

#include <algorithm>
#include <mutex>
#include <utility>

#include <rex/kernel/kernel_settings.h>

#include <rex/logging/log_category.h>
#include <rex/kernel/object/notification_broadcaster.h>
#include <rex/kernel/object/notify_listener_object.h>

namespace rex::kernel {

NotificationBroadcaster::NotificationBroadcaster(ObjectTable& table,
                                                 std::function<const KernelSettings*()> settings)
    : table_(table), settings_(std::move(settings)) {}

Result<X_HANDLE> NotificationBroadcaster::AddNotifyListener(u64 mask, u32 max_version) {
  ObjectBlock block = table_.AllocateObjectBlock(
      kNotifyListenerObjectSize, ObjectType::kNotifyListener, ObjectBlockHeap::kSystem);
  if (!block.address) {
    return Err<X_HANDLE>(StatusError(X_STATUS_NO_MEMORY));
  }
  Result<X_HANDLE> added =
      table_.Emplace<NotifyListenerObject>(AddOptions{{}, block}, mask, max_version);
  if (added) {
    if (auto listener = table_.Get<NotifyListenerObject>(*added)) {
      RegisterNotifyListener(listener.GetGuestAddress(), *listener);
    }
  }
  return added;
}

void NotificationBroadcaster::RegisterNotifyListener(u32 address, NotifyListenerObject& listener) {
  std::lock_guard lock(mutex_);
  listeners_.push_back(address);
  if (!has_notified_startup_ && listener.mask & 0x00000001) {
    has_notified_startup_ = true;
    listener.Enqueue(0x00000009, 1);
    listener.Enqueue(0x00000009, 0);
    listener.Enqueue(0x0000000A, 1);
    listener.Enqueue(0x0000000A, 1);
    listener.Enqueue(0x00000012, 0);
    listener.Enqueue(0x00000012, 0);
    listener.Enqueue(0x00000013, 0);
    listener.Enqueue(0x00000013, 0);
  }

  const KernelSettings* settings = settings_ ? settings_() : nullptr;
  const bool net_log = settings && settings->net_log.Get();
  if (net_log) {
    REXSYS_INFO("[net] RegisterNotifyListener mask={:016X} live_sent={}", listener.mask,
                has_notified_live_startup_);
  }

  // Xbox Live startup notifications. Without "live connection changed" (0x02000001), titles such
  // as 4E4D07D3 get stuck in their online menus waiting for the sign in to complete.
  if (!has_notified_live_startup_ && listener.mask & 0x00000002) {
    has_notified_live_startup_ = true;
    const bool live = settings && settings->fake_xbox_live.Get();
    listener.Enqueue(0x02000001, live ? 0x001510F0u : 0x001510F1u);
    listener.Enqueue(0x02000009, 0);
  }

  // A listener for both system and Live events (mask 3) also expects a sign in changed event
  // once the Live sign in is done; without it titles such as 4D5307D4 never finish "signing in".
  if (listener.mask == 0x00000003) {
    listener.Enqueue(0x0000000A, 1);
  }
}

void NotificationBroadcaster::BroadcastNotification(XNotificationID id, u32 data) {
  std::vector<u32> snapshot;
  {
    std::lock_guard lock(mutex_);
    REXSYS_DEBUG("BroadcastNotification(id={:#x}, data={}) to {} listeners", static_cast<u32>(id),
                 data, listeners_.size());
    if (const KernelSettings* settings = settings_ ? settings_() : nullptr;
        settings && settings->net_log.Get()) {
      REXSYS_INFO("[net] BroadcastNotification id={:08X} data={} to {} listeners",
                  static_cast<u32>(id), data, listeners_.size());
    }
    snapshot = listeners_;
  }
  std::ranges::sort(snapshot);
  snapshot.erase(std::ranges::unique(snapshot).begin(), snapshot.end());
  std::vector<u32> gone;
  for (u32 address : snapshot) {
    if (auto listener = Pinned<NotifyListenerObject>(table_.GetByAddress(address))) {
      listener->Enqueue(id, data);
    } else {
      gone.push_back(address);
    }
  }
  if (!gone.empty()) {
    std::lock_guard lock(mutex_);
    for (u32 address : gone) {
      if (auto it = std::ranges::find(listeners_, address); it != listeners_.end()) {
        listeners_.erase(it);
      }
    }
  }
}

void NotificationBroadcaster::Shutdown() {
  std::lock_guard lock(mutex_);
  listeners_.clear();
}

}  // namespace rex::kernel
