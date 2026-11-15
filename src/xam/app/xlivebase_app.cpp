/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2021 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 *
 * @modified    Tom Clay, 2026 - Adapted for ReXGlue runtime
 */

#include "xam/app/xam_apps.h"

#include <cstring>

#include "xam/enumerator_object.h"
#include <rex/logging/log_category.h>
#include "xam/categories.h"
#include <rex/platform/thread.h>
#include <rex/xam/title_lifecycle.h>
#include "xam/stub_log.h"

namespace rex {
namespace xam {

using namespace rex::kernel;
namespace apps {
using namespace rex::kernel;

XLiveBaseApp::XLiveBaseApp(const XAMKernelInterfaces& title) : rex::xam::XAMApplet(title, 0xFC) {}

kernel::X_HRESULT XLiveBaseApp::DispatchMessageSync(u32 message, u32 buffer_ptr,
                                                    u32 buffer_length) {
  auto buffer = membase_.TranslateVirtual(buffer_ptr);
  switch (message) {
    case 0x00058004: {
      REX_ASSERT(!buffer_length || buffer_length == 4);
      REXXAM_DEBUG("XLiveBaseGetLogonId({:08X})", buffer_ptr);
      memory::store<be_u32>(buffer + 0, 1);
      return kernel::X_E_SUCCESS;
    }
    case 0x00058006: {
      REX_ASSERT(!buffer_length || buffer_length == 4);
      REXXAM_DEBUG("XLiveBaseGetNatType({:08X})", buffer_ptr);
      // XONLINE_NAT_OPEN
      memory::store<be_u32>(buffer + 0, 1);
      return kernel::X_E_SUCCESS;
    }
    case 0x00058007: {
      // XOnlineGetServiceInfo(service_id, service_info_ptr). In this sync form buffer_ptr is the
      // service ID and buffer_length points to the X_ONLINE_SERVICE_INFO (0xC bytes). An error
      // here makes the title treat the Xbox Live services as unavailable.
      if (buffer_length) {
        u8* info = membase_.TranslateVirtual(buffer_length);
        std::memset(info, 0, 0xC);
        memory::store<be_u32>(info, buffer_ptr);
      }
      REXXAM_DEBUG("XOnlineGetServiceInfo(id={}, info={:08X}) -> success", buffer_ptr,
                   buffer_length);
      return kernel::X_E_SUCCESS;
    }
    case 0x00058020: {
      // XFriendsCreateEnumerator(task, args): an enumerable, empty friends list, so the title's
      // friends code gets a valid handle instead of E_FAIL. Live async calls pass an
      // XLIVE_ASYNC_TASK whose marshalled request (at +0x18) is an array of X_ARGUMENT_ENTRY
      // { u32 native_size; u64 value_ptr; }, 0x10 bytes each.
      const auto argument = [this](u32 request, u32 index) -> u32 {
        if (!request) {
          return 0;
        }
        const u32 value_ptr =
            static_cast<u32>(memory::load<be_u32>(membase_.TranslateVirtual(request + index * 0x10 + 8)));
        return value_ptr ? static_cast<u32>(memory::load<be_u32>(membase_.TranslateVirtual(value_ptr)))
                         : 0u;
      };
      const u32 request = buffer_ptr ? static_cast<u32>(memory::load<be_u32>(buffer + 0x18)) : 0u;
      const u32 user_index = argument(request, 0);
      const u32 amount = argument(request, 2);
      const u32 buffer_size_ptr = argument(request, 3);
      const u32 handle_ptr = argument(request, 4);
      REXXAM_DEBUG("XFriendsCreateEnumerator(user={}, amount={}, size_ptr={:08X}, handle_ptr={:08X})",
                   user_index, amount, buffer_size_ptr, handle_ptr);
      if (!handle_ptr) {
        return kernel::X_E_INVALIDARG;
      }
      memory::store<be_u32>(membase_.TranslateVirtual(handle_ptr), 0);
      if (buffer_size_ptr) {
        memory::store<be_u32>(membase_.TranslateVirtual(buffer_size_ptr), 0);
      }
      if (!amount) {
        return kernel::X_E_INVALIDARG;
      }
      // X_ONLINE_FRIEND is 0xC4 bytes. The list stays empty.
      EnumeratorObject friends(amount, 0xC4,
                               [](u32, u8*, u32* written_count) -> u32 {
                                 if (written_count) {
                                   *written_count = 0;
                                 }
                                 return kernel::X_ERROR_NO_MORE_FILES;
                               });
      kernel::X_HANDLE handle = kernel::kXInvalidHandleValue;
      const kernel::X_STATUS result = CreateEnumerator(
          &handle, EnumeratorInit{user_index, GetAppID(), 0x58021, 0x58022, 0}, std::move(friends));
      if (kernel::XFAILED(result)) {
        return result;
      }
      memory::store<be_u32>(membase_.TranslateVirtual(handle_ptr), handle);
      return kernel::X_E_SUCCESS;
    }
    case 0x00058023: {
      REX_XAM_STUB("CXLiveMessaging::XMessageGameInviteGetAcceptedInfo({:08X}, {:08X})", buffer_ptr,
                   buffer_length);
      return kernel::X_E_FAIL;
    }
    case 0x00058046: {
      REX_XAM_STUB("XLiveBaseUnk58046({:08X}, {:08X})", buffer_ptr, buffer_length);
      return kernel::X_E_SUCCESS;
    }
    case 0x00058037: {
      REXXAM_DEBUG("XPresenceInitialize({:08X}, {:08X})", buffer_ptr, buffer_length);
      return kernel::X_E_SUCCESS;
    }
    default:
      break;
  }
  REXXAM_FAIL(kernel::X_E_FAIL,
              "Unimplemented XLIVEBASE message app={:08X}, msg={:08X}, arg1={:08X}, "
              "arg2={:08X}",
              GetAppID(), message, buffer_ptr, buffer_length);
}

}  // namespace apps

}  // namespace xam
}  // namespace rex
