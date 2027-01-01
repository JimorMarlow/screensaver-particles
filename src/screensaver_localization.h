#pragma once

#include <windows.h>

// UI strings for the /c settings dialog. Language is chosen from the Windows
// display language; unsupported languages fall back to English.
namespace screensaver_localization {

struct Strings {
    const wchar_t* title;
    const wchar_t* ribbonsCheckbox;
    const wchar_t* glowLabel;
    const wchar_t* ok;
    const wchar_t* cancel;
    const wchar_t* apply;
    const wchar_t* versionPrefix;
    const wchar_t* saveError;
    const wchar_t* openError;
};

const Strings& ForLanguage(LANGID languageId);
const Strings& ForSystem();

} // namespace screensaver_localization
