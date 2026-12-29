// ============================================================================
// ScreensaverStatus.exe — CLI-мост для dsh: отправить строку статуса
// запущенному скринсейверу через разделяемую память StatusChannel.
//
//   ScreensaverStatus.exe "Генерация кода завершена на 80%"
//   ScreensaverStatus.exe --clear
// ============================================================================

#include "../src/status_channel.h"

#include <windows.h>
#include <cstdio>
#include <string>

namespace {

void PrintUsage() {
    std::fputs("Usage:\n", stderr);
    std::fputs("  ScreensaverStatus.exe \"Text to display\"\n", stderr);
    std::fputs("  ScreensaverStatus.exe --clear\n", stderr);
    std::fputs("Exit codes: 0 = sent, 1 = channel unavailable/write failed, 2 = usage error.\n", stderr);
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) {
        PrintUsage();
        return 2;
    }

    const std::wstring first = argv[1];
    if (first == L"--help" || first == L"/?" || first == L"-h") {
        PrintUsage();
        return 0;
    }

    std::wstring text;
    if (first == L"--clear") {
        if (argc != 2) {
            PrintUsage();
            return 2;
        }
        text.clear();
    } else {
        for (int i = 1; i < argc; ++i) {
            if (i > 1) {
                text += L' ';
            }
            if (argv[i]) {
                text += argv[i];
            }
        }
    }

    if (!status_ipc::PublishStatus(text)) {
        std::fputs("Screensaver status channel is not available. Start the screensaver first.\n", stderr);
        return 1;
    }

    std::fputs(text.empty() ? "Status cleared.\n" : "Status sent.\n", stdout);
    return 0;
}
