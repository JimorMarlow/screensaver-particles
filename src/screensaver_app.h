#pragma once

// ============================================================================
// ScreensaverApp — базовый класс приложения скринсейвера (Этап 1: каркас).
// Модульная архитектура: DX12Renderer и ParticleSystem будут добавлены
// в Этапах 2/3 как отдельные классы; здесь только Win32-каркас и логика.
// ============================================================================

#include <windows.h>
#include <string>

// Режимы запуска скринсейвера (парсинг аргументов командной строки):
//   /s — запуск скринсейвера (по умолчанию, если аргументов нет)
//   /c — настройки (простое диалоговое окно-заглушка)
//   /p — превью (отрисовка в дочернее окно-заглушка)
enum class RunMode {
    Screensaver = 0, // запуск полноэкранных окон на всех мониторах
    Settings,        // /c: ShowSettings(HWND) — диалоговое окно
    Preview          // /p: PreviewScreensaver(HWND) — дочернее окно превью
};

// Структура аргументов командной строки.
struct ScreensaverArgs {
    RunMode mode = RunMode::Screensaver;
    std::wstring customText; // кастомный текст для Этапа 4 (пока не используется)
    int monitorCount = 0;    // число мониторов, обнаружено в RunScreensaver()
};

// ScreensaverApp — основной класс приложения.
// В Этапе 1 содержит только:
//   - парсинг аргументов (ParseArgs)
//   - заглушки PreviewScreensaver и ShowSettings
//   - RunScreensaver с перечислением мониторов через EnumDisplayMonitors
//   - полноэкранные окна (WS_POPUP, без рамок) для каждого монитора
//   - перехват ввода для выхода (WM_KEYDOWN, WM_MOUSEMOVE, WM_LBUTTONDOWN)
class ScreensaverApp {
public:
    // Парсинг аргументов командной строки.
    // В Windows-скринсейверах аргументы приходят от Windows как
    // "hwnd:param" или просто параметр. Здесь парсим классический
    // формат argc/argv из wWinMain для тестирования, и ALSO
    // парсим Win32-аргументы (lpCmdLine) при запуске из Windows.
    static ScreensaverArgs ParseArgs(int argc, wchar_t** argv);

    // Парсинг аргумента из lpCmdLine (реальный запуск из Windows).
    static ScreensaverArgs ParseCmdLine(const wchar_t* cmdLine);

    // Запуск скринсейвера: перечисление мониторов через EnumDisplayMonitors,
    // создание полноэкранных окон (WS_POPUP) для каждого монитора.
    void RunScreensaver(HINSTANCE hInstance);

    // Превью: отрисовка в дочернее окно (заглушка).
    static void PreviewScreensaver(HWND hwnd);

    // Настройки: простое диалоговое окно (заглушка).
    static void ShowSettings(HWND hwnd);

    // Выход из скринсейвера при перехвате ввода.
    // WM_KEYDOWN, WM_MOUSEMOVE, WM_LBUTTONDOWN — мгновенное закрытие.
    static void HandleInputExit();

private:
    ScreensaverArgs args_;

    // Статические данные для обработки аргументов.
    struct ArgParser {
        RunMode mode;
        std::wstring customText;
    };
};