#pragma once

// ============================================================================
// StatusChannel — IPC-канал статуса от dsh к скринсейверу (Этап 5).
//
// Транспорт: именованная разделяемая память Windows (Memory Mapped File)
//   Local\ParticleScreensaver.Status.v1
// в пределах текущей сессии/учётной записи. Сообщение — строка UTF-16,
// до 220 символов. Пустая строка очищает внешний статус.
//
// Согласование доступа: writer увеличивает sequence (нечётное -> запись ->
// чётное), reader читает sequence до и после копирования строки и принимает
// данные только при совпадении чётных значений (seqlock). Это исключает
// чтение «половины» обновлённой строки без блокировок и без риска зависнуть
// из-за упавшего отправителя.
//
// Для dsh удобнее использовать готовую утилиту ScreensaverStatus.exe (она
// вызывает PublishStatus из этого модуля), но протокол можно реализовать
// и напрямую в плагине.
// ============================================================================

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <cstdint>
#include <cstddef>
#include <string>

namespace status_ipc {

constexpr wchar_t kMappingName[] = L"Local\\ParticleScreensaver.Status.v1";
constexpr DWORD kMagic = 0x50534331u; // 'PSC1'
constexpr DWORD kVersion = 1;
constexpr UINT kMaxTextLength = 220;  // UTF-16 code units, без завершающего NUL

struct SharedStatus {
    volatile LONG sequence;  // seqlock: чётное = стабильно, нечётное = идёт запись
    DWORD magic;
    DWORD version;
    DWORD textLength;        // количество wchar_t, не включая NUL
    DWORD reserved;
    ULONGLONG updatedAt;     // FILETIME последнего обновления (UTC)
    wchar_t text[kMaxTextLength + 1];
};

// Нормализует входящую строку: обрезает края, заменяет управляющие символы
// и переводы строк пробелами, ограничивает длину kMaxTextLength.
std::wstring SanitizeStatusText(const wchar_t* text, std::size_t length);

// Серверная часть (экземпляр в процессе скринсейвера). Создаёт/открывает
// отображение. Ошибку инициализации можно игнорировать: скринсейвер должен
// работать и без IPC. Poll возвращает true только при новом стабильном
// сообщении; status может быть пустой строкой (команда очистки).
class StatusChannel {
public:
    StatusChannel() = default;
    ~StatusChannel();

    StatusChannel(const StatusChannel&) = delete;
    StatusChannel& operator=(const StatusChannel&) = delete;

    bool Initialize();
    void Shutdown();
    bool Poll(std::wstring& status);

    const std::wstring& LastError() const { return lastError_; }

private:
    HANDLE mapping_ = nullptr;
    SharedStatus* shared_ = nullptr;
    LONG lastSequence_ = 0;
    std::wstring lastError_;
};

// Клиентская часть: записывает статус в уже созданное скринсейвером
// отображение. Возвращает false, если канал не создан (скринсейвер не
// запущен) или запись не удалась.
bool PublishStatus(const std::wstring& text);

} // namespace status_ipc
