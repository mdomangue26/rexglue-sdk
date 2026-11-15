/**
 * @file        hid/sdl3/sdl3_input_driver.h
 * @brief       The SDL3 input driver and the rexhid-sdl3 provider (private to the module)
 *
 * @copyright   Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *              All rights reserved.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#pragma once

#include <filesystem>
#include <string>
#include <memory>
#include <span>
#include <string_view>

#include <rex/hid/input_driver.h>
#include <rex/hid/pad.h>
#include <rex/driver_context.h>
#include <rex/driver_registration.h>
#include <rex/driver_module.h>
#include <rex/setting.h>

namespace rex::hid::sdl3 {

/**
 * Pads through the SDL3 gamepad API. On Windows PadIdentity::xinput_slot is SDL's player index,
 * which SDL sets to the XInput slot for XInput pads.
 */
class SDL3InputDriver final : public IInputDriver, public SettingOwner {
 public:
  REX_SETTING(std::filesystem::path, mappings_file, "{app.root}/gamecontrollerdb.txt",
              "SDL gamepad mappings file", kInitOnly);

  // Controller button remapping: the game button (A, B, X, Y, LB, RB, LT, RT, Back, Start, LS,
  // RS, Up, Down, Left, Right, or None) that each physical button, trigger, stick press and
  // d-pad direction presses. Applied to every state read.
  REX_SETTING(std::string, padbind_a, "A", "Game button the controller's A presses");
  REX_SETTING(std::string, padbind_b, "B", "Game button the controller's B presses");
  REX_SETTING(std::string, padbind_x, "X", "Game button the controller's X presses");
  REX_SETTING(std::string, padbind_y, "Y", "Game button the controller's Y presses");
  REX_SETTING(std::string, padbind_lb, "LB", "Game button the controller's LB presses");
  REX_SETTING(std::string, padbind_rb, "RB", "Game button the controller's RB presses");
  REX_SETTING(std::string, padbind_lt, "LT", "Game button the controller's LT presses");
  REX_SETTING(std::string, padbind_rt, "RT", "Game button the controller's RT presses");
  REX_SETTING(std::string, padbind_back, "Back", "Game button the controller's Back presses");
  REX_SETTING(std::string, padbind_start, "Start", "Game button the controller's Start presses");
  REX_SETTING(std::string, padbind_ls, "LS", "Game button the controller's LS presses");
  REX_SETTING(std::string, padbind_rs, "RS", "Game button the controller's RS presses");
  REX_SETTING(std::string, padbind_up, "Up", "Game button the controller's Up presses");
  REX_SETTING(std::string, padbind_down, "Down", "Game button the controller's Down presses");
  REX_SETTING(std::string, padbind_left, "Left", "Game button the controller's Left presses");
  REX_SETTING(std::string, padbind_right, "Right", "Game button the controller's Right presses");

  SDL3InputDriver();

  std::string_view GetName() const override;
  [[nodiscard]] Result<void> Initialize(IDriverContext& context) override;
  void Shutdown() override;

  u64 GetDeviceRevision() const override;
  void EnumerateDevices(std::vector<PadDevice>& out) override;
  [[nodiscard]] Result<PadState> GetDeviceState(PadDeviceID id) override;
  [[nodiscard]] Result<PadCapabilities> GetDeviceCapabilities(PadDeviceID id) override;
  [[nodiscard]] u16 TakeDevicePresses(PadDeviceID id) override;
  [[nodiscard]] Result<void> SetDeviceVibration(PadDeviceID id,
                                                const PadVibration& vibration) override;

 private:
  /** Applies the padbind settings to a pad's state, physical to game. */
  void RemapPad(PadState& pad) const;

  struct State;
  std::shared_ptr<State> state_;
};

class SDL3InputProvider final : public IModule, public IDriverModule {
 public:
  REX_MODULE_SERVES(::rex::IDriverModule)

  std::string_view GetName() const override;
  [[nodiscard]] Result<void> Connect(IInterfaceFactory& factory) override;
  void Disconnect() override;
  [[nodiscard]] Result<void> Init() override;
  void Shutdown() override;
  IInterface* QueryInterface(std::string_view name, u32 version) override {
    return FindModuleInterface<IDriverModule>(*this, name, version);
  }
  std::span<const DriverRegistration> GetDrivers() const override;
};

}  // namespace rex::hid::sdl3
