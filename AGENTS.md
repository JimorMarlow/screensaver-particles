# AGENTS.md

Instructions for AI agents and developers working in `screensaver-particles`.

**Keep this file in English and keep it concise.** English saves space and
tokens; trim or merge rules here rather than translating them back to Russian.

## Versioning

- `VERSION` in the repo root is the single source of truth: bare
  `MAJOR.MINOR.PATCH` (SemVer 2.0.0), no `v`, e.g. `1.2.0`. It records the
  current `main` state, not only the last published release.
- Before each commit that changes code, resources, or user-facing behavior,
  bump the version by the highest change type in that commit:
  - **MAJOR**: incompatible contract change (CLI, status protocol, settings
    format, or established behavior). `1.4.2 -> 2.0.0`.
  - **MINOR**: new backward-compatible feature or noticeable new behavior,
    e.g. the Stage 7 particle phases: `1.0.0 -> 1.1.0`.
  - **PATCH**: fix, optimization, refactor, or build change with no user
    contract change. `1.1.0 -> 1.1.1`.
  - Reset lower components on bump. Never skip versions or reuse one version
    for two code-changing commits.
- Docs/README/tests-only commits do not bump `VERSION`; still prefix them with
  the current version.
- After changing `VERSION`, update the `Version` badge in
  [README.md](README.md):
  `[![Version](https://img.shields.io/badge/Version-X.Y.Z-2f81f7)](VERSION)`.
  `scripts/build.ps1` checks that the badge matches `VERSION` and generates
  the version resource for both executables from `VERSION`.
- **Start every commit subject with the version:** `vX.Y.Z: short summary`.
  `X.Y.Z` is the bumped (or current, for docs-only) `VERSION`. Do not put
  `feat:`/`fix:` before it; optional type prefixes may follow the colon.
  Example: `v1.2.0: feat: add settings`.
- Release tags use the same `vX.Y.Z` (historical `v1.0` = 1.0.0). This rule
  applies to new commits; do not rewrite history before `v1.1.0`.

## Build and verification

- Release:
  `powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -Configuration Release`.
- Local install:
  `powershell -ExecutionPolicy Bypass -File scripts\publish-local.ps1`.
  It copies `.scr` to `%LOCALAPPDATA%\ParticleScreensaver` and sets HKCU.
  Do not preview a Low-integrity `.scr` directly from `build\*`.
- Check embedded version:
  `(Get-Item build\Release\ParticleScreensaver.scr).VersionInfo`.
- Before committing, run `git diff --check` and keep `.signing/`, `build/`,
  and temporary files out of the index.

## Docs

- Plan and agreed decisions: `docs/tasks/task-screensaver-particles-win11.md`.
- Verification: `docs/stage6-verification.md` (v1.0),
  `docs/stage7-verification.md` (Stage 7), `docs/stage8-verification.md`
  (Stage 8), `docs/stage9-verification.md` (Stage 9),
  `docs/stage10-verification.md` (Stage 10), `docs/stage11-verification.md`
  (Stage 11 preparation; SignPath approval pending).
- Status protocol: `docs/status-api.md`.
- Future dsh status plugin contract: `docs/tasks/task-dsh-status-plugin.md`.
