// What the generated LCS code asks its host for, answered for a plugin run under PPSSPP: PPSSPP owns the window,
// input and frame pacing, so the desktop host's mouse camera, key bindings and in-game menu do not exist here.

#include "lcs_controls.hpp"
#include "lcs_frame_limit.hpp"
#include "lcs_menu.hpp"
#include "lcs_mouse.hpp"
#include "lcs_render_config.hpp"

namespace lcs {

bool lcs_camera_hook_enabled() noexcept { return false; }
int lcs_camera_axis_x() noexcept { return 0; }
int lcs_camera_axis_y() noexcept { return 0; }
bool lcs_auto_aim() noexcept { return true; }
bool lcs_free_aim_weapon(std::uint32_t) noexcept { return false; }
void lcs_set_free_aim(bool) noexcept {}
bool lcs_free_aim_active() noexcept { return false; }
std::uint32_t lcs_accelerate_pad_offset() noexcept { return 0; }
std::uint32_t lcs_brake_pad_offset() noexcept { return 0; }
std::uint8_t lcs_host_accelerate() noexcept { return 0; }
std::uint8_t lcs_host_brake() noexcept { return 0; }
void lcs_note_vehicle_control_read() noexcept {}

// The mouse hooks return the game's own value: the pad drives everything.
float lcs_camera_smoothing(float keep) noexcept { return keep; }
float lcs_mouse_camera_turn_speed(float game_speed, float) noexcept { return game_speed; }
float lcs_mouse_camera_pitch_speed(float game_speed, float) noexcept { return game_speed; }
float lcs_mouse_camera_turn_angle(float game_angle) noexcept { return game_angle; }
float lcs_mouse_camera_pitch_angle(float game_angle) noexcept { return game_angle; }
float lcs_mouse_aim_turn_angle(float game_angle, float) noexcept { return game_angle; }
float lcs_mouse_aim_pitch_angle(float game_angle, float) noexcept { return game_angle; }
float lcs_mouse_vehicle_camera_axis_x(float game_axis) noexcept { return game_axis; }
float lcs_mouse_vehicle_camera_axis_y(float game_axis) noexcept { return game_axis; }
void lcs_camera_tick() noexcept {}

// "Unlocked" is the game's 60 fps; below it the game's own limiter holds 30. PPSSPP's frame pacing runs on top.
bool lcs_frame_limiter_unlocked() noexcept {
    const LcsConfiguration &config = lcs_render_configuration();
    return config.initialized && config.timing.frame_rate > 30u;
}

void lcs_menu_begin() {}
void lcs_menu_end() {}

}  // namespace lcs
