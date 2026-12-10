#include "mod_audio.hpp"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <vector>

namespace vcs::mod {
namespace {

constexpr std::size_t kMaxVoices = 64u;

struct Voice {
    std::uint32_t id{0u};
    std::shared_ptr<const Sound> sound;
    VoiceSettings settings;
    double cursor{0.0};  // in source frames
    float gain{1.0f};    // fade envelope
    float fade_step{0.0f};  // per output frame; negative fades out and stops
    bool music{false};
};

struct Mixer {
    std::mutex mutex;
    std::vector<Voice> voices;
    std::uint32_t next_id{1u};
    float master{1.0f};
    Vec3 listener;
    Vec3 right{1.0f, 0.0f, 0.0f};
};

Mixer &mixer() {
    static Mixer instance;
    return instance;
}

Voice *find(Mixer &m, std::uint32_t id) {
    for (Voice &voice : m.voices)
        if (voice.id == id) return &voice;
    return nullptr;
}

std::uint32_t add_voice(Mixer &m, std::shared_ptr<const Sound> sound, const VoiceSettings &settings, bool music,
                        float fade_in_seconds) {
    if (!sound || sound->samples.empty() || sound->channels <= 0) return 0u;
    if (m.voices.size() >= kMaxVoices) {
        // Drop the oldest one-shot to make room.
        const auto victim = std::find_if(m.voices.begin(), m.voices.end(),
                                         [](const Voice &v) { return !v.music && !v.settings.loop; });
        if (victim == m.voices.end()) return 0u;
        m.voices.erase(victim);
    }
    Voice voice;
    voice.id = m.next_id++;
    if (m.next_id == 0u) m.next_id = 1u;
    voice.sound = std::move(sound);
    voice.settings = settings;
    voice.music = music;
    if (fade_in_seconds > 0.0f) {
        voice.gain = 0.0f;
        voice.fade_step = 1.0f / (fade_in_seconds * 44100.0f);
    }
    m.voices.push_back(std::move(voice));
    return m.voices.back().id;
}

} // namespace

std::uint32_t audio_play(std::shared_ptr<const Sound> sound, const VoiceSettings &settings) {
    Mixer &m = mixer();
    std::lock_guard lock(m.mutex);
    return add_voice(m, std::move(sound), settings, false, 0.0f);
}

void audio_stop(std::uint32_t id, float fade_seconds) {
    Mixer &m = mixer();
    std::lock_guard lock(m.mutex);
    Voice *voice = find(m, id);
    if (voice == nullptr) return;
    if (fade_seconds <= 0.0f) {
        m.voices.erase(m.voices.begin() + (voice - m.voices.data()));
        return;
    }
    voice->fade_step = -1.0f / (fade_seconds * 44100.0f);
}

bool audio_playing(std::uint32_t id) {
    Mixer &m = mixer();
    std::lock_guard lock(m.mutex);
    return find(m, id) != nullptr;
}

void audio_set_volume(std::uint32_t id, float volume) {
    Mixer &m = mixer();
    std::lock_guard lock(m.mutex);
    if (Voice *voice = find(m, id)) voice->settings.volume = std::max(0.0f, volume);
}

void audio_set_pitch(std::uint32_t id, float pitch) {
    Mixer &m = mixer();
    std::lock_guard lock(m.mutex);
    if (Voice *voice = find(m, id)) voice->settings.pitch = std::clamp(pitch, 0.05f, 8.0f);
}

void audio_set_position(std::uint32_t id, const Vec3 &position) {
    Mixer &m = mixer();
    std::lock_guard lock(m.mutex);
    if (Voice *voice = find(m, id)) {
        voice->settings.position = position;
        voice->settings.positional = true;
    }
}

void audio_music(std::shared_ptr<const Sound> sound, float volume, float fade_seconds) {
    Mixer &m = mixer();
    std::lock_guard lock(m.mutex);
    for (Voice &voice : m.voices) {
        if (!voice.music || voice.fade_step < 0.0f) continue;
        if (fade_seconds <= 0.0f) voice.fade_step = -1.0f;  // gone next frame
        else voice.fade_step = -1.0f / (fade_seconds * 44100.0f);
    }
    if (!sound) return;
    VoiceSettings settings;
    settings.volume = volume;
    settings.loop = true;
    add_voice(m, std::move(sound), settings, true, fade_seconds);
}

void audio_set_master(float volume) {
    Mixer &m = mixer();
    std::lock_guard lock(m.mutex);
    m.master = std::clamp(volume, 0.0f, 4.0f);
}

void audio_set_listener(const Vec3 &position, const Vec3 &right) {
    Mixer &m = mixer();
    std::lock_guard lock(m.mutex);
    m.listener = position;
    m.right = right;
}

void audio_stop_all() {
    Mixer &m = mixer();
    std::lock_guard lock(m.mutex);
    m.voices.clear();
}

std::size_t audio_voice_count() {
    Mixer &m = mixer();
    std::lock_guard lock(m.mutex);
    return m.voices.size();
}

void audio_mix(float *out, std::size_t frames, int rate) {
    Mixer &m = mixer();
    std::lock_guard lock(m.mutex);
    if (m.voices.empty() || rate <= 0) return;
    for (Voice &voice : m.voices) {
        const Sound &sound = *voice.sound;
        const std::size_t channels = static_cast<std::size_t>(sound.channels);
        const std::size_t length = sound.samples.size() / channels;
        if (length == 0u) {
            voice.gain = 0.0f;
            voice.fade_step = -1.0f;
            continue;
        }
        // Gains for this block: volume, distance and equal-power pan.
        float left_gain = voice.settings.volume * m.master;
        float right_gain = left_gain;
        if (voice.settings.positional) {
            const Vec3 d{voice.settings.position.x - m.listener.x, voice.settings.position.y - m.listener.y,
                         voice.settings.position.z - m.listener.z};
            const float distance = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
            const float near_distance = std::max(1.0f, voice.settings.min_distance);
            const float far_distance = std::max(near_distance + 1.0f, voice.settings.max_distance);
            float attenuation = distance <= near_distance ? 1.0f : near_distance / distance;
            if (distance > far_distance * 0.5f) attenuation *= std::max(0.0f, (far_distance - distance) / (far_distance * 0.5f));
            const float side = distance > 0.001f ? (d.x * m.right.x + d.y * m.right.y + d.z * m.right.z) / distance : 0.0f;
            const float angle = (std::clamp(side, -1.0f, 1.0f) * 0.5f + 0.5f) * 1.5707964f;
            left_gain *= attenuation * std::cos(angle) * 1.41421f;
            right_gain *= attenuation * std::sin(angle) * 1.41421f;
        }
        const double step = static_cast<double>(sound.rate) / rate * voice.settings.pitch;
        for (std::size_t frame = 0u; frame < frames; ++frame) {
            if (voice.cursor >= static_cast<double>(length)) {
                if (!voice.settings.loop) {
                    voice.gain = 0.0f;
                    voice.fade_step = -1.0f;
                    break;
                }
                voice.cursor = std::fmod(voice.cursor, static_cast<double>(length));
            }
            const std::size_t i0 = static_cast<std::size_t>(voice.cursor);
            std::size_t i1 = i0 + 1u;
            if (i1 >= length) i1 = voice.settings.loop ? 0u : i0;
            const float t = static_cast<float>(voice.cursor - static_cast<double>(i0));
            float l, r;
            if (channels == 1u) {
                l = r = sound.samples[i0] + (sound.samples[i1] - sound.samples[i0]) * t;
            } else {
                const float *a = &sound.samples[i0 * channels];
                const float *b = &sound.samples[i1 * channels];
                l = a[0] + (b[0] - a[0]) * t;
                r = a[1] + (b[1] - a[1]) * t;
            }
            if (voice.settings.positional) l = r = (l + r) * 0.5f;
            out[frame * 2u] += l * left_gain * voice.gain * 32767.0f;
            out[frame * 2u + 1u] += r * right_gain * voice.gain * 32767.0f;
            voice.cursor += step;
            if (voice.fade_step != 0.0f) {
                voice.gain += voice.fade_step;
                if (voice.gain >= 1.0f) {
                    voice.gain = 1.0f;
                    voice.fade_step = 0.0f;
                } else if (voice.gain <= 0.0f) {
                    voice.gain = 0.0f;
                    break;
                }
            }
        }
    }
    m.voices.erase(std::remove_if(m.voices.begin(), m.voices.end(),
                                  [](const Voice &v) { return v.fade_step < 0.0f && v.gain <= 0.0f; }),
                   m.voices.end());
}

} // namespace vcs::mod
