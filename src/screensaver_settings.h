#pragma once

// User settings for Particle Screensaver.
// Stored in HKCU\Software\ParticleScreensaver (no administrator rights needed).

namespace screensaver_settings {

struct Settings {
    bool ribbonsEnabled = true;
};

// Missing values or invalid data fall back to defaults (ribbons enabled).
Settings Load();

// Creates the HKCU key/value if needed and returns true on success.
bool Save(const Settings& settings);

} // namespace screensaver_settings
