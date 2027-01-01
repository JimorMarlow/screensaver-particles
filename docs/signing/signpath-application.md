# SignPath Foundation application

Working answers for <https://signpath.org/apply> (embedded HubSpot form,
portal `145110231`, form `bf62807d-bb72-4e45-9bde-1f3a53ba2472`). The form
asks for the public project/contact information below and includes a
reCAPTCHA; do not bypass the CAPTCHA. Keep the form and this file in sync.

**Status: submitted on 02.01.2027** by the owner through the embedded
SignPath Apply form (reCAPTCHA completed manually). The form showed:

> Form submitted
>
> Thank you, we'll be in touch soon.

Awaiting the SignPath Foundation decision; no approval or SignPath signature
exists yet.

## Form answers

| Form field | Answer |
|---|---|
| Project Name | `Particle Screensaver` |
| Repository URL | `https://github.com/JimorMarlow/screensaver-particles` |
| Homepage URL | `https://github.com/JimorMarlow/screensaver-particles` |
| Download URL | `https://github.com/JimorMarlow/screensaver-particles/releases/latest` |
| Privacy Policy URL | `https://github.com/JimorMarlow/screensaver-particles/blob/main/PRIVACY.md` |
| Wikipedia URL | leave empty |
| Tagline | `An open-source Windows screen saver that assembles glowing particles into the time, date, or status text.` |
| Category | `Graphics` |
| Maintainer Type | `Individual maintainer(s)` |
| Build System | `GitHub Actions` |
| Primary Discovery Channel | `AI / LLM tools` |
| Exact source (optional) | `AI assistant / DeepSeek Harness session` |
| First Name | `Jimor` |
| Last Name | `Marlow` |
| Email | `jimor@inbox.ru` |
| Company Name | leave empty — independent maintainer |

### Description

Particle Screensaver is an open-source DirectX 12 screen saver for Windows
10/11 x64. A pool of 1,600 particles flies in from the screen edges, forms a
calm full-screen cloud, assembles the system time and date (or an optional
status string) in DirectWrite glyph shapes, then disperses and starts a new
cycle. Five slowly bending, translucent ribbons provide a subdued animated
background. The app supports native Windows preview, multi-monitor
full-screen mode, a small settings dialog with RU/EN/ZH localization and live
ribbon/glow controls, and a local shared-memory status helper. It is a
single-maintainer project by JimorMarlow, built from source by GitHub Actions.

### Reputation

Particle Screensaver is a new, actively maintained public repository. The
source, build scripts and documentation have been public since its first
stable release, v1.0 (30.12.2026); the current public release is v1.6.0
(02.01.2027). The repository was created on 12.12.2026 and currently has no
stars, forks or press coverage; as of 02.01.2027 GitHub reports 4 asset
downloads for v1.6.0 and 8 for v1.0. It is still a small, new project. It is
maintained by [JimorMarlow](https://github.com/JimorMarlow), has public
releases with downloadable archives and SHA-256 checksums, and an active
commit history with tests and verification reports
(`docs/stage6-verification.md` through `docs/stage10-verification.md`).
The project is applying to establish a verifiable public signing history; we
do not claim existing SignPath signatures.

### Owner-confirmed values

- First/Last name: **Jimor Marlow** — confirmed by the owner on 02.01.2027.
- Email: **jimor@inbox.ru** — confirmed by the owner on 02.01.2027.
- Discovery channel: **AI / LLM tools**; optional source: **AI assistant /
  DeepSeek Harness session**.
- GitHub 2FA: **enabled** — explicitly confirmed by the owner on 02.01.2027
  (GitHub API does not expose a two-factor flag for the authenticated user).
- SignPath 2FA and manual Approver: **JimorMarlow**, to be enabled after
  SignPath approves the subscription; all release signing requests require
  manual approval.

## Eligibility and privacy notes

- License: Apache-2.0, OSI-approved; all repository code, build scripts,
  screenshots and documentation are covered (see `LICENSE` and `NOTICE`).
- No proprietary components or bundled third-party libraries; Windows system
  libraries/fonts are only used at runtime and are listed in `NOTICE`.
- No malware, no network access, no telemetry, no data transfer to other
  systems. Status text is local shared memory in the current Windows session.
- Install/uninstall instructions and exact HKCU/LocalAppData changes are in
  the README. `scripts/publish-local.ps1` requires no elevation.
- Reproducible build entry point: `scripts/build.ps1` (VERSION is the single
  source of truth); GitHub Actions workflow: `.github/workflows/build.yml`.
- Signing workflow, artifact configuration and secret handling will follow
  `docs/code-signing-policy.md`; SignPath approval and manual release
  approval are required before any signed release is published.

## Submission log

- 02.01.2027: application package and policies prepared; owner-specific
  contact fields confirmed (Jimor Marlow, `jimor@inbox.ru`, AI / LLM tools).
- 02.01.2027: the owner submitted the embedded SignPath Apply form and
  completed reCAPTCHA. Confirmation shown: "Form submitted — Thank you,
  we'll be in touch soon." Awaiting a decision. No approval or SignPath
  signature exists yet.
