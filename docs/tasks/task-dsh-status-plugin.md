# Unicode-статусы и контракт будущего dsh desktop-плагина

Дата: 01.01.2027. Проверено на установленном DeepSeek Harness
`0.3.0-rc.4` (`DSH_PROFILE=desktop`). Плагин в этом этапе не публикуется:
здесь зафиксированы результаты подбора строк, контракт Helper и точки
интеграции Harness.

## 1. Итоговые Unicode-форматы

Коды: 🐋 U+1F40B (суррогатная пара), ❓ U+2753, ✅ U+2705, ❌ U+274C,
⚠ U+26A0 + VS16 U+FE0F.

| Состояние | Основной формат | Короткий формат | Символ |
|---|---|---|---|
| вопрос | `🐋 DeepSeek: Question ❓` | `🐋: Question ❓` | `❓` |
| готово | `🐋 DeepSeek: Done ✅` | `🐋: Done ✅` | `✅` |
| ошибка | `🐋 DeepSeek: Error ❌` | `🐋: Error ❌` | `❌` |
| предупреждение | `🐋 DeepSeek: Warning ⚠️` | `🐋: Warning ⚠️` | `⚠️` |

Рекомендация: **основной — длинный формат**, короткий — для тесного
пространства, символ — только как аварийный минимум. `🐋 DeepSeek: …`
проверен как нейтральный вариант без слова состояния.

### Что реально отображается

- Все восемь основных/коротких строк и четыре символьных варианта
  отрисованы `TextRasterizer` в маске 1600×800 и проверены на реальном
  `/p` 1280×720 и 2560×1440; выбранные `done-long`/`done-short` также
  проверены в полноэкранном `/s` 2560×1440.
- `🐋` и символы состояния рисуются **монохромными контурами** через
  системный fallback DirectWrite (Segoe UI Emoji / Segoe UI Symbol).
  Маска частиц использует только альфа-канал.
- Вариант с `D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT` проверен и
  отклонён: цветные bitmap-глифы дают сплошные силуэты (✅ становится
  квадратом, ⚠ — треугольником), хуже читаются частицами. В рабочем коде
  остаётся `D2D1_DRAW_TEXT_OPTIONS_NONE`.
- VS16 у `⚠️` не меняет монохромную маску: `⚠` и `⚠️` дают одинаковые
  bbox/coverage (27985 пикселей, bbox 626,281..974,589).
- Автоподбор кегля и переносы помещают все восемь строк в область
  1280×720 и 2560×1440; обрезания глифов не обнаружено.
- `SanitizeStatusText` ограничивает строку **220 UTF-16 code units** и
  режет по границе графемы: сохраняются суррогатные пары, VS16,
  комбинирующие знаки, skin-tone modifiers, keycap/tag-последовательности,
  ZWJ-последовательности и пары regional-indicator (флаги). Непарные
  суррогаты заменяются на U+FFFD.

Артефакты: `build/stage10_masks_mono/contact.png` (все маски),
`build/screenshots/stage10/contact.png` (1280×720 `/p`),
`build/screenshots/stage10_hi/done-long.png` и `done-short.png`
(2560×1440 `/p`), `build/screenshots/stage10_s/` (2560×1440 `/s`).

## 2. Контракт Helper для Node.js

Установленный путь:
`%LOCALAPPDATA%\ParticleScreensaver\ScreensaverStatus.exe`. Плагин должен
позволять переопределить путь в конфигурации, но по умолчанию использовать
именно его.

```js
const { execFile } = require('node:child_process');
const path = require('node:path');

const helper = path.join(process.env.LOCALAPPDATA,
  'ParticleScreensaver', 'ScreensaverStatus.exe');

function publishStatus(text) {
  return new Promise((resolve) => {
    execFile(helper, [text], {
      windowsHide: true,
      timeout: 1500,
      encoding: 'utf8',
      maxBuffer: 64 * 1024,
    }, (error, stdout, stderr) => {
      const code = error && typeof error.code === 'number' ? error.code : (error ? -1 : 0);
      resolve({ code, stdout, stderr, timedOut: Boolean(error && error.killed) });
    });
  });
}
```

- Только `child_process.execFile` с массивом аргументов, **без shell**:
  Unicode-аргумент передаётся как UTF-16 через `CreateProcessW` и `wmain`.
  Не склеивать команду в строку и не использовать `cmd /c`.
- `windowsHide: true`, асинхронный вызов, `timeout` 1000–2000 мс; не
  блокировать UI и не ждать Helper дольше таймаута. Устаревшие вызовы
  можно объединять/дебаунсить, отправляя последнюю строку.
- Коды возврата:

| Код | Значение | Реакция плагина |
|---|---|---|
| `0` | строка записана (или `--help`) | успех |
| `1` | канал недоступен: заставка не запущена или запись не удалась | **игнорировать**, не ломать плагин |
| `2` | неверные аргументы/использование | ошибка конфигурации/кода, залогировать |
| таймаут | процесс не завершился | игнорировать/повторить позже, не блокировать |

Проверка через Node.js (`child_process.execFile`, Electron-as-Node):
`--help` → 0, без аргументов → 2, `--clear extra` → 2, Unicode-строка без
запущенной заставки → 1, с запущенным `/p` → 0 (`Status sent.`).
Время вызова 20–43 мс; таймаут не срабатывал. Скрипт:
`build/stage10_node_helper_test.js`, запуск с ожидаемым кодом 0/1.

Границы контракта:

- Канал локален для текущей сессии Windows: именованная разделяемая память
  `Local\ParticleScreensaver.Status.v1`. Сети, сокетов, телеметрии и передачи
  данных на другие машины нет.
- Любой процесс той же сессии может писать/читать строку; не отправлять
  секреты и персональные данные.
- Строка ограничена 220 UTF-16 code units; Helper нормализует пробелы и
  графемно-безопасно обрезает. Повторная отправка той же строки не
  сбрасывает таймеры анимации.
- Если заставка не запущена, `code=1` — штатная ситуация; плагин должен
  молча продолжать работу. После запуска заставки следующий статус
  отправится без перезапуска плагина.

## 3. События Harness для будущего плагина

В установленном `0.3.0-rc.4` нет сервиса или события с именем
`desktopProfiles` (поиск по установленным пакетам — 0 совпадений).
Desktop-профиль запускается через `runProfile({ profile: "desktop" })` в
`@deepseek-ai/dsh-desktop-host/lib/index.js` (строки 679–730); плагин
должен подписываться на Cordis-события Host в этом профиле, а не искать
несуществующий `desktopProfiles`. Точные контракты ниже получены через
`cordis_inspect` установленного runtime.

| Событие | Вид | Что даёт | Как использовать |
|---|---|---|---|
| `user-questions/request` | waterfall | `questions`, `agent`, `signal`; запрос пользователю | Показать Question; обязательно вызвать `next()` (или вернуть ответ), не подменять UI; очистить после завершения запроса |
| `session/event` | emit, post-commit | `SessionEvent`, включая `turn/end` с `reason.kind`: `completed`, `error`, `aborted`, `blocked`, `max-tokens`, `interrupted`, `forked` | Надёжный источник Done для `completed` и Error для `error`; `aborted`/`interrupted` — очистить, не показывать Done |
| `agent/status` | emit | `status: 'idle' \| 'running'` | Новый `running` — очистить/снять старый статус; переход `running → idle` — fallback Done, если нет `turn/end` |
| `agent/error` | emit | `agent`, `turn`, `step`, `error` | Error (финальная ошибка шага/хода) |
| `agent/request-error` | waterfall | `failure`, `retryPolicy`, `signal`; ошибка попытки запроса до retry/закрытия | Опциональный Warning, если будет retry; обязательно `next()`; не считать финальной ошибкой |
| `agent/turn-stopping` | serial | Ход вот-вот закроется; слушатель может вмешаться | Не использовать как основной сигнал статуса: может быть отменён/переписан другими слушателями |

Рекомендуемая логика состояний (на один активный/последний SessionId):

1. `agent/status` → `running`: очистить старый Done/Error/Question
   (или показать нейтральный статус, если он нужен).
2. `user-questions/request`: показать `🐋 DeepSeek: Question ❓`; после
   `next()`/ответа не оставлять Question навсегда — снять при следующем
   `running`/`turn/end`.
3. `session/event` `turn/end`:
   - `completed` → `🐋 DeepSeek: Done ✅`;
   - `error` → `🐋 DeepSeek: Error ❌`;
   - `aborted`/`interrupted`/`forked` → очистить (или Warning по желанию).
4. `agent/error` → `🐋 DeepSeek: Error ❌` (идемпотентно с `turn/end`).
5. `agent/request-error` → `🐋 DeepSeek: Warning ⚠️` только если политика
   действительно будет повторять запрос; при следующем успешном `turn/end`
   заменить на Done.
6. `agent/status` `idle` без `turn/end` — fallback Done, если последним
   событием не был Error/Question.

Ограничения: это контракт установленной версии `0.3.0-rc.4`; перед
публикацией плагина проверить сигнатуры на целевой версии DSH. Плагин
должен быть устойчив к отсутствию событий/заставки: ошибки Helper `code=1`
не являются ошибкой плагина. Сам плагин в этапе 10 не создаётся.
