# Этап 10 — Unicode-статусы для будущего dsh desktop-плагина

Дата проверки: 01.01.2027, версия 1.6.0.

## Реализация

- `TextRasterizer` явно получает системный fallback DirectWrite
  (`IDWriteFactory2::GetSystemFontFallback`) и назначает его статусным
  layout'ам (`IDWriteTextLayout2::SetFontFallback`). Это покрывает
  суррогатную пару `🐋` U+1F40B и символы `❓ ✅ ❌ ⚠️`; автоподбор кегля и
  переносы остаются прежними.
- Выбран **монохромный контурный** вариант: маска частиц использует только
  альфа-канал. `D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT` проверен и
  отклонён — цветные bitmap-глифы дают сплошные силуэты (✅ → квадрат,
  ⚠ → треугольник), менее читаемые частицами.
- `SanitizeStatusText` переписан на графемно-безопасную обрезку:
  - лимит 220 UTF-16 code units;
  - сохраняются суррогатные пары, VS16, комбинирующие знаки, skin-tone
    modifiers, keycap/tag-последовательности, ZWJ-последовательности и пары
    regional-indicator (флаги);
  - непарные суррогаты заменяются на U+FFFD;
  - пробелы/управляющие символы нормализуются как раньше.
- Helper `ScreensaverStatus.exe` и общая память уже передают UTF-16;
  проверен вызов из Node.js через `child_process.execFile` с Unicode-аргументом.
- Контракт Helper, события Harness и рекомендации по состояниям:
  [docs/tasks/task-dsh-status-plugin.md](tasks/task-dsh-status-plugin.md).

## Автоматические проверки

`build/stage10_status_test.cpp`: **PASS, failures=0**. Проверены:
нормализация пробелов; сохранение `🐋` и эмодзи; суррогатная пара ровно на
границе 220; пара, пересекающая границу, отбрасывается целиком; `⚠️` на
границе сохраняется/отбрасывается вместе с VS16; ZWJ-семья и флаг
regional-indicator не разрываются; непарный суррогат не попадает в результат.

`build/stage10_raster_test.cpp` отрисовал 17 кандидатов в маске 1600×800.
Все покрыты ненулевой альфа-маской, bbox внутри холста; `⚠` и `⚠️` дали
одинаковые bbox/coverage (27985, 626,281..974,589). Контактный лист:
`build/stage10_masks_mono/contact.png`.

Node.js (`build/stage10_node_helper_test.js`, Electron-as-Node):

```text
--help code=0 elapsed=24ms
no-args code=2
--clear extra code=2
unicode code=1 (no screensaver) elapsed=20ms
unicode code=0 (with /p preview) elapsed=21ms stdout="Status sent."
RESULT: PASS failures=0
```

`build/stage10_node_running_test.ps1`: запускает реальный `/p`, вызывает
Helper через `child_process.execFile` с `🐋 DeepSeek: Done ✅` — код 0,
вывод `Status sent.`; плагин не блокируется, таймаут 2000 мс не срабатывает.

## Визуальный эксперимент

- `build/screenshots/stage10/contact.png` — 1280×720 `/p`, восемь
  основных/коротких строк (`question/done/error/warning` × long/short).
- `build/screenshots/stage10_hi/done-long.png`, `done-short.png` — 2560×1440
  `/p`.
- `build/screenshots/stage10_s/done-long.png`, `done-short.png` — 2560×1440
  полноэкранный `/s`.
- Для документации сохранены `docs/screenshots/status-unicode.png` и
  `status-unicode-short.png` (2560×1440 `/p`, `done-long`/`done-short`).
- Все восемь строк читаемы, `🐋` и символы состояния не обрезаны,
  переносы/центрирование корректны. Выбран основной длинный формат и
  короткий формат; символьные варианты оставлены как аварийный минимум.
  `🐋 DeepSeek: …` проверен как нейтральный вариант.

## Решения

- Основной: `🐋 DeepSeek: Question ❓` / `Done ✅` / `Error ❌` / `Warning ⚠️`.
- Короткий: `🐋: Question ❓` / `Done ✅` / `Error ❌` / `Warning ⚠️`.
- Символы: `❓`, `✅`, `❌`, `⚠️` — только для очень узкого места.
- Color-emoji временно не используем; монохромные контуры Segoe UI Emoji
  читаются частицами лучше.
- В установленном DSH `0.3.0-rc.4` нет `desktopProfiles` API; Desktop-профиль
  запускается через `runProfile({profile:"desktop"})` в
  `@deepseek-ai/dsh-desktop-host/lib/index.js`. Для плагина зафиксированы
  реальные Host-события: `user-questions/request`, `session/event`
  (`turn/end`), `agent/status`, `agent/error`, `agent/request-error`.

## Регрессии

- Release/Debug MSVC x64 собираются; ProductVersion 1.6.0 /
  FileVersion 1.6.0.0; `.scr` и helper подписаны локальным сертификатом.
- `build/stage8_test.cpp` и `build/stage7_fsm_test.cpp`: **PASS**.
- Полноэкранный тест на двух мониторах: два окна, выход по вводу <50 мс.
