#include "screensaver_settings.h"

#include <windows.h>

#pragma comment(lib, "advapi32.lib")

namespace {

constexpr wchar_t kSettingsKey[] = L"Software\\ParticleScreensaver";
constexpr wchar_t kVersionValue[] = L"SettingsVersion";
constexpr wchar_t kRibbonsValue[] = L"RibbonsEnabled";
constexpr DWORD kCurrentSettingsVersion = 1;

DWORD ReadDword(HKEY key, const wchar_t* name, bool* ok) {
    DWORD data = 0;
    DWORD type = 0;
    DWORD size = sizeof(data);
    const LSTATUS status = RegQueryValueExW(key, name, nullptr, &type,
                                            reinterpret_cast<BYTE*>(&data), &size);
    if (ok) {
        *ok = status == ERROR_SUCCESS && type == REG_DWORD && size == sizeof(data);
    }
    return data;
}

} // namespace

namespace screensaver_settings {

Settings Load() {
    Settings settings;
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kSettingsKey, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) {
        return settings; // no key yet: ribbons are enabled by default
    }

    bool versionOk = false;
    const DWORD version = ReadDword(key, kVersionValue, &versionOk);
    if (versionOk && version > kCurrentSettingsVersion) {
        // Unknown future schema: keep safe defaults rather than guessing.
        RegCloseKey(key);
        return settings;
    }

    bool ribbonsOk = false;
    const DWORD ribbons = ReadDword(key, kRibbonsValue, &ribbonsOk);
    if (ribbonsOk) {
        settings.ribbonsEnabled = ribbons != 0;
    }
    RegCloseKey(key);
    return settings;
}

bool Save(const Settings& settings) {
    HKEY key = nullptr;
    const LSTATUS openStatus = RegCreateKeyExW(
        HKEY_CURRENT_USER, kSettingsKey, 0, nullptr, REG_OPTION_NON_VOLATILE,
        KEY_SET_VALUE, nullptr, &key, nullptr);
    if (openStatus != ERROR_SUCCESS) {
        return false;
    }

    const DWORD version = kCurrentSettingsVersion;
    const DWORD ribbons = settings.ribbonsEnabled ? 1u : 0u;
    const LSTATUS versionStatus = RegSetValueExW(
        key, kVersionValue, 0, REG_DWORD,
        reinterpret_cast<const BYTE*>(&version), sizeof(version));
    const LSTATUS ribbonsStatus = RegSetValueExW(
        key, kRibbonsValue, 0, REG_DWORD,
        reinterpret_cast<const BYTE*>(&ribbons), sizeof(ribbons));
    RegCloseKey(key);
    return versionStatus == ERROR_SUCCESS && ribbonsStatus == ERROR_SUCCESS;
}

} // namespace screensaver_settings
