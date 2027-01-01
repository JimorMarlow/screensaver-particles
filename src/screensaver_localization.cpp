#include "screensaver_localization.h"

#include <cwchar>

namespace screensaver_localization {

namespace {

constexpr Strings kRussian = {
    L"Particle Screensaver — настройки",
    L"Показывать фоновые ленты",
    L"Затухание свечения частиц",
    L"OK",
    L"Отмена",
    L"Применить",
    L"Версия ",
    L"Не удалось сохранить настройки в HKCU\\Software\\ParticleScreensaver.",
    L"Не удалось открыть окно настроек.",
};

constexpr Strings kEnglish = {
    L"Particle Screensaver — Settings",
    L"Show background ribbons",
    L"Particle glow falloff",
    L"OK",
    L"Cancel",
    L"Apply",
    L"Version ",
    L"Could not save settings to HKCU\\Software\\ParticleScreensaver.",
    L"Could not open the settings window.",
};

constexpr Strings kChinese = {
    L"Particle Screensaver — 设置",
    L"显示背景丝带",
    L"粒子光晕衰减",
    L"确定",
    L"取消",
    L"应用",
    L"版本 ",
    L"无法将设置保存到 HKCU\\Software\\ParticleScreensaver。",
    L"无法打开设置窗口。",
};

bool IsSupported(LANGID languageId) {
    const WORD primary = PRIMARYLANGID(languageId);
    return primary == LANG_RUSSIAN || primary == LANG_ENGLISH || primary == LANG_CHINESE;
}

} // namespace

const Strings& ForLanguage(LANGID languageId) {
    switch (PRIMARYLANGID(languageId)) {
    case LANG_RUSSIAN:
        return kRussian;
    case LANG_CHINESE:
        return kChinese;
    case LANG_ENGLISH:
    default:
        return kEnglish;
    }
}

const Strings& ForSystem() {
    // QA-only override for screenshots/tests; normal runs always use Windows UI language.
    wchar_t overrideLanguage[16] = {};
    const DWORD overrideLength = GetEnvironmentVariableW(
        L"PARTICLE_SCREENSAVER_UI_LANG", overrideLanguage, _countof(overrideLanguage));
    if (overrideLength > 0 && overrideLength < _countof(overrideLanguage)) {
        if (_wcsnicmp(overrideLanguage, L"ru", 2) == 0) {
            return kRussian;
        }
        if (_wcsnicmp(overrideLanguage, L"zh", 2) == 0) {
            return kChinese;
        }
        if (_wcsnicmp(overrideLanguage, L"en", 2) == 0) {
            return kEnglish;
        }
    }
    const LANGID userLanguage = GetUserDefaultUILanguage();
    if (IsSupported(userLanguage)) {
        return ForLanguage(userLanguage);
    }
    const LANGID systemLanguage = GetSystemDefaultUILanguage();
    if (IsSupported(systemLanguage)) {
        return ForLanguage(systemLanguage);
    }
    return kEnglish;
}

} // namespace screensaver_localization
