// ============================================================================
// main.cpp — точка входа wWinMain и разбор аргументов (/s, /c, /p).
// Этап 1: Win32-каркас. Этап 2: подключён DX12Renderer.
// ============================================================================

#include <windows.h>

#include "screensaver_app.h"

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR pCmdLine, int) {
    // COM нужен WIC (текстовая маска DirectWrite/Direct2D -> WIC-битмап).
    const HRESULT comResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    // Корректные координаты и размеры окон на мониторах с разным DPI.
    if (!SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {
        SetProcessDPIAware(); // запасной вариант для старых версий Windows
    }

    const ScreensaverArgs args = ScreensaverApp::ParseCmdLine(pCmdLine);
    ScreensaverApp app;

    switch (args.mode) {
    case RunMode::Screensaver:
        app.RunScreensaver(hInstance, args.customText);
        break;

    case RunMode::Preview:
        app.PreviewScreensaver(args.previewParent, hInstance, args.customText);
        break;

    case RunMode::Settings:
        app.ShowSettings(args.settingsParent);
        break;
    }

    if (SUCCEEDED(comResult)) {
        CoUninitialize();
    }
    return 0;
}
