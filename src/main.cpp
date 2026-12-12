// ============================================================================
// main.cpp — точка входа wWinMain и парсинг аргументов (/s, /c, /p).
// Этап 1: базовая архитектура и Win32 (каркас).
// Модульная архитектура: DX12Renderer и ParticleSystem будут добавлены
// в Этапах 2/3 как отдельные классы.
// ============================================================================

#include <windows.h>
#include "screensaver_app.h"

// ---------------------------------------------------------------------------
// wWinMain — точка входа для Windows-скринсейвера.
// Windows передаёт скринсейверу параметр как строку в lpCmdLine.
// Формат аргументов: "/s", "/c", "/p" или кастомный текст.
// ---------------------------------------------------------------------------
int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR pCmdLine, int nCmdShow) {
    // Парсим аргумент из lpCmdLine (реальный запуск из Windows).
    ScreensaverArgs args = ScreensaverApp::ParseCmdLine(pCmdLine);

    // По умолчанию — запуск скринсейвера (/s или без аргумента).
    switch (args.mode) {
        case RunMode::Screensaver:
            // Запуск полноэкранных окон на всех мониторах.
            // RunScreensaver(): перечисление мониторов через EnumDisplayMonitors,
            // создание полноэкранных окон (WS_POPUP) для каждого монитора.
            ScreensaverApp app;
            app.RunScreensaver(hInstance);
            break;

        case RunMode::Settings:
            // Настройки: простое диалоговое окно (заглушка).
            // ShowSettings(HWND): MessageBox с текстом "Настройки скринсейвера".
            HWND settingsHwnd = CreateWindowW(
                L"ScreensaverClass",
                L"Screensaver Settings",
                WS_OVERLAPPEDWINDOW,
                CW_USEDEFAULT, CW_USEDEFAULT, 400, 300,
                nullptr, nullptr, hInstance, nullptr);

            if (settingsHwnd) {
                ShowSettings(settingsHwnd);
                // Message loop для диалогового окна.
                MSG msg = {};
                while (GetMessage(&msg, nullptr, 0, 0)) {
                    TranslateMessage(&msg);
                    DispatchMessage(&msg);
                }
            }
            break;

        case RunMode::Preview:
            // Превью: отрисовка в дочернее окно (заглушка).
            // PreviewScreensaver(HWND): тёмно-синий фон в клиентской области.
            HWND previewHwnd = CreateWindowW(
                L"ScreensaverClass",
                L"Screensaver Preview",
                WS_OVERLAPPEDWINDOW,
                CW_USEDEFAULT, CW_USEDEFAULT, 600, 400,
                nullptr, nullptr, hInstance, nullptr);

            if (previewHwnd) {
                ShowWindow(previewHwnd, nCmdShow);
                PreviewScreensaver(previewHwnd);
                // Message loop для превью-окна.
                MSG msg = {};
                while (GetMessage(&msg, nullptr, 0, 0)) {
                    TranslateMessage(&msg);
                    DispatchMessage(&msg);
                }
            }
            break;
    }

    return 0;
}