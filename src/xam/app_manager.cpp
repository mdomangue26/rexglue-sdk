/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2020 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 *
 * @modified    Tom Clay, 2026 - Adapted for ReXGlue runtime
 */

#include "xam/xam_module.h"
#include "xam/categories.h"
#include <rex/kernel/title_runtime.h>
#include <rex/xam/app_manager.h>
#include <rex/xam/title_lifecycle.h>

namespace rex::xam {

XAMApplet::XAMApplet(const XAMKernelInterfaces& title, u32 app_id)
    : title_(title), membase_(title.membase), app_id_(app_id) {}

void AppManager::RegisterApp(std::unique_ptr<XAMApplet> app) {
  REX_ASSERT(app_lookup_.count(app->GetAppID()) == 0);
  app_lookup_.insert({app->GetAppID(), app.get()});
  apps_.push_back(std::move(app));
}

namespace {

/** Logs an app message and its result when kernel.xam_message_log is on. */
void LogMessage(const char* kind, u32 app_id, u32 message, u32 buffer_ptr, u32 buffer_length,
                rex::kernel::X_HRESULT result) {
  const XAMSettings& settings = GetXAMSettings();
  if (settings.xam_message_log && settings.xam_message_log->Get()) {
    REXXAM_INFO("[xmsg] {} app={:02X} msg={:08X} buf={:08X} len={} -> {:08X}", kind, app_id,
                message, buffer_ptr, buffer_length, static_cast<u32>(result));
  }
}

}  // namespace

rex::kernel::X_HRESULT AppManager::DispatchMessageSync(u32 app_id, u32 message, u32 buffer_ptr,
                                                       u32 buffer_length) {
  XAMApplet* app;
  {
    auto it = app_lookup_.find(app_id);
    if (it == app_lookup_.end()) {
      return rex::kernel::X_E_NOTFOUND;
    }
    app = it->second;
  }
  const rex::kernel::X_HRESULT result = app->DispatchMessageSync(message, buffer_ptr, buffer_length);
  LogMessage("sync", app_id, message, buffer_ptr, buffer_length, result);
  return result;
}

rex::kernel::X_HRESULT AppManager::DispatchMessageAsync(u32 app_id, u32 message, u32 buffer_ptr,
                                                        u32 buffer_length) {
  XAMApplet* app;
  {
    auto it = app_lookup_.find(app_id);
    if (it == app_lookup_.end()) {
      return rex::kernel::X_E_NOTFOUND;
    }
    app = it->second;
  }
  const rex::kernel::X_HRESULT result = app->DispatchMessageSync(message, buffer_ptr, buffer_length);
  LogMessage("async", app_id, message, buffer_ptr, buffer_length, result);
  return result;
}

}  // namespace rex::xam
