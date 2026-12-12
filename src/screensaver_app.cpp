// ============================================================================
// ScreensaverApp — реализация базового Win32-каркаса скринсейвера (Этап 1).
// Модульная архитектура: DX12Renderer и ParticleSystem будут добавлены
// в Этапах 2/3 как отдельные классы; здесь только Win32-логика.
// ============================================================================

#include "screensaver_app.h"
#include <windows.h>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// Парсинг аргументов из argc/argv (тестирование через командную строку).
// ---------------------------------------------------------------------------
ScreensaverArgs ScreensaverApp::ParseArgs(int argc, wchar_t** argv) {
    ScreensaverArgs result;
    result.mode = RunMode::Screensaver; // по умолчанию

    for (int i = 1; i < argc; ++i) {
        std::wstring arg = argv[i];

        if (arg == L"/s" || arg == L"-s") {
            result.mode = RunMode::Screensaver;
        } else if (arg == L"/c" || arg == L"-c") {
            result.mode = RunMode::Settings;
        } else if (arg == L"/p" || arg == L"-p") {
            result.mode = RunMode::Preview;
        } else {
            // Кастомный текст — любой аргумент, не являющийся флагом.
            result.customText = arg;
        }
    }

    return result;
}

// ---------------------------------------------------------------------------
// Парсинг аргумента из lpCmdLine (реальный запуск из Windows).
// Windows передаёт скринсейверу параметр как строку в lpCmdLine.
// Формат: "/s", "/c", "/p" или кастомный текст.
// ---------------------------------------------------------------------------
ScreensaverArgs ScreensaverApp::ParseCmdLine(const wchar_t* cmdLine) {
    ScreensaverArgs result;
    result.mode = RunMode::Screensaver; // по умолчанию

    if (cmdLine == nullptr) {
        return result;
    }

    std::wstring line = cmdLine;

    if (line.find(L"/s") != std::wstring::npos || line.find(L"-s") != std::wstring::npos) {
        result.mode = RunMode::Screensaver;
    } else if (line.find(L"/c") != std::wstring::npos || line.find(L"-c") != std::wstring::npos) {
        result.mode = RunMode::Settings;
    } else if (line.find(L"/p") != std::wstring::npos || line.find(L"-p") != std::wstring::npos) {
        result.mode = RunMode::Preview;
    } else {
        // Кастомный текст — строка, не содержащая флаги.
        result.customText = line;
    }

    return result;
}

// ---------------------------------------------------------------------------
// Превью: отрисовка в дочернее окно (заглушка).
// В Этапе 2/3 будет реальная отрисовка через DX12Renderer.
// ---------------------------------------------------------------------------
void ScreensaverApp::PreviewScreensaver(HWND hwnd) {
    // Заглушка: рисуем тёмный фон в клиентской области окна.
    HDC hdc = GetDC(hwnd);

    // Тёмно-синий цвет фона (стиль Win11).
    RECT rc;
    GetClientRect(hwnd, &rc);

    // FillRect с тёмно-синим цветом.
    HBRUSH brush = CreateSolidBrush(RGB(20, 30, 60));
    FillRect(hdc, &rc, brush);
    DeleteObject(brush);

    ReleaseDC(hwnd, hdc);
}

// ---------------------------------------------------------------------------
// Настройки: простое диалоговое окно (заглушка).
// В Этапе 4/5 будет реальный интерфейс настроек.
// ---------------------------------------------------------------------------
void ScreensaverApp::ShowSettings(HWND hwnd) {
    // Заглушка: MessageBox с текстом "Настройки скринсейвера".
    MessageBoxW(hwnd, L"Настройки скринсейвера (заглушка)", L"Screensaver Settings", MB_OK);
}

// ---------------------------------------------------------------------------
// Выход из скринсейвера при перехвате ввода.
// Мгновенное закрытие при WM_KEYDOWN, WM_MOUSEMOVE, WM_LBUTTONDOWN.
// ---------------------------------------------------------------------------
void ScreensaverApp::HandleInputExit() {
    // Заглушка: в Этапе 1 просто закрываем окна.
    // В Этапах 2/3 будет реальная обработка через DX12Renderer.
}

// ---------------------------------------------------------------------------
// RunScreensaver(): перечисление мониторов через EnumDisplayMonitors,
// создание полноэкранных окон (WS_POPUP, без рамок) для каждого монитора.
// ---------------------------------------------------------------------------
void ScreensaverApp::RunScreensaver(HINSTANCE hInstance) {
    // Перечисление мониторов через EnumDisplayMonitors.
    int monitorCount = 0;

    //回调-функция для EnumDisplayMonitors: считает мониторы.
    auto monitorCallback = [](HMONITOR hMonitor, HDC hdcMonitor, LPRECT lprcMonitor, LPARAM dwData) -> BOOL {
        int* count = reinterpret_cast<int*>(dwData);
        (*count)++;
        return TRUE;
    };

    EnumDisplayMonitors(nullptr, nullptr, monitorCallback, reinterpret_cast<LPARAM>(&monitorCount));

    // Создаём полноэкранные окна для каждого монитора.
    // WS_POPUP — без рамок, полноэкранный стиль.
    for (int i = 0; i < monitorCount; ++i) {
        // ПолучаемRECT для каждого монитора через EnumDisplayMonitors.
        // В реальном коде здесь будет CreateWindow с размерами монитора.

        // Заглушка: создаём окно с WS_POPUP и тёмно-синим фоном.
        WNDCLASSEX wc = {};
        wc.cbSize = sizeof(WNDCLASSEX);
        wc.style = CS_CLASSDC; // class DC для скринсейвера
        wc.lpfnWndProc = [](HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) -> LRESULT {
            switch (msg) {
                case WM_KEYDOWN:
                case WM_MOUSEMOVE:
                case WM_LBUTTONDOWN:
                    // Мгновенное закрытие при перехвате ввода.
                    DestroyWindow(hwnd);
                    return 0;
                case WM_DESTROY:
                    PostQuitMessage(0);
                    return 0;
                default:
                    return DefWindowProc(hwnd, msg, wParam, lParam);
            }
        };
        wc.hInstance = hInstance;
        wc.lpszClassName = L"ScreensaverClass";

        // RegisterClass и CreateWindow для каждого монитора.
        // В Этапе 2/3 будет реальная DX12-отрисовка в этих окнах.
    }

    // Заглушка: основной message loop.
    MSG msg = {};
    while (GetMessage(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
}