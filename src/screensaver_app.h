#pragma once

// ============================================================================
// ScreensaverApp — приложение-скринсейвер (Win32 + DX12).
// Этап 1: режимы /s, /c, /p, окна на всех мониторах, выход по вводу.
// Этап 2: DX12Renderer (device, queue, swap chains, RTV, clear).
// ParticleSystem и текстовые состояния подключаются на Этапах 3–4.
// ============================================================================

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <string>
#include <vector>

#include "dx12_renderer.h"
#include "screensaver_settings.h"
#include "status_channel.h"

// Режимы запуска скринсейвера (аргументы /s, /c, /p):
//   /s — запуск полноэкранных окон на всех мониторах (режим по умолчанию)
//   /c — настройки: диалог с флажком фоновых лент
//   /p <HWND> — превью: дочернее окно внутри окна панели настроек Windows
enum class RunMode {
    Screensaver = 0,
    Settings,
    Preview
};

// Разобранные аргументы командной строки.
struct ScreensaverArgs {
    RunMode mode = RunMode::Screensaver;
    HWND previewParent = nullptr;  // /p <HWND>: родительское окно превью
    HWND settingsParent = nullptr; // /c:<HWND>: владелец окна настроек
    std::wstring customText;       // произвольные не-флаговые слова (задел на Этап 4)
};

// ScreensaverApp — единственный экземпляр на процесс.
class ScreensaverApp {
public:
    // Парсинг аргументов. Поддерживаются /s, /c, /c:<HWND>, /p <HWND>,
    // /p:<HWND> и те же формы с дефисом.
    static ScreensaverArgs ParseArgs(int argc, wchar_t** argv);
    static ScreensaverArgs ParseCmdLine(const wchar_t* cmdLine);

    // Полноэкранный скринсейвер: EnumDisplayMonitors -> WS_POPUP-окно
    // на каждый монитор -> общий DX12Renderer -> цикл рендеринга.
    void RunScreensaver(HINSTANCE hInstance, const std::wstring& customText);

    // Превью в дочернем окне переданного родителя (режим /p).
    void PreviewScreensaver(HWND parentHwnd, HINSTANCE hInstance, const std::wstring& customText);

    // Настройки: модальный Win32-диалог /c[:<HWND>] с сохранением в HKCU.
    void ShowSettings(HWND hwnd);

private:
    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static INT_PTR CALLBACK SettingsDialogProc(HWND dialog, UINT msg, WPARAM wParam, LPARAM lParam);
    bool RegisterWindowClass(HINSTANCE hInstance);
    void RenderLoop();
    void RequestExit();
    void Cleanup();
    void ShowError(const std::wstring& message);
    float PrimaryAspectRatio() const;

    HINSTANCE hInstance_ = nullptr;
    RunMode mode_ = RunMode::Screensaver;
    std::wstring customText_;
    status_ipc::StatusChannel statusChannel_;
    screensaver_settings::Settings settings_;
    ParticleSystem particles_;
    DX12Renderer renderer_;
    std::vector<HWND> windows_;
    HWND previewParent_ = nullptr;
    bool exitRequested_ = false;
    bool cursorHidden_ = false;
    POINT initialCursorPos_ = {};
    bool hasInitialCursorPos_ = false;
};
