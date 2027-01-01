# Этап 11 — SignPath Foundation, лицензия и GitHub Actions

Состояние на 02.01.2027: подготовительная часть (11.1–11.6) выполнена;
заявка в SignPath Foundation отправлена; 11.7 ожидает решения Foundation.
Текущая версия в `main` — 1.6.1; последний публичный релиз — 1.6.0.

## 11.1–11.3 Лицензия, политики и документация

- Выбрана **Apache License 2.0** (выбор владельца); `LICENSE` содержит
  Copyright 2026-2027 JimorMarlow, `NOTICE` перечисляет системные
  компоненты Microsoft (Windows SDK, MSVC runtime, DirectX/Direct2D/
  DirectWrite/WIC, Segoe UI/Emoji/Symbol), которые не перелицензируются и
  не входят в репозиторий. Сторонних bundled-библиотек и проприетарных
  компонентов нет.
- `scripts/package-release.ps1` добавляет в архив `LICENSE`, `NOTICE`,
  `PRIVACY.md`, `SECURITY.md`, README, docs, SBOM и пересчитывает
  `SHA256SUMS.txt`; имя архива берётся из `VERSION`.
- Добавлены `docs/code-signing-policy.md` (термин **Code signing policy**,
  обязательная фраза **Free code signing provided by SignPath.io,
  certificate by SignPath Foundation**, таблица Authors/Committers/
  Reviewers/Approvers с JimorMarlow, ручное одобрение каждого релиза),
  `PRIVACY.md`, `SECURITY.md`, `CONTRIBUTING.md`, `CODE_OF_CONDUCT.md`.
- В README добавлены бейдж и раздел лицензии, ссылки на политики, раздел
  «Удаление» и перечень изменений системы: только `%LOCALAPPDATA%\
  ParticleScreensaver`, `HKCU\Control Panel\Desktop\SCRNSAVE.EXE` и
  `HKCU\Software\ParticleScreensaver`; `publish-local.ps1` не требует UAC.
- В release notes 1.6.0 и на странице GitHub Release добавлены ссылки на
  Code signing policy, Privacy policy, Security policy и LICENSE. Для
  текущего релиза прямо указано, что он подписан локальным самоподписанным
  сертификатом и ещё не имеет подписи SignPath Foundation.

## 11.4 Репозиторий и безопасность

- Владелец подтвердил 02.01.2027, что 2FA на GitHub включена.
- Ветка `main` защищена: требуется pull request, 1 approving review,
  успешная проверка `build` (strict), разрешение обсуждений, запрещены
  force-push и удаление ветки. `enforce_admins = false` — единственный
  владелец может использовать административный override для изменений,
  прошедших ревью; это описано в Code signing policy.
- Ruleset `protect release tags` (id `31058583`, active, target `tag`,
  условие `refs/tags/v*`, bypass actors: none) запрещает удаление и
  non-fast-forward перемещение релизных тегов.
- GitHub Actions: default workflow permissions — read, approving PR reviews
  запрещено; разрешены pinned GitHub-owned actions и
  `signpath/github-action-submit-signing-request@*`; включено
  `sha_pinning_required`. В build workflow верхнеуровневые и job-права —
  `contents: read`; секреты туда не передаются.
- Включено private vulnerability reporting (ссылка в `SECURITY.md`).
- Сканирование всех текстовых файлов репозитория на `PRIVATE KEY`, GitHub/
  AWS tokens, `S:\Projects` и `C:\Users\jimor`: совпадений нет. `.signing/`
  и `build/` остаются в `.gitignore`; CI не использует локальный сертификат.

## 11.5 CI и воспроизводимость

- `.github/workflows/build.yml` (`windows-latest`): pinned `actions/checkout`
  (`3d3c42...`, v7.0.1) и `actions/upload-artifact` (`cf430e...`, v7.0.2),
  сборка Release и Debug через `scripts/build.ps1`, проверка VersionInfo,
  smoke-тест, упаковка unsigned-артефактов и SBOM, загрузка artifact
  `unsigned-release`.
- Run **53204204960** завершился `success`; все шаги успешны, включая
  `Build Release`, `Build Debug`, `Version metadata and required files`,
  `Smoke tests (helper, preview, full-screen exit)`, `Package unsigned
  release artifact and SBOM`, `Upload unsigned release artifacts`.
  URL: <https://github.com/JimorMarlow/screensaver-particles/actions/runs/53204204960>.
- Локально Release и Debug собраны из `VERSION=1.6.1`; у обоих PE
  `ProductName=Particle Screensaver`, `ProductVersion=1.6.1`,
  `FileVersion=1.6.1.0`, корректные `OriginalFilename`/`FileDescription`.
  `scripts/build.ps1` теперь автоматически проверяет VersionInfo после сборки
  для `ScreensaverParticles.exe`, `ParticleScreensaver.scr` и
  `ScreensaverStatus.exe`.
- `tests/smoke.ps1` проверяет VersionInfo, коды Helper 0/1/2, Unicode-аргумент,
  реальный `/p` (создаёт канал статуса и остаётся жив), реальный `/s`
  (выходит по WM_KEYDOWN с кодом 0). Локально тест прошёл на установленной
  Medium-IL копии; в CI — на чистом runner'е.
- `scripts/package-release.ps1` и `scripts/generate-sbom.ps1`: архив
  `ParticleScreensaver-v<version>.zip`, отдельные PE, `sbom.cdx.json`
  (CycloneDX 1.4) и `SHA256SUMS.txt`. Локально проверено: zip содержит 28
  записей, включая LICENSE/NOTICE/политики/SBOM; SBOM валидный JSON.

## 11.6 Заявка SignPath Foundation

- `docs/signing/signpath-application.md` содержит ответы формы и
  подтверждённые владельцем контакты: Jimor Marlow, `jimor@inbox.ru`,
  AI / LLM tools, Individual maintainer(s), GitHub Actions, Graphics.
- Политики и download page опубликованы; v1.0 остаётся историческим
  локально подписанным релизом; сборка из чистого runner'а подтверждена CI.
- Заявка отправлена владельцем 02.01.2027 через встроенную форму
  `signpath.org/apply` с ручным прохождением reCAPTCHA. Форма показала
  «Form submitted — Thank you, we'll be in touch soon.». Решение Foundation
  пока не получено; SignPath signature ещё не существует.

## 11.7 Ожидает одобрения Foundation

Подготовлены, но не активированы: `docs/signing/signpath-setup.md`,
`docs/signing/signpath-release-workflow.yml`, `scripts/verify-signed-release.ps1`.
После одобрения: SignPath GitHub App, проект/подпроект, policy
`release-signing` с ручным Approver, artifact configuration только для двух
PE, секреты/переменные в GitHub Environment, активация release workflow,
подписанный релиз, проверка на чистой Windows 11. До одобрения не
используются секреты SignPath, не утверждается наличие подписи Foundation и
локальная dev-подпись остаётся только инструментом разработки.

## Публичный релиз 1.6.0

Опубликован 02.01.2027: tag `v1.6.0` (release docs commit `8388b21`),
release id `506917515`, latest=true. Активы и SHA-256:

| Asset | SHA-256 |
|---|---|
| `ParticleScreensaver-v1.6.0.zip` | `2dca09bf893fa3f5213500bf2d86b0e7fb5909b1c3c4864c199a03a256afdf68` |
| `ParticleScreensaver.scr` | `b68cba26657b003163ca9e532ae739e04d3d9fd1f824c9baad69297940f24fc1` |
| `ScreensaverStatus.exe` | `aa00aee2a858e56f6537f346c3867f44dd902b78f742e11d35c5a7cfc82a70e1` |
| `SHA256SUMS.txt` | `dda46480c63d66e8601f4b173cafb9ee7613157dd7bb097f14f6ca3195475a19` |

Все четыре digest совпали с GitHub API после загрузки. 1.6.0 — локально
подписанный исторический релиз; LICENSE/политики/SBOM включены в скрипт
упаковки и предназначены для следующего релиза.
