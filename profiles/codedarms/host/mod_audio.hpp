#pragma once
// Sound for mods: voices mixed into the game's audio output (audio_output.cpp
// calls audio_mix for every block it queues). One-shot or looping sounds,
// optionally placed in the world (panned and faded by distance from the
// listener, which the renderer keeps at the game camera), and one music
// voice that cross-fades when changed. Thread-safe: scripts run on the
// emulation thread, the mixer on the audio thread.

#include "mod_assets.hpp"
#include "mod_math.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>

namespace vcs::mod {

struct VoiceSettings {
    float volume{1.0f};
    float pitch{1.0f};
    bool loop{false};
    bool positional{false};
    Vec3 position;
    float min_distance{60.0f};   // full volume inside this
    float max_distance{1500.0f};  // silent beyond this
};

// 0 when the sound cannot play (too many voices).
std::uint32_t audio_play(std::shared_ptr<const Sound> sound, const VoiceSettings &settings);
void audio_stop(std::uint32_t voice, float fade_seconds = 0.0f);
bool audio_playing(std::uint32_t voice);
void audio_set_volume(std::uint32_t voice, float volume);
void audio_set_pitch(std::uint32_t voice, float pitch);
void audio_set_position(std::uint32_t voice, const Vec3 &position);
// Music: a looping voice of its own; a new one fades the old one out.
// nullptr stops the music.
void audio_music(std::shared_ptr<const Sound> sound, float volume, float fade_seconds);
void audio_set_master(float volume);
// right: unit vector to the listener's right.
void audio_set_listener(const Vec3 &position, const Vec3 &right);
void audio_stop_all();
std::size_t audio_voice_count();

// Adds the voices to `out` (interleaved stereo, -32768..32767 scale).
void audio_mix(float *out, std::size_t frames, int rate);

} // namespace vcs::mod
