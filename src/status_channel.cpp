// ============================================================================
// StatusChannel — Memory Mapped File + seqlock (Этап 5).
// ============================================================================

#include "status_channel.h"

#include <algorithm>
#include <cstring>
#include <string>

namespace status_ipc {

std::wstring SanitizeStatusText(const wchar_t* text, std::size_t length) {
    std::wstring result;
    if (!text || length == 0) {
        return result;
    }

    const std::size_t limit = (std::min)(length, static_cast<std::size_t>(kMaxTextLength));
    result.reserve(limit);
    for (std::size_t i = 0; i < limit; ++i) {
        wchar_t ch = text[i];
        if (ch == L'\0') {
            break;
        }
        if (ch < 0x20 || ch == 0x7F || ch == 0x2028 || ch == 0x2029) {
            ch = L' ';
        }
        if (ch == L' ' && (result.empty() || result.back() == L' ')) {
            continue; // обрезаем ведущие пробелы и схлопываем повторные
        }
        result.push_back(ch);
    }
    while (!result.empty() && result.back() == L' ') {
        result.pop_back();
    }
    // Не оставляем половину суррогатной пары при обрезке по лимиту.
    if (result.size() == kMaxTextLength && !result.empty()) {
        const wchar_t last = result.back();
        if (last >= 0xD800 && last <= 0xDBFF) {
            result.pop_back();
        }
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
