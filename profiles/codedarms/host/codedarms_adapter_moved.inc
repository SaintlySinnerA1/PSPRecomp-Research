// Coded Arms game code moved out of the shared PSP host (host/psp/vcs_profile.cpp)
// on 2026-12-09, unchanged apart from the kCodedArmsGameHooks switch that
// disabled it for MHFU. Included by codedarms_adapter.cpp.

// The local player's object sits behind a global pointer (null outside
// levels). Yaw (radians, +left) is at +0x51C and pitch (radians, +down, the
// game clamps to +/-75 degrees) at +0x524; the game derives every other copy
// of the angles from those two each frame. Found by diffing RAM while
// turning; see the profile notes.
// The word at 0x08A8C710 was first taken for a "player has control" flag
// (bit 16). It is really the in-use bit of a heap block, right only in most
// levels by chance; kept for the [input-diag] line (old_bit) only.
constexpr std::uint32_t kCodedArmsStateWord = 0x08A8C710u;
constexpr std::uint32_t kCodedArmsGameplayBit = 0x10000u;
constexpr std::uint32_t kCodedArmsPlayerPointer = 0x09BC9074u;
constexpr std::uint32_t kPlayerYawOffset = 0x51Cu;
constexpr std::uint32_t kPlayerPitchOffset = 0x524u;
constexpr float kPlayerPitchLimit = 1.3090f;

// Words that the game marks active with bit 16: slot 0 of the task table goes
// inactive while paused, the radar's task while the map is up. The camera's
// zoom factor (1.0; 2.0 in the visor) sits at a fixed address.
constexpr std::uint32_t kCodedArmsPauseSlot = 0x08A8A940u;
constexpr std::uint32_t kCodedArmsRadarTask = 0x09BE3434u;
constexpr std::uint32_t kCodedArmsZoomFactor = 0x08A8C674u;

// The state word above turned out to be a heap block's in-use flag, and what
// lives in that block depends on the level: in the boss levels (last level of
// each Sector 02 battlefield, Infinity 10/50) it is clear while playing and set
// on the pause screen. So control is decided from what the game itself
// freezes instead (RAM dumps of play, visor, pause, map and a tutorial message
// in normal levels, a boss level and Training, 2026-12-05):
// - pause screen: task slot 0 goes inactive;
// - map: the radar's task goes inactive;
// - message boxes: g_system+0x12, the mask of proc categories the main loop
//   skips, is non-zero (gameplay procs frozen);
// - everything else (level load, the fade-in before the HUD appears, and the
//   player states that are not the normal one): the player's state handler
//   at player+0x70 is not one that runs Player_StateMain, the player's own
//   update. At level start it steps 088A2204 -> 088A215C -> 088A1F14 (start,
//   fade-in) -> 0889C750 (main), the last within 3 vblanks of the HUD;
// - death and the other times the game ignores the pad: Player_StateMain
//   clears the player's button words every frame while player+0x95D (dead,
//   set by Player_Die 0x088A4078), player+0x1A2 (set from the moment an
//   enemy kills the player, through the dying animation, ~2 s before Game
//   Over) or g_gameScene+0xF5 (set by the scene state that runs the pause
//   menu and its Options screens) is set. The host's mouse look writes the
//   angles directly, so it has to stop there too. Game Over also drops task
//   slot 0;
// - level end: Player_HandleMessage sets g_gameScene+0xE8 (u16) to why the
//   level is ending (3 = Escape Gate YES; 1, 2, 5, 6 the other endings) and
//   the pause menu refuses to open while it is set. The Escape Gate's
//   white-out (~2.8 s before the Terminal) otherwise looks like play: the
//   player state, pause slot and radar are all as while playing.
constexpr std::uint32_t kCodedArmsSystemPointerForControl = 0x09BC7784u;
constexpr std::uint32_t kCodedArmsGameScenePointer = 0x09BE3188u;
constexpr std::uint32_t kPlayerStateOffset = 0x70u;
constexpr std::uint32_t kPlayerDeadOffset = 0x95Du;
constexpr std::uint32_t kPlayerInputOffOffset = 0x1A2u;
constexpr std::uint32_t kGameSceneInputOffOffset = 0xF5u;
constexpr std::uint32_t kGameSceneLevelEndOffset = 0xE8u;
// Pad configuration (Player_ReadPad reads it), as copied in when the level
// started: +0x52 Options > Control type, 0..3 = A..D; +0x54 Free look >
// Invert Y-axis.
constexpr std::uint32_t kPlayerPadConfigOffset = 0x870u;
constexpr std::uint32_t kPadConfigControlTypeOffset = 0x52u;
constexpr std::uint32_t kPadConfigInvertYOffset = 0x54u;

bool coded_arms_player_state_in_control(std::uint32_t state) {
    switch (state) {
    case 0x0889C750u: // Player_StateMain
    case 0x08A0AA8Cu: // runs Player_StateMain, then its own look update
    case 0x08A0A544u: // network play states that run Player_StateMain
    case 0x08A0A6C0u:
    case 0x08A08B88u: // network play main state (Player_StateStart picks it or the above)
        return true;
    default:
        return false;
    }
}

std::uint32_t coded_arms_frozen_mask(psprecomp::GuestMemory &memory) {
    const std::uint32_t sys = memory.aot_load32(kCodedArmsSystemPointerForControl);
    if (sys < 0x08800000u || sys >= 0x09FF0000u || (sys & 3u) != 0u) return 0u;
    return memory.aot_load32(sys + 0x10u) >> 16;
}

bool coded_arms_player_valid(std::uint32_t player) {
    return player >= 0x08800000u && player < 0x09FF0000u && (player & 3u) == 0u;
}

// Why the game is ignoring the player's pad, if it is: bit 0 dead, bit 1
// player+0x1A2, bit 2 the scene's input-off flag, bit 3 the level is ending.
// 0 = it isn't.
std::uint32_t coded_arms_input_off(psprecomp::GuestMemory &memory, std::uint32_t player) {
    if (!coded_arms_player_valid(player)) return 0u;
    std::uint32_t off = 0u;
    if (memory.aot_load8(player + kPlayerDeadOffset) != 0u) off |= 1u;
    if (memory.aot_load8(player + kPlayerInputOffOffset) != 0u) off |= 2u;
    const std::uint32_t scene = memory.aot_load32(kCodedArmsGameScenePointer);
    if (coded_arms_player_valid(scene)) {
        if (memory.aot_load8(scene + kGameSceneInputOffOffset) != 0u) off |= 4u;
        if (memory.aot_load16(scene + kGameSceneLevelEndOffset) != 0u) off |= 8u;
    }
    return off;
}

// The in-game map: in a level, not paused, radar task off.
bool coded_arms_map_open(psprecomp::GuestMemory &memory, std::uint32_t player) {
    return coded_arms_player_valid(player) &&
           (memory.aot_load32(kCodedArmsPauseSlot) & kCodedArmsGameplayBit) != 0u &&
           (memory.aot_load32(kCodedArmsRadarTask) & kCodedArmsGameplayBit) == 0u;
}

// True while the player is in control: in a level (zoomed in or not) with no
// pause screen, map or message over the game, alive, and the game reading
// the pad.
bool coded_arms_player_in_control(psprecomp::GuestMemory &memory, std::uint32_t &player) {
    player = memory.aot_load32(kCodedArmsPlayerPointer);
    if (!coded_arms_player_valid(player)) return false;
    return coded_arms_player_state_in_control(memory.aot_load32(player + kPlayerStateOffset)) &&
           (memory.aot_load32(kCodedArmsPauseSlot) & kCodedArmsGameplayBit) != 0u &&
           (memory.aot_load32(kCodedArmsRadarTask) & kCodedArmsGameplayBit) != 0u &&
           coded_arms_frozen_mask(memory) == 0u && coded_arms_input_off(memory, player) == 0u;
}

// PSPRECOMP_GAME_FPS=60 (experiment only): the game chooses vblanks per frame
// per screen with System_SetFrameInterval (3 = 20 FPS in levels, 2 = 30 FPS
// menus); this holds it at 1. Measured 2026-12-03: only some code scales by
// the interval (analog look); button turning (0.1005 rad/frame) and walking
// (2.16 units/frame) do not, so gameplay runs 3x fast. Not a user setting.
// System object (g_system): +0x8 float fps, +0xC int fps, +0x10 s16 vblanks per frame.
constexpr std::uint32_t kCodedArmsSystemPointer = 0x09BC7784u;
// MHFU fork: the Coded Arms player, camera and system addresses used by the
// FPS, smooth-look and host-look helpers below fall inside MHFU's overlay
// regions. They stay off until MHFU equivalents are found.
constexpr bool kCodedArmsGameHooks = false;

void apply_game_fps(psprecomp::GuestMemory &memory) {
    if (!kCodedArmsGameHooks) return;
    // PSPRECOMP_FPS_LOG=1: every ~2 s print game frames per real second
    // (Main_IncFrameCounter's u16 at 0x09BB4384) and the frame interval.
    static const bool fps_log = std::getenv("PSPRECOMP_FPS_LOG") != nullptr;
    // PSPRECOMP_POS_TRACE=1: one line per game frame with the local player's
    // position (+0x1E0) and yaw, for checking movement speed per frame.
    static const bool pos_trace = std::getenv("PSPRECOMP_POS_TRACE") != nullptr;
    if (pos_trace) {
        static std::uint32_t last_frame = 0xFFFFFFFFu;
        const std::uint32_t frame = memory.aot_load32(0x09BB4384u) & 0xFFFFu;
        const std::uint32_t player = memory.aot_load32(kCodedArmsPlayerPointer);
        if (frame != last_frame && player >= 0x08800000u && player < 0x09FF0000u && (player & 3u) == 0u) {
            last_frame = frame;
            const auto f = [&](std::uint32_t off) { return std::bit_cast<float>(memory.aot_load32(player + off)); };
            std::cerr << "[pos] " << frame << " " << f(0x1E0u) << " " << f(0x1E4u) << " " << f(0x1E8u) << " "
                      << f(kPlayerYawOffset) << "\n";
        }
    }
    if (fps_log) {
        static auto last = std::chrono::steady_clock::now();
        static std::uint32_t last_frames = memory.aot_load32(0x09BB4384u) & 0xFFFFu;
        const auto now = std::chrono::steady_clock::now();
        const double seconds = std::chrono::duration<double>(now - last).count();
        if (seconds >= 2.0) {
            const std::uint32_t frames = memory.aot_load32(0x09BB4384u) & 0xFFFFu;
            const std::uint32_t sys = memory.aot_load32(kCodedArmsSystemPointer);
            const std::uint32_t interval = sys >= 0x08800000u && sys < 0x09FF0000u ? (memory.aot_load32(sys + 0x10u) & 0xFFFFu) : 0u;
            std::uint32_t control_player = 0u;
            const bool gameplay = coded_arms_player_in_control(memory, control_player);
            std::cerr << "[fps] game " << static_cast<double>((frames - last_frames) & 0xFFFFu) / seconds
                      << " fps (target " << (interval ? 60.0 / interval : 0.0) << ", interval " << interval
                      << ")" << (gameplay ? " gameplay" : "");
            const std::uint32_t player = memory.aot_load32(kCodedArmsPlayerPointer);
            if (player >= 0x08800000u && player < 0x09FF0000u && (player & 3u) == 0u) {
                const auto f = [&](std::uint32_t off) { return std::bit_cast<float>(memory.aot_load32(player + off)); };
                std::cerr << " yaw " << f(kPlayerYawOffset) << " pos " << f(0x1E0u) << " " << f(0x1E4u) << " " << f(0x1E8u)
                          << " t " << std::chrono::duration<double>(now.time_since_epoch()).count();
            }
            std::cerr << "\n";
            last = now;
            last_frames = frames;
        }
    }
    static const std::uint32_t env_fps = [] {
        const char *v = std::getenv("PSPRECOMP_GAME_FPS");
        return v != nullptr ? static_cast<std::uint32_t>(std::atoi(v)) : 0xFFFFFFFFu;
    }();
    const std::uint32_t fps = env_fps != 0xFFFFFFFFu ? env_fps : 0u;
    if (fps != 60u) return;
    const std::uint32_t system = memory.aot_load32(kCodedArmsSystemPointer);
    if (system < 0x08800000u || system >= 0x09FF0000u || (system & 3u) != 0u) return;
    const std::uint32_t word = memory.aot_load32(system + 0x10u);  // s16 interval | u16 category mask
    if ((word & 0xFFFFu) == 1u) return;
    memory.aot_store32(system + 0x10u, (word & 0xFFFF0000u) | 1u);
    memory.aot_store32(system + 0xCu, 60u);
    memory.aot_store32(system + 0x8u, std::bit_cast<std::uint32_t>(60.0f));
    static const bool diag = std::getenv("PSPRECOMP_FPS_DIAG") != nullptr;
    if (diag) std::cerr << "[game-fps] vblank=" << display_vblank_index << " interval " << (word & 0xFFFFu) << " -> 1\n";
}

// ---- Smooth mouse look ------------------------------------------------------
// In levels the game draws every third vblank. The mouse turns the player
// every vblank (apply_host_look), so on every vblank the frame on screen is
// redrawn by the GPU backend with the camera turned by however far the
// player's yaw/pitch moved since that frame was drawn. The game itself still
// runs at its own 20 FPS; only the view follows the mouse at 60 Hz.
struct SmoothLookFrameAngles {
    std::uint64_t serial{};
    bool valid{};
    float yaw{}, pitch{};
    // Running total of the turning done by host input (mouse/stick) up to
    // when this frame's angles were taken: separates the player's own turning
    // from turning the game does itself (recoil, scripted cameras).
    double host_yaw{}, host_pitch{};
};
struct SmoothLookState {
    bool initialized{};
    bool enabled{};
    float pre_look_yaw{}, pre_look_pitch{};    // this vblank, before mouse input
    bool pre_look_valid{};
    std::uint64_t last_serial{};
    std::array<SmoothLookFrameAngles, 4> frames{};  // angles each recent game frame was drawn with
    // Self-check bookkeeping: the previously displayed frame.
    std::uint64_t checked_serial{};
    SmoothLookFrameAngles checked_angles{};
    std::array<float, 12> checked_view{};
    std::uint32_t reprojected{};               // diagnostics
    double replay_us{};
    // Frame interpolation.
    bool interpolation{};
    double host_yaw_total{}, host_pitch_total{};
    std::uint32_t interpolated{};
    GeGpuInterpolationStats last_stats{};
    double alpha_sum{};
};
SmoothLookState smooth_look;

float wrap_angle(float a) {
    constexpr float kPi = 3.14159265f;
    while (a > kPi) a -= 2.0f * kPi;
    while (a < -kPi) a += 2.0f * kPi;
    return a;
}

// Rotation (row-major 3x3, view space) that takes the camera drawn at
// (yaw0, pitch0) to (yaw1, pitch1): Rx(p1) * Ry(-dyaw) * Rx(-p0) for yaw
// +left, pitch +down. Verified against the game's own view matrices
// (PSPRECOMP_SMOOTH_LOOK_DIAG prints the error of every sign choice; the
// default one matches to ~1e-5).
std::array<float, 9> smooth_look_rotation(float yaw0, float pitch0, float yaw1, float pitch1,
                                          float yaw_sign, float pitch_sign) {
    const auto rx = [](float a) {
        const float c = std::cos(a), s = std::sin(a);
        return std::array<float, 9>{1, 0, 0, 0, c, -s, 0, s, c};
    };
    const auto ry = [](float a) {
        const float c = std::cos(a), s = std::sin(a);
        return std::array<float, 9>{c, 0, s, 0, 1, 0, -s, 0, c};
    };
    const auto mul = [](const std::array<float, 9> &a, const std::array<float, 9> &b) {
        std::array<float, 9> r{};
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                r[i * 3 + j] = a[i * 3 + 0] * b[0 * 3 + j] + a[i * 3 + 1] * b[1 * 3 + j] + a[i * 3 + 2] * b[2 * 3 + j];
        return r;
    };
    const float dyaw = wrap_angle(yaw1 - yaw0);
    return mul(mul(rx(pitch_sign * pitch1), ry(-yaw_sign * dyaw)), rx(-pitch_sign * pitch0));
}

float smooth_look_sign(const char *name, float fallback) {
    const char *v = std::getenv(name);
    return v != nullptr ? (std::atof(v) < 0.0f ? -1.0f : 1.0f) : fallback;
}

bool smooth_look_read_angles(psprecomp::GuestMemory &memory, float &yaw, float &pitch) {
    if (!kCodedArmsGameHooks) return false;
    std::uint32_t player = 0u;
    if (!coded_arms_player_in_control(memory, player)) return false;
    yaw = std::bit_cast<float>(memory.aot_load32(player + kPlayerYawOffset));
    pitch = std::bit_cast<float>(memory.aot_load32(player + kPlayerPitchOffset));
    return std::isfinite(yaw) && std::isfinite(pitch) && std::abs(pitch) < 1.6f && std::abs(yaw) < 64.0f;
}

// Before apply_host_look: the angles the game's next frame is drawn with.
void smooth_look_before_input(psprecomp::GuestMemory &memory) {
    if (!kCodedArmsGameHooks) return;
    if (!smooth_look.initialized) {
        smooth_look.initialized = true;
        const char *env = std::getenv("PSPRECOMP_SMOOTH_LOOK");
        smooth_look.enabled = env != nullptr ? std::atoi(env) != 0 : vcs_configuration().controls.smooth_mouse_look;
        const char *interp_env = std::getenv("PSPRECOMP_FRAME_INTERPOLATION");
        smooth_look.interpolation = interp_env != nullptr ? std::atoi(interp_env) != 0
                                                          : vcs_configuration().rendering.frame_interpolation;
        ge_gpu_backend_set_reprojection_enabled(smooth_look.enabled || smooth_look.interpolation);
        std::cerr << "[smooth-look] " << (smooth_look.enabled ? "on" : "off") << ", frame interpolation "
                  << (smooth_look.interpolation ? "on" : "off") << "\n";
    }
    smooth_look.pre_look_valid = smooth_look_read_angles(memory, smooth_look.pre_look_yaw, smooth_look.pre_look_pitch);
}

void smooth_look_self_check(const SmoothLookFrameAngles &angles, const std::array<float, 12> &view) {
    const SmoothLookFrameAngles &a0 = smooth_look.checked_angles;
    if (smooth_look.checked_serial != 0u && a0.valid && angles.valid &&
        std::abs(wrap_angle(angles.yaw - a0.yaw)) + std::abs(angles.pitch - a0.pitch) > 0.02f) {
        const auto &v0 = smooth_look.checked_view;
        std::cerr << "[smooth-look] dyaw " << wrap_angle(angles.yaw - a0.yaw) << " dpitch " << (angles.pitch - a0.pitch)
                  << " err";
        for (const float ys : {1.0f, -1.0f})
            for (const float ps : {1.0f, -1.0f}) {
                const auto r = smooth_look_rotation(a0.yaw, a0.pitch, angles.yaw, angles.pitch, ys, ps);
                float err = 0.0f;
                for (int row = 0; row < 3; ++row)
                    for (int col = 0; col < 3; ++col) {
                        float predicted = 0.0f;
                        for (int k = 0; k < 3; ++k) predicted += r[row * 3 + k] * v0[col * 3 + k];
                        const float d = predicted - view[col * 3 + row];
                        err += d * d;
                    }
                std::cerr << " [" << (ys > 0 ? "+" : "-") << (ps > 0 ? "+" : "-") << "]" << std::sqrt(err);
            }
        std::cerr << "\n";
    }
}

// After the backend finished (or not) a game frame this vblank. With smooth
// look on, this is where the screen gets presented: the frame on screen,
// turned to the current mouse angles, or a freshly flipped frame as it is.
// Frame interpolation: every vblank, show the newest game frame N blended
// from frame N-1. N finishes one vblank before the game flips to it, so at
// j vblanks after it finished the blend is (j+1)/interval: 1/3, 2/3, 1 at
// 20 FPS. Frame N is then on screen exactly one vblank later than the game
// would show it, and the motion in between is continuous. The camera turns
// to the live mouse angles; turning the game did by itself between N-1 and N
// is blended like everything else.
bool frame_interpolation_present(psprecomp::GuestMemory &memory, float yaw_sign, float pitch_sign) {
    static const bool diag = std::getenv("PSPRECOMP_INTERP_DIAG") != nullptr;
    std::uint64_t serial = 0u, drawn = 0u, interval = 0u;
    if (!ge_gpu_backend_latest_frame(serial, drawn, interval)) return false;
    const std::uint64_t since = display_vblank_index >= drawn ? display_vblank_index - drawn : 0u;
    const float alpha = interval >= 1u && interval <= 6u
        ? std::min(1.0f, static_cast<float>(since + 1u) / static_cast<float>(interval)) : 1.0f;

    std::array<float, 9> rotation{1, 0, 0, 0, 1, 0, 0, 0, 1};
    const auto &now_slot = smooth_look.frames[serial % smooth_look.frames.size()];
    const auto &before_slot = smooth_look.frames[(serial - 1u) % smooth_look.frames.size()];
    float yaw = 0.0f, pitch = 0.0f;
    if (now_slot.serial == serial && now_slot.valid && smooth_look_read_angles(memory, yaw, pitch)) {
        float target_yaw = yaw, target_pitch = pitch;
        if (before_slot.serial + 1u == serial && before_slot.valid && alpha < 1.0f) {
            const float game_yaw = wrap_angle(now_slot.yaw - before_slot.yaw) -
                static_cast<float>(now_slot.host_yaw - before_slot.host_yaw);
            const float game_pitch = (now_slot.pitch - before_slot.pitch) -
                static_cast<float>(now_slot.host_pitch - before_slot.host_pitch);
            if (std::abs(game_yaw) < 0.8f && std::abs(game_pitch) < 0.8f) {
                target_yaw -= (1.0f - alpha) * game_yaw;
                target_pitch -= (1.0f - alpha) * game_pitch;
            }
        }
        rotation = smooth_look_rotation(now_slot.yaw, now_slot.pitch, target_yaw, target_pitch, yaw_sign, pitch_sign);
        static const bool trace = [] {
            const char *v = std::getenv("PSPRECOMP_INTERP_DIAG");
            return v != nullptr && std::atoi(v) >= 2;
        }();
        if (trace)
            std::cerr << "[interp-yaw] vblank=" << display_vblank_index << " a=" << alpha << " yaw=" << yaw
                      << " shown=" << target_yaw << '\n';
    }
    GeGpuInterpolationStats stats{};
    const auto replay_start = std::chrono::steady_clock::now();
    const bool presented = ge_gpu_backend_present_interpolated(display_vblank_index, alpha, rotation, &stats);
    if (presented) {
        ++smooth_look.interpolated;
        smooth_look.alpha_sum += alpha;
        if (alpha < 1.0f) smooth_look.last_stats = stats;
        smooth_look.replay_us += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - replay_start).count();
    }
    if (diag) {
        static std::uint32_t calls = 0u;
        if (++calls % 120u == 0u) {
            const auto &st = smooth_look.last_stats;
            std::cerr << "[interp] interpolated=" << smooth_look.interpolated << "/120 alpha_avg="
                      << (smooth_look.interpolated ? smooth_look.alpha_sum / smooth_look.interpolated : 0.0)
                      << " replay_ms_avg=" << (smooth_look.interpolated ? smooth_look.replay_us / 1000.0 / smooth_look.interpolated : 0.0)
                      << " | last: batches=" << st.batches << " matched=" << st.matched << " moved=" << st.moved
                      << " unmatched=" << st.unmatched << " snapped=" << st.snapped << " deformed=" << st.deformed
                      << " camera=" << st.camera_interpolated << " interval=" << interval << "\n";
            smooth_look.interpolated = 0u;
            smooth_look.alpha_sum = 0.0;
            smooth_look.replay_us = 0.0;
        }
    }
    return presented;
}

bool smooth_look_after_frame(psprecomp::GuestMemory &memory) {
    if (!kCodedArmsGameHooks) return false;
    if (!smooth_look.enabled && !smooth_look.interpolation) return false;
    static const float yaw_sign = smooth_look_sign("PSPRECOMP_SMOOTH_LOOK_YAW_SIGN", 1.0f);
    static const float pitch_sign = smooth_look_sign("PSPRECOMP_SMOOTH_LOOK_PITCH_SIGN", 1.0f);
    static const bool diag = std::getenv("PSPRECOMP_SMOOTH_LOOK_DIAG") != nullptr;

    const std::uint64_t serial = ge_gpu_backend_frame_serial();
    if (serial != smooth_look.last_serial) {
        smooth_look.last_serial = serial;
        smooth_look.frames[serial % smooth_look.frames.size()] = {
            serial, smooth_look.pre_look_valid, smooth_look.pre_look_yaw, smooth_look.pre_look_pitch,
            smooth_look.host_yaw_total, smooth_look.host_pitch_total};
    }
    // Host turning this vblank (apply_host_look ran after pre_look was read).
    {
        float yaw_now = 0.0f, pitch_now = 0.0f;
        if (smooth_look.pre_look_valid && smooth_look_read_angles(memory, yaw_now, pitch_now)) {
            smooth_look.host_yaw_total += wrap_angle(yaw_now - smooth_look.pre_look_yaw);
            smooth_look.host_pitch_total += pitch_now - smooth_look.pre_look_pitch;
        }
    }
    if (smooth_look.interpolation && frame_interpolation_present(memory, yaw_sign, pitch_sign)) return true;
    if (!smooth_look.enabled) return ge_gpu_backend_present_displayed();

    std::uint64_t displayed = 0u;
    std::array<float, 12> view{};
    const SmoothLookFrameAngles *angles = nullptr;
    if (ge_gpu_backend_displayed_frame(displayed, view)) {
        const auto &slot = smooth_look.frames[displayed % smooth_look.frames.size()];
        if (slot.serial == displayed && slot.valid) angles = &slot;
        if (diag && angles != nullptr && displayed != smooth_look.checked_serial) {
            smooth_look_self_check(*angles, view);
            smooth_look.checked_serial = displayed;
            smooth_look.checked_angles = *angles;
            smooth_look.checked_view = view;
        }
    }
    if (diag) {
        static std::uint32_t calls = 0u;
        if (++calls % 120u == 0u) {
            std::cerr << "[smooth-look] status serial=" << serial << " displayed=" << displayed
                      << " reprojected=" << smooth_look.reprojected << "/120 replay_ms_avg="
                      << (smooth_look.reprojected ? smooth_look.replay_us / 1000.0 / smooth_look.reprojected : 0.0) << "\n";
            smooth_look.reprojected = 0u;
            smooth_look.replay_us = 0.0;
        }
    }

    float yaw = 0.0f, pitch = 0.0f;
    if (angles == nullptr || !smooth_look_read_angles(memory, yaw, pitch) ||
        (std::abs(wrap_angle(yaw - angles->yaw)) < 1e-5f && std::abs(pitch - angles->pitch) < 1e-5f))
        return ge_gpu_backend_present_displayed();
    const auto replay_start = std::chrono::steady_clock::now();
    const bool presented = ge_gpu_backend_reproject_displayed_frame(
        display_vblank_index, smooth_look_rotation(angles->yaw, angles->pitch, yaw, pitch, yaw_sign, pitch_sign));
    if (presented) {
        ++smooth_look.reprojected;
        smooth_look.replay_us += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - replay_start).count();
        return true;
    }
    return ge_gpu_backend_present_displayed();
}

// Once per vblank: tell the window whether the player is in control, and
// turn the player by whatever the mouse and right stick asked for.
void apply_host_look(psprecomp::GuestMemory &memory) {
    std::uint32_t player = 0u;
    // The key layout follows this at once (keys held across a switch are
    // latched there); the window only grabs the mouse once it has held for a
    // few vblanks -- see display_window_set_gameplay.
    // A mod menu that has the pad gets the menu keys (arrows, Enter, Esc)
    // and no mouse look.
    const bool in_control = coded_arms_player_in_control(memory, player) && !g_mod_input_capture;
    display_window_set_gameplay(in_control);
    if (in_control) {
        const std::uint32_t pad_config = memory.aot_load32(player + kPlayerPadConfigOffset);
        // Only halfword aligned (it sits inside a bigger structure).
        if (pad_config >= 0x08800000u && pad_config < 0x09FF0000u) {
            display_window_set_control_type(memory.aot_load8(pad_config + kPadConfigControlTypeOffset) & 3u);
            display_window_set_game_invert_y(memory.aot_load8(pad_config + kPadConfigInvertYOffset) != 0u);
        }
    }
    const bool map_open = !in_control && coded_arms_map_open(memory, player);
    display_window_set_map(map_open);
    run_click_navigator(in_control);
    static const bool diag = std::getenv("PSPRECOMP_INPUT_DIAG") != nullptr;
    static std::uint64_t last_key = ~0ull;
    if (diag) {
        // Everything the decision reads, logged whenever any of it changes.
        const std::uint32_t sys = memory.aot_load32(kCodedArmsSystemPointerForControl);
        const std::uint32_t interval = coded_arms_player_valid(sys) ? (memory.aot_load32(sys + 0x10u) & 0xFFFFu) : 0u;
        const bool slot0 = (memory.aot_load32(kCodedArmsPauseSlot) & kCodedArmsGameplayBit) != 0u;
        const bool radar = (memory.aot_load32(kCodedArmsRadarTask) & kCodedArmsGameplayBit) != 0u;
        const bool old_bit = (memory.aot_load32(kCodedArmsStateWord) & kCodedArmsGameplayBit) != 0u;
        const std::uint32_t mask = coded_arms_frozen_mask(memory);
        const std::uint32_t pstate = coded_arms_player_valid(player) ? memory.aot_load32(player + 0x70u) : 0u;
        const std::uint32_t input_off = coded_arms_input_off(memory, player);
        const std::uint64_t key = (static_cast<std::uint64_t>(player ^ pstate) << 32) ^ (mask << 8) ^ (interval << 4) ^
                                  (slot0 << 3) ^ (radar << 2) ^ (old_bit << 1) ^ in_control ^ (map_open ? 1ull << 30 : 0ull) ^
                                  (static_cast<std::uint64_t>(input_off) << 26);
        if (key != last_key) {
            last_key = key;
            std::cerr << "[input-diag] vblank=" << display_vblank_index << " player=0x" << std::hex << player
                      << " pstate=0x" << pstate << std::dec
                      << " pause_slot=" << slot0 << " radar=" << radar << " frozen=0x" << std::hex << mask << std::dec
                      << " input_off=" << input_off
                      << " interval=" << interval << " old_bit=" << old_bit << " gameplay=" << in_control
                      << " map=" << map_open << "\n";
        }
    }
    float yaw_delta = 0.0f;
    float pitch_delta = 0.0f;
    bool turn = display_window_take_look(yaw_delta, pitch_delta);
    // PSPRECOMP_LOOK_FILE=<path>: "yaw pitch" radians added every vblank, for
    // testing the aiming path without a real mouse. Re-read every 6 vblanks.
    static const char *look_file = std::getenv("PSPRECOMP_LOOK_FILE");
    if (look_file != nullptr) {
        static float file_yaw = 0.0f, file_pitch = 0.0f;
        if ((display_vblank_index % 6u) == 0u) {
            std::ifstream file(look_file);
            file_yaw = file_pitch = 0.0f;
            file >> file_yaw >> file_pitch;
        }
        yaw_delta += file_yaw;
        pitch_delta += file_pitch;
        turn = turn || file_yaw != 0.0f || file_pitch != 0.0f;
    }
    if (!turn || !in_control) return;
    // Zoomed in, the same mouse movement turns the view less, as in other
    // shooters, so the crosshair moves across the screen at the same speed.
    const float zoom = std::bit_cast<float>(memory.aot_load32(kCodedArmsZoomFactor));
    if (std::isfinite(zoom) && zoom > 1.0f && zoom <= 16.0f) {
        yaw_delta /= zoom;
        pitch_delta /= zoom;
    }
    float yaw = std::bit_cast<float>(memory.aot_load32(player + kPlayerYawOffset));
    float pitch = std::bit_cast<float>(memory.aot_load32(player + kPlayerPitchOffset));
    if (!std::isfinite(yaw) || !std::isfinite(pitch) || std::abs(pitch) > 1.6f || std::abs(yaw) > 64.0f) return;
    constexpr float kPi = 3.14159265f;
    yaw += yaw_delta;
    while (yaw > kPi) yaw -= 2.0f * kPi;
    while (yaw < -kPi) yaw += 2.0f * kPi;
    pitch = std::clamp(pitch + pitch_delta, -kPlayerPitchLimit, kPlayerPitchLimit);
    memory.aot_store32(player + kPlayerYawOffset, std::bit_cast<std::uint32_t>(yaw));
    memory.aot_store32(player + kPlayerPitchOffset, std::bit_cast<std::uint32_t>(pitch));
}
