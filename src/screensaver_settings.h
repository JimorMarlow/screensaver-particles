#pragma once

// User settings for Particle Screensaver.
// Stored in HKCU\Software\ParticleScreensaver (no administrator rights needed).

namespace screensaver_settings {

struct Settings {
    bool ribbonsEnabled = true;
    // Particle halo brightness: 0 = core only, 100 = current/default halo.
    int glowFalloffPercent = 100;
};

// Missing values or invalid data fall back to defaults (ribbons enabled,
// glow 100%).
Settings Load();

// Creates the HKCU key/value if needed and returns true on success.
bool Save(const Settings& settings);

} // namespace screensaver_settings
