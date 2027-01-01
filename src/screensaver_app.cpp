// ============================================================================
// ScreensaverApp — Win32-логика скринсейвера и связь с DX12Renderer.
// Этап 1: режимы, окна на всех мониторах, превью, настройки, выход по вводу.
// Этап 2: один DX12Renderer на процесс, по swap chain на каждое окно.
// ============================================================================

#include "screensaver_app.h"
#include "screensaver_localization.h"
#include "screensaver_settings.h"
#include "../build/version_generated.h"

#include <commctrl.h>
#include <shellapi.h>
#include <algorithm>
#include <limits>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")

namespace {

constexpr wchar_t kWindowClassName[] = L"ParticleScreensaverWindow";
constexpr int kSettingsDialogId = 201;
constexpr int kRibbonsCheckId = 1001;
constexpr int kApplyButtonId = 1002;
constexpr int kGlowLabelId = 1003;
constexpr int kGlowValueId = 1004;
constexpr int kGlowSliderId = 1005;
constexpr int kVersionId = 1006;

int GlowValueFromDialog(HWND dialog) {
    const LRESULT value = SendDlgItemMessageW(dialog, kGlowSliderId, TBM_GETPOS, 0, 0);
    return std::clamp(static_cast<int>(value), 0, 100);
}

void UpdateGlowValueText(HWND dialog) {
    const std::wstring text = std::to_wstring(GlowValueFromDialog(dialog)) + L"%";
    SetDlgItemTextW(dialog, kGlowValueId, text.c_str());
}

bool SaveSettingsFromDialog(HWND dialog) {
    screensaver_settings::Settings settings;
    settings.ribbonsEnabled =
        IsDlgButtonChecked(dialog, kRibbonsCheckId) == BST_CHECKED;
    settings.glowFalloffPercent = GlowValueFromDialog(dialog);
    if (screensaver_settings::Save(settings)) {
        return true;
    }
    const screensaver_localization::Strings& strings =
        screensaver_localization::ForSystem();
    MessageBoxW(dialog,
                strings.saveError, strings.title,
                MB_OK | MB_ICONERROR);
    return false;
}

std::wstring ToLowerCopy(const std::wstring& text) {
    std::wstring lower = text;
    if (!lower.empty()) {
        CharLowerBuffW(lower.data(), static_cast<DWORD>(lower.size()));
    }
    return lower;
}

// Аргумент HWND от Windows — десятичное число (иногда с 0x).
bool TryParseHwnd(const std::wstring& text, HWND& out) {
    if (text.empty()) {
        return false;
    }

    int base = 10;
    if (text.size() > 2 && text[0] == L'0' && (text[1] == L'x' || text[1] == L'X')) {
        base = 16;
    }

    wchar_t* end = nullptr;
    const unsigned long long value = wcstoull(text.c_str(), &end, base);
    if (end == text.c_str() || *end != L'\0' || value == 0) {
        return false;
    }
    if (value > static_cast<unsigned long long>(std::numeric_limits<UINT_PTR>::max())) {
        return false;
    }

    out = reinterpret_cast<HWND>(static_cast<UINT_PTR>(value));
    return true;
}

ScreensaverArgs ParseTokens(const std::vector<std::wstring>& tokens) {
    ScreensaverArgs result;
    std::wstring customText;

    for (size_t i = 0; i < tokens.size(); ++i) {
        const std::wstring& raw = tokens[i];
        const std::wstring lower = ToLowerCopy(raw);

        // /s — скринсейвер.
        if (lower == L"/s" || lower == L"-s") {
            result.mode = RunMode::Screensaver;
            continue;
        }

        // /c и /c:<HWND> — настройки (родитель необязателен).
        if (lower == L"/c" || lower == L"-c" || lower == L"/c:" || lower == L"-c:") {
            result.mode = RunMode::Settings;
            if (!result.settingsParent && i + 1 < tokens.size()) {
                HWND hwnd = nullptr;
                if (TryParseHwnd(tokens[i + 1], hwnd)) {
                    result.settingsParent = hwnd;
                    ++i;
                }
            }
            continue;
        }
        if (lower.rfind(L"/c:", 0) == 0 || lower.rfind(L"-c:", 0) == 0) {
            result.mode = RunMode::Settings;
            HWND hwnd = nullptr;
            if (TryParseHwnd(raw.substr(3), hwnd)) {
                result.settingsParent = hwnd;
            }
            continue;
        }

        // /p <HWND> и /p:<HWND> — превью в дочернем окне.
        if (lower == L"/p" || lower == L"-p" || lower == L"/p:" || lower == L"-p:") {
            result.mode = RunMode::Preview;
            if (!result.previewParent && i + 1 < tokens.size()) {
                HWND hwnd = nullptr;
                if (TryParseHwnd(tokens[i + 1], hwnd)) {
                    result.previewParent = hwnd;
                    ++i;
                }
            }
            continue;
        }
        if (lower.rfind(L"/p:", 0) == 0 || lower.rfind(L"-p:", 0) == 0) {
            result.mode = RunMode::Preview;
            HWND hwnd = nullptr;
            if (TryParseHwnd(raw.substr(3), hwnd)) {
                result.previewParent = hwnd;
            }
            continue;
        }

        // Неизвестные переключатели игнорируем.
        if (lower.size() >= 2 && (lower[0] == L'/' || lower[0] == L'-')) {
            continue;
        }

        // Остальные слова — кастомный текст (пригодится на Этапе 4).
        if (!customText.empty()) {
            customText += L' ';
        }
        customText += raw;
    }

    result.customText = customText;
    return result;
}

BOOL CALLBACK EnumMonitorsProc(HMONITOR, HDC, LPRECT rect, LPARAM lParam) {
    auto* monitors = reinterpret_cast<std::vector<RECT>*>(lParam);
    if (rect && monitors) {
        monitors->push_back(*rect);
    }
    return TRUE;
}

} // namespace

// ---------------------------------------------------------------------------
// Парсинг аргументов
// ---------------------------------------------------------------------------

ScreensaverArgs ScreensaverApp::ParseArgs(int argc, wchar_t** argv) {
    std::vector<std::wstring> tokens;
    if (argv) {
        for (int i = 1; i < argc; ++i) { // argv[0] — имя программы
            if (argv[i]) {
                tokens.emplace_back(argv[i]);
            }
        }
    }
    return ParseTokens(tokens);
}

ScreensaverArgs ScreensaverApp::ParseCmdLine(const wchar_t* cmdLine) {
    if (cmdLine == nullptr || *cmdLine == L'\0') {
        return ScreensaverArgs(); // без аргументов — /s
    }

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(cmdLine, &argc);
    if (!argv) {
        return ScreensaverArgs();
    }

    std::vector<std::wstring> tokens;
    tokens.reserve(static_cast<size_t>(argc));
    for (int i = 0; i < argc; ++i) {
        if (argv[i]) {
            tokens.emplace_back(argv[i]);
        }
    }
    LocalFree(argv);
    return ParseTokens(tokens);
}

// ---------------------------------------------------------------------------
// Окно и его сообщения
// ---------------------------------------------------------------------------

bool ScreensaverApp::RegisterWindowClass(HINSTANCE hInstance) {
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &ScreensaverApp::WindowProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kWindowClassName;

    if (RegisterClassExW(&wc) == 0) {
        if (GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            return false;
        }
    }
    return true;
}

LRESULT CALLBACK ScreensaverApp::WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    ScreensaverApp* app = nullptr;

    if (msg == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        app = static_cast<ScreensaverApp*>(create->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    } else {
        app = reinterpret_cast<ScreensaverApp*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (app) {
        switch (msg) {
        // Мгновенный выход из полноэкранного скринсейвера по вводу.
        // В режиме превью ввод не должен закрывать чужое окно настроек.
        case WM_KEYDOWN:
        case WM_LBUTTONDOWN:
            if (app->mode_ == RunMode::Screensaver) {
                app->RequestExit();
                return 0;
            }
            break;

        case WM_MOUSEMOVE:
            if (app->mode_ == RunMode::Screensaver) {
                // При показе окна Windows может прислать синтетический
                // WM_MOUSEMOVE, хотя курсор не двигался. Выходим только при
                // реальном смещении курсора относительно позиции на старте.
                POINT current = {};
                if (!app->hasInitialCursorPos_ || !GetCursorPos(&current)) {
                    app->RequestExit();
                    return 0;
                }
                if (current.x != app->initialCursorPos_.x ||
                    current.y != app->initialCursorPos_.y) {
                    app->RequestExit();
                }
                return 0;
            }
            break;

        case WM_SIZE: {
            if (wParam != SIZE_MINIMIZED) {
                const UINT width = LOWORD(lParam);
                const UINT height = HIWORD(lParam);
                const int index = app->renderer_.FindSwapChain(hwnd);
                if (index >= 0 && width > 0 && height > 0) {
                    app->renderer_.ResizeSwapChain(static_cast<UINT>(index), width, height);
                }
            }
            return 0;
        }

        case WM_ERASEBKGND:
            return 1; // фон рисует DX12, без мерцания GDI

        case WM_PAINT: {
            PAINTSTRUCT ps = {};
            BeginPaint(hwnd, &ps);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            app->exitRequested_ = true;
            PostQuitMessage(0);
            return 0;

        default:
            break;
        }
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void ScreensaverApp::RequestExit() {
    if (exitRequested_) {
        return;
    }
    exitRequested_ = true;
    PostQuitMessage(0);
}

// ---------------------------------------------------------------------------
// Настройки: модальный диалог /c[:<HWND>]. Значения читаются из HKCU при
// открытии; OK и Применить сохраняют их, Отмена — не сохраняет.
// ---------------------------------------------------------------------------

INT_PTR CALLBACK ScreensaverApp::SettingsDialogProc(HWND dialog, UINT msg,
                                                    WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_INITDIALOG: {
        const screensaver_settings::Settings settings = screensaver_settings::Load();
        const screensaver_localization::Strings& strings =
            screensaver_localization::ForSystem();
        SetWindowTextW(dialog, strings.title);
        SetDlgItemTextW(dialog, kRibbonsCheckId, strings.ribbonsCheckbox);
        SetDlgItemTextW(dialog, kGlowLabelId, strings.glowLabel);
        SetDlgItemTextW(dialog, IDOK, strings.ok);
        SetDlgItemTextW(dialog, IDCANCEL, strings.cancel);
        SetDlgItemTextW(dialog, kApplyButtonId, strings.apply);
        const std::wstring versionText =
            std::wstring(strings.versionPrefix) + APP_VERSION_PRODUCT_W;
        SetDlgItemTextW(dialog, kVersionId, versionText.c_str());
        CheckDlgButton(dialog, kRibbonsCheckId,
                       settings.ribbonsEnabled ? BST_CHECKED : BST_UNCHECKED);
        SendDlgItemMessageW(dialog, kGlowSliderId, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
        SendDlgItemMessageW(dialog, kGlowSliderId, TBM_SETTICFREQ, 10, 0);
        SendDlgItemMessageW(dialog, kGlowSliderId, TBM_SETPOS, TRUE,
                            settings.glowFalloffPercent);
        UpdateGlowValueText(dialog);
        return TRUE;
    }
    case WM_HSCROLL:
        if (reinterpret_cast<HWND>(lParam) == GetDlgItem(dialog, kGlowSliderId)) {
            UpdateGlowValueText(dialog);
            return TRUE;
        }
        break;
    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case IDOK:
            if (SaveSettingsFromDialog(dialog)) {
                EndDialog(dialog, IDOK);
            }
            return TRUE;
        case kApplyButtonId:
            SaveSettingsFromDialog(dialog);
            return TRUE;
        case IDCANCEL:
            EndDialog(dialog, IDCANCEL);
            return TRUE;
        default:
            break;
        }
        break;
    case WM_CLOSE:
        EndDialog(dialog, IDCANCEL);
        return TRUE;
    default:
        break;
    }
    return FALSE;
}

void ScreensaverApp::ShowSettings(HWND hwnd) {
    HWND owner = (hwnd && IsWindow(hwnd)) ? hwnd : nullptr;
    INITCOMMONCONTROLSEX controls = {};
    controls.dwSize = sizeof(controls);
    controls.dwICC = ICC_BAR_CLASSES;
    InitCommonControlsEx(&controls);
    const INT_PTR result = DialogBoxParamW(
        GetModuleHandleW(nullptr), MAKEINTRESOURCEW(kSettingsDialogId), owner,
        &ScreensaverApp::SettingsDialogProc, 0);
    if (result == -1) {
        const screensaver_localization::Strings& strings =
            screensaver_localization::ForSystem();
        MessageBoxW(owner, strings.openError, strings.title,
                    MB_OK | MB_ICONERROR);
    }
}

// ---------------------------------------------------------------------------
// Запуск и очистка
// ---------------------------------------------------------------------------

void ScreensaverApp::ShowError(const std::wstring& message) {
    OutputDebugStringW((L"[Screensaver] " + message + L"\n").c_str());
    MessageBoxW(nullptr, message.c_str(), L"Particle Screensaver",
                MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
}

void ScreensaverApp::Cleanup() {
    // Сначала мгновенно убираем окно и возвращаем курсор: реакция на ввод
    // не должна ждать освобождения GPU-ресурсов. Сами swap chains отпускаем
    // ниже, пока HWND ещё существуют (скрытое окно — всё ещё валидный HWND).
    if (cursorHidden_) {
        while (ShowCursor(TRUE) < 0) {
        }
        cursorHidden_ = false;
    }
    for (HWND hwnd : windows_) {
        if (IsWindow(hwnd)) {
            ShowWindow(hwnd, SW_HIDE);
        }
    }

    if (mode_ == RunMode::Screensaver) {
        // Полноэкранный скринсейвер закрывается по вводу максимально быстро:
        // окно уже скрыто и курсор восстановлен, а D3D12-ресурсы, потоки и
        // дескрипторы процесса освобождает ОС. Не ждём десятки миллисекунд
        // на разрушение ID3D12Device и DLL-хуки при штатном ExitProcess.
        TerminateProcess(GetCurrentProcess(), 0);
    }

    statusChannel_.Shutdown();
    renderer_.Shutdown();

    for (HWND hwnd : windows_) {
        if (IsWindow(hwnd)) {
            DestroyWindow(hwnd);
        }
    }
    windows_.clear();
    previewParent_ = nullptr;
    hasInitialCursorPos_ = false;
}

float ScreensaverApp::PrimaryAspectRatio() const {
    if (windows_.empty()) {
        return 16.0f / 9.0f;
    }
    RECT client = {};
    if (!GetClientRect(windows_.front(), &client)) {
        return 16.0f / 9.0f;
    }
    const int width = client.right - client.left;
    const int height = client.bottom - client.top;
    if (width <= 0 || height <= 0) {
        return 16.0f / 9.0f;
    }
    return static_cast<float>(width) / static_cast<float>(height);
}

void ScreensaverApp::RunScreensaver(HINSTANCE hInstance, const std::wstring& customText) {
    hInstance_ = hInstance;
    customText_ = customText;
    mode_ = RunMode::Screensaver;
    exitRequested_ = false;
    previewParent_ = nullptr;

    if (!RegisterWindowClass(hInstance)) {
        ShowError(L"Не удалось зарегистрировать класс окна.");
        return;
    }

    std::vector<RECT> monitors;
    if (!EnumDisplayMonitors(nullptr, nullptr, EnumMonitorsProc,
                             reinterpret_cast<LPARAM>(&monitors)) ||
        monitors.empty()) {
        ShowError(L"Не удалось перечислить мониторы через EnumDisplayMonitors.");
        return;
    }

    // Полноэкранное окно без рамок на каждый монитор.
    for (const RECT& rect : monitors) {
        const int width = rect.right - rect.left;
        const int height = rect.bottom - rect.top;
        if (width <= 0 || height <= 0) {
            continue;
        }

        HWND hwnd = CreateWindowExW(WS_EX_TOPMOST, kWindowClassName,
                                    L"Particle Screensaver",
                                    WS_POPUP, // без рамок и заголовка
                                    rect.left, rect.top, width, height,
                                    nullptr, nullptr, hInstance, this);
        if (!hwnd) {
            ShowError(L"Не удалось создать полноэкранное окно для монитора.");
            Cleanup();
            return;
        }
        windows_.push_back(hwnd);
    }

    if (windows_.empty()) {
        ShowError(L"Не найдено ни одного монитора с ненулевым размером.");
        Cleanup();
        return;
    }

    if (!renderer_.Initialize()) {
        ShowError(L"Не удалось инициализировать DirectX 12:\n" + renderer_.LastError());
        Cleanup();
        return;
    }

    for (HWND hwnd : windows_) {
        RECT client = {};
        GetClientRect(hwnd, &client);
        const UINT width = static_cast<UINT>(client.right - client.left);
        const UINT height = static_cast<UINT>(client.bottom - client.top);

        UINT index = 0;
        if (!renderer_.AddSwapChain(hwnd, width, height, &index)) {
            ShowError(L"Не удалось создать swap chain:\n" + renderer_.LastError());
            Cleanup();
            return;
        }
    }

    // Курсор скрываем только в полноэкранном режиме.
    while (ShowCursor(FALSE) >= 0) {
    }
    cursorHidden_ = true;
    initialCursorPos_ = {};
    hasInitialCursorPos_ = (GetCursorPos(&initialCursorPos_) != FALSE);

    for (HWND hwnd : windows_) {
        ShowWindow(hwnd, SW_SHOW);
    }
    SetForegroundWindow(windows_.front());
    SetFocus(windows_.front());

    settings_ = screensaver_settings::Load();
    if (!particles_.Initialize(customText_, PrimaryAspectRatio(), settings_.ribbonsEnabled)) {
        ShowError(L"Не удалось инициализировать текстовую анимацию:\n" + particles_.LastError());
        Cleanup();
        return;
    }
    if (!statusChannel_.Initialize()) {
        // IPC — необязательная возможность: без него скринсейвер работает как обычно.
        OutputDebugStringW((L"[Screensaver] IPC status channel unavailable: " +
                            statusChannel_.LastError() + L"\n").c_str());
    }
    RenderLoop();
    Cleanup();
}

// ---------------------------------------------------------------------------
// Превью: дочернее окно внутри HWND, переданного через /p <HWND>.
// ---------------------------------------------------------------------------

void ScreensaverApp::PreviewScreensaver(HWND parentHwnd, HINSTANCE hInstance,
                                        const std::wstring& customText) {
    hInstance_ = hInstance;
    customText_ = customText;
    mode_ = RunMode::Preview;
    exitRequested_ = false;
    previewParent_ = parentHwnd;

    // Без корректного родителя превью показать некуда.
    if (!parentHwnd || !IsWindow(parentHwnd)) {
        Cleanup();
        return;
    }

    if (!RegisterWindowClass(hInstance)) {
        ShowError(L"Не удалось зарегистрировать класс окна.");
        return;
    }

    RECT parentRect = {};
    GetClientRect(parentHwnd, &parentRect);
    int width = parentRect.right - parentRect.left;
    int height = parentRect.bottom - parentRect.top;
    if (width < 1) {
        width = 1;
    }
    if (height < 1) {
        height = 1;
    }

    HWND child = CreateWindowExW(0, kWindowClassName, L"", WS_CHILD | WS_VISIBLE,
                                 0, 0, width, height,
                                  parentHwnd, nullptr, hInstance, this);
    if (!child) {
        const DWORD error = GetLastError();
        ShowError(L"Не удалось создать дочернее окно превью (код ошибки " +
                  std::to_wstring(error) + L").");
        Cleanup();
        return;
    }
    windows_.push_back(child);

    if (!renderer_.Initialize()) {
        ShowError(L"Не удалось инициализировать DirectX 12:\n" + renderer_.LastError());
        Cleanup();
        return;
    }

    UINT index = 0;
    if (!renderer_.AddSwapChain(child, static_cast<UINT>(width), static_cast<UINT>(height),
                                &index)) {
        ShowError(L"Не удалось создать swap chain для превью:\n" + renderer_.LastError());
        Cleanup();
        return;
    }

    settings_ = screensaver_settings::Load();
    if (!particles_.Initialize(customText_, PrimaryAspectRatio(), settings_.ribbonsEnabled)) {
        ShowError(L"Не удалось инициализировать текстовую анимацию:\n" + particles_.LastError());
        Cleanup();
        return;
    }
    if (!statusChannel_.Initialize()) {
        OutputDebugStringW((L"[Screensaver] IPC status channel unavailable: " +
                            statusChannel_.LastError() + L"\n").c_str());
    }
    RenderLoop();
    Cleanup();
}

// ---------------------------------------------------------------------------
// Основной цикл: сообщения Win32 + кадр DX12 (очистка тёмно-синим).
// Present(1, 0) синхронизирует цикл с вертикальной развёрткой.
// ---------------------------------------------------------------------------

void ScreensaverApp::RenderLoop() {
    LARGE_INTEGER frequency = {};
    LARGE_INTEGER previousCounter = {};
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&previousCounter);
    float elapsedSeconds = 0.0f;
    ULONGLONG nextSettingsPoll = 0;

    while (!exitRequested_) {
        MSG msg = {};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                exitRequested_ = true;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (exitRequested_) {
            break;
        }

        // Дельта времени реального таймера; длинные паузы ограничиваем,
        // чтобы после сна/диалога частицы не делали рывок.
        LARGE_INTEGER nowCounter = {};
        QueryPerformanceCounter(&nowCounter);
        float deltaSeconds = 0.0f;
        if (frequency.QuadPart > 0) {
            const double seconds =
                static_cast<double>(nowCounter.QuadPart - previousCounter.QuadPart) /
                static_cast<double>(frequency.QuadPart);
            deltaSeconds = static_cast<float>(seconds);
        }
        previousCounter = nowCounter;
        if (deltaSeconds < 0.0f) {
            deltaSeconds = 0.0f;
        }
        if (deltaSeconds > 0.1f) {
            deltaSeconds = 0.1f;
        }
        elapsedSeconds += deltaSeconds;
        // Превью живёт внутри чужого окна: следим за его размером и закрытием.
        if (mode_ == RunMode::Preview) {
            if (!previewParent_ || !IsWindow(previewParent_) || windows_.empty() ||
                !IsWindow(windows_.front())) {
                exitRequested_ = true;
                break;
            }

            RECT parentRect = {};
            if (!GetClientRect(previewParent_, &parentRect)) {
                exitRequested_ = true;
                break;
            }
            int width = parentRect.right - parentRect.left;
            int height = parentRect.bottom - parentRect.top;
            if (width < 1) {
                width = 1;
            }
            if (height < 1) {
                height = 1;
            }

            RECT childRect = {};
            GetClientRect(windows_.front(), &childRect);
            const int childWidth = childRect.right - childRect.left;
            const int childHeight = childRect.bottom - childRect.top;
            if (childWidth != width || childHeight != height) {
                SetWindowPos(windows_.front(), nullptr, 0, 0, width, height,
                             SWP_NOZORDER | SWP_NOACTIVATE);
                if (!renderer_.ResizeSwapChain(0, static_cast<UINT>(width),
                                                static_cast<UINT>(height))) {
                    ShowError(L"Не удалось изменить размер превью:\n" + renderer_.LastError());
                    break;
                }
            }
        }

        // Live settings: the /c dialog writes HKCU and a running /s or /p
        // picks the new value up within a quarter of a second.
        const ULONGLONG nowTick = GetTickCount64();
        if (nowTick >= nextSettingsPoll) {
            const screensaver_settings::Settings latest = screensaver_settings::Load();
            if (latest.ribbonsEnabled != settings_.ribbonsEnabled) {
                particles_.SetRibbonsEnabled(latest.ribbonsEnabled);
            }
            settings_ = latest;
            nextSettingsPoll = nowTick + 250;
        }

        // Этап 5: новый статус от dsh через разделяемую память.
        std::wstring incomingStatus;
        if (statusChannel_.Poll(incomingStatus)) {
            particles_.SetExternalStatus(incomingStatus);
        }

        if (!particles_.Update(deltaSeconds, PrimaryAspectRatio())) {
            ShowError(L"Ошибка текстовой анимации:\n" + particles_.LastError());
            break;
        }
        if (!renderer_.RenderFrame(elapsedSeconds, particles_.Instances(),
                                    particles_.InstanceCount(), particles_.RibbonVertices(),
                                    particles_.RibbonVertexCount(), particles_.RibbonIndices(),
                                    particles_.RibbonIndexCount(),
                                    settings_.glowFalloffPercent / 100.0f)) {
            ShowError(L"Ошибка рендеринга DirectX 12:\n" + renderer_.LastError());
            break;
        }
    }
}
