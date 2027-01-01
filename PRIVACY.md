# Privacy policy

Particle Screensaver is a local Windows screen saver. It does **not** connect to
the network, send analytics or telemetry, create user accounts, or transfer
personal data to other systems.

## What is stored locally

- The screen saver stores its settings in the current user's registry under
  `HKCU\Software\ParticleScreensaver` (`SettingsVersion`, `RibbonsEnabled`,
  `GlowFalloff`). These values never leave the computer.
- The local installer copies program files to
  `%LOCALAPPDATA%\ParticleScreensaver` and selects the screen saver in
  `HKCU\Control Panel\Desktop\SCRNSAVE.EXE`. `scripts/publish-local.ps1` makes
  no machine-wide changes and does not require elevation.
- The optional `ScreensaverStatus.exe` helper passes the status string to the
  running screen saver through the named shared-memory object
  `Local\ParticleScreensaver.Status.v1`. This channel exists only in the
  current Windows session and is readable/writable by other local processes of
  that session. The string is kept in memory and is not sent off the machine.

## What is not collected

- No network sockets, HTTP requests, cloud services or third-party SDKs.
- No telemetry, crash reporting, advertising identifiers or usage history.
- No keystrokes, clipboard contents, files, windows or screen contents are
  recorded or transmitted. The screen saver draws local pixels only.
- DirectWrite uses the fonts installed with Windows; font files are not
  uploaded or copied into the application.

## Status text and secrets

Status text is supplied by the user or another local program. Do not put
passwords, API keys, tokens or other secrets into the status channel: any
local process in the same Windows session can read it.

## Data sharing

The project does not sell, share or transfer data. The source code can be
audited in the public repository; the only persistent changes made by the
installer are the local files and HKCU values listed above.

## Contact

Privacy questions can be raised in the public GitHub issue tracker:
<https://github.com/JimorMarlow/screensaver-particles/issues>. Do not include
private or sensitive information in a public issue.
