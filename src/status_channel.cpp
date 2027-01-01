// ============================================================================
// StatusChannel — Memory Mapped File + seqlock (Этап 5).
// ============================================================================

#include "status_channel.h"

#include <algorithm>
#include <cstring>
#include <string>

namespace status_ipc {

namespace {

bool IsHighSurrogate(wchar_t ch) { return ch >= 0xD800 && ch <= 0xDBFF; }
bool IsLowSurrogate(wchar_t ch) { return ch >= 0xDC00 && ch <= 0xDFFF; }

// Reads one Unicode scalar value from UTF-16. Unpaired surrogates become
// U+FFFD so the sanitized result never contains a broken surrogate pair.
std::uint32_t NextCodePoint(const wchar_t* text, std::size_t length, std::size_t& pos) {
    const wchar_t first = text[pos++];
    if (IsHighSurrogate(first)) {
        if (pos < length && IsLowSurrogate(text[pos])) {
            const wchar_t second = text[pos++];
            return 0x10000u + ((static_cast<std::uint32_t>(first) - 0xD800u) << 10) +
                   (static_cast<std::uint32_t>(second) - 0xDC00u);
        }
        return 0xFFFDu;
    }
    if (IsLowSurrogate(first)) {
        return 0xFFFDu;
    }
    return static_cast<std::uint32_t>(first);
}

bool IsExtendCodePoint(std::uint32_t cp) {
    return (cp >= 0x0300u && cp <= 0x036Fu) || // combining diacritical marks
           (cp >= 0x1AB0u && cp <= 0x1AFFu) ||
           (cp >= 0x1DC0u && cp <= 0x1DFFu) ||
           (cp >= 0x20D0u && cp <= 0x20FFu) ||
           (cp >= 0xFE20u && cp <= 0xFE2Fu) ||
           (cp >= 0xFE00u && cp <= 0xFE0Fu) || // variation selectors 1–16
           (cp >= 0xE0100u && cp <= 0xE01EFu) || // variation selectors supplement
           (cp >= 0x1F3FBu && cp <= 0x1F3FFu) || // emoji skin-tone modifiers
           cp == 0x20E3u || // combining enclosing keycap
           (cp >= 0xE0020u && cp <= 0xE007Fu); // emoji tag sequence
}

bool IsRegionalIndicator(std::uint32_t cp) {
    return cp >= 0x1F1E6u && cp <= 0x1F1FFu;
}

// Truncates at a grapheme-cluster boundary. It covers combining marks,
// variation selectors, skin-tone modifiers, keycaps, tag sequences, ZWJ
// sequences and regional-indicator flag pairs.
std::size_t TruncateAtGraphemeBoundary(const std::wstring& text, std::size_t maxUnits) {
    std::size_t pos = 0;
    std::size_t lastGood = 0;
    while (pos < text.size()) {
        const std::size_t clusterStart = pos;
        const std::uint32_t base = NextCodePoint(text.c_str(), text.size(), pos);
        if (IsRegionalIndicator(base)) {
            if (pos < text.size()) {
                std::size_t lookahead = pos;
                if (IsRegionalIndicator(NextCodePoint(text.c_str(), text.size(), lookahead))) {
                    pos = lookahead;
                }
            }
        } else {
            while (pos < text.size()) {
                std::size_t lookahead = pos;
                const std::uint32_t next = NextCodePoint(text.c_str(), text.size(), lookahead);
                if (next == 0x200Du) { // ZWJ joins the following base code point
                    if (lookahead >= text.size()) {
                        break; // do not keep a dangling ZWJ
                    }
                    pos = lookahead;
                    (void)NextCodePoint(text.c_str(), text.size(), pos);
                    continue;
                }
                if (IsExtendCodePoint(next)) {
                    pos = lookahead;
                    continue;
                }
                break;
            }
        }
        if (pos > maxUnits) {
            pos = clusterStart;
            break;
        }
        lastGood = pos;
    }
    return lastGood;
}

} // namespace

std::wstring SanitizeStatusText(const wchar_t* text, std::size_t length) {
    std::wstring result;
    if (!text || length == 0) {
        return result;
    }

    result.reserve((std::min)(length, static_cast<std::size_t>(kMaxTextLength * 2)));
    std::size_t pos = 0;
    while (pos < length) {
        std::uint32_t cp = NextCodePoint(text, length, pos);
        if (cp == 0) {
            break;
        }
        if (cp < 0x20u || cp == 0x7Fu || cp == 0x2028u || cp == 0x2029u) {
            cp = L' ';
        }
        if (cp == L' ') {
            if (result.empty() || result.back() == L' ') {
                continue; // trim leading spaces and collapse repeated spaces
            }
        }
        if (cp <= 0xFFFFu) {
            result.push_back(static_cast<wchar_t>(cp));
        } else {
            const std::uint32_t value = cp - 0x10000u;
            result.push_back(static_cast<wchar_t>(0xD800u + (value >> 10)));
            result.push_back(static_cast<wchar_t>(0xDC00u + (value & 0x3FFu)));
        }
    }
    while (!result.empty() && result.back() == L' ') {
        result.pop_back();
    }
    if (result.size() > kMaxTextLength) {
        result.resize(TruncateAtGraphemeBoundary(result, kMaxTextLength));
    }
    while (!result.empty() && result.back() == L' ') {
        result.pop_back();
    }
    return result;
}

StatusChannel::~StatusChannel() {
    Shutdown();
}

bool StatusChannel::Initialize() {
    Shutdown();

    SetLastError(ERROR_SUCCESS);
    mapping_ = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                  static_cast<DWORD>(sizeof(SharedStatus)), kMappingName);
    if (!mapping_) {
        lastError_ = L"CreateFileMappingW (HRESULT/GetLastError " +
                     std::to_wstring(GetLastError()) + L")";
        return false;
    }
    const DWORD createError = GetLastError();

    void* view = MapViewOfFile(mapping_, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedStatus));
    if (!view) {
        lastError_ = L"MapViewOfFile (GetLastError " + std::to_wstring(GetLastError()) + L")";
        CloseHandle(mapping_);
        mapping_ = nullptr;
        return false;
    }
    shared_ = static_cast<SharedStatus*>(view);
    lastSequence_ = 0;

    if (createError != ERROR_ALREADY_EXISTS) {
        // Мы создали отображение: публикуем пустое начальное состояние.
        shared_->sequence = 0;
        shared_->magic = kMagic;
        shared_->version = kVersion;
        shared_->textLength = 0;
        shared_->reserved = 0;
        shared_->updatedAt = 0;
        shared_->text[0] = L'\0';
    }
    return true;
}

void StatusChannel::Shutdown() {
    if (shared_) {
        UnmapViewOfFile(shared_);
        shared_ = nullptr;
    }
    if (mapping_) {
        CloseHandle(mapping_);
        mapping_ = nullptr;
    }
    lastSequence_ = 0;
    lastError_.clear();
}

bool StatusChannel::Poll(std::wstring& status) {
    if (!shared_) {
        return false;
    }

    for (int attempt = 0; attempt < 4; ++attempt) {
        const LONG sequenceBefore = InterlockedCompareExchange(&shared_->sequence, 0, 0);
        if (sequenceBefore == 0 || (sequenceBefore & 1) != 0) {
            return false; // ещё нет сообщений или writer сейчас обновляет память
        }
        if (shared_->magic != kMagic || shared_->version != kVersion) {
            return false;
        }
        const DWORD length = shared_->textLength;
        if (length > kMaxTextLength) {
            return false; // повреждённое/несовместимое сообщение игнорируем
        }

        wchar_t buffer[kMaxTextLength + 1] = {};
        std::memcpy(buffer, shared_->text, static_cast<std::size_t>(length) * sizeof(wchar_t));
        buffer[length] = L'\0';

        const LONG sequenceAfter = InterlockedCompareExchange(&shared_->sequence, 0, 0);
        if (sequenceAfter != sequenceBefore) {
            continue; // writer писал во время чтения — пробуем ещё раз
        }
        if (sequenceBefore == lastSequence_) {
            return false; // это сообщение уже обработано
        }

        lastSequence_ = sequenceBefore;
        status = SanitizeStatusText(buffer, length);
        return true;
    }
    return false;
}

bool PublishStatus(const std::wstring& text) {
    const std::wstring clean = SanitizeStatusText(text.c_str(), text.size());
    if (clean.size() > kMaxTextLength) {
        return false;
    }

    // Канал создаёт сам скринсейвер. Не создаём «мёртвое» отображение,
    // если он не запущен: отправитель должен получить понятную ошибку.
    HANDLE mapping = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, kMappingName);
    if (!mapping) {
        return false;
    }
    SharedStatus* shared = static_cast<SharedStatus*>(
        MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedStatus)));
    if (!shared) {
        CloseHandle(mapping);
        return false;
    }
    if (shared->magic != 0 && (shared->magic != kMagic || shared->version != kVersion)) {
        UnmapViewOfFile(shared);
        CloseHandle(mapping);
        return false;
    }

    FILETIME now = {};
    GetSystemTimeAsFileTime(&now);
    ULONGLONG updatedAt = (static_cast<ULONGLONG>(now.dwHighDateTime) << 32) |
                          static_cast<ULONGLONG>(now.dwLowDateTime);

    // Нечётное значение sequence означает начавшуюся запись.
    InterlockedIncrement(&shared->sequence);
    shared->magic = kMagic;
    shared->version = kVersion;
    shared->updatedAt = updatedAt;
    shared->textLength = static_cast<DWORD>(clean.size());
    if (!clean.empty()) {
        std::memcpy(shared->text, clean.c_str(),
                    clean.size() * sizeof(wchar_t));
    }
    shared->text[clean.size()] = L'\0';
    InterlockedIncrement(&shared->sequence); // чётное — запись завершена

    UnmapViewOfFile(shared);
    CloseHandle(mapping);
    return true;
}

} // namespace status_ipc
