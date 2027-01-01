# Code signing policy

**Free code signing provided by [SignPath.io](https://about.signpath.io), certificate by [SignPath Foundation](https://signpath.org).**

The project has applied for the SignPath Foundation open-source code-signing
program. Until the application is approved, release files are signed only with
the local development certificate described below; no current release claims a
SignPath Foundation signature.

## Release signing

- Official releases are built from a version tag in the project's GitHub
  repository by GitHub Actions on a clean Windows runner.
- Only the project's own `ParticleScreensaver.scr` and
  `ScreensaverStatus.exe` artifacts, built from the tagged source, are submitted
  to SignPath for signing. The ZIP archive and checksum file are assembled after
  the signed binaries are returned and are not signed PE files.
- Each signing request requires manual approval by an Approver. The release is
  published only after Authenticode verification of both PE files, matching
  `ProductName = Particle Screensaver` and the version from `VERSION` in both
  files, and fresh SHA-256 checksums.
- Local development builds may be signed with a self-signed certificate created
  by `scripts/setup-local-signing.ps1`. That certificate is for local testing
  only, is stored in the current user's certificate store, and is never used
  in the repository, GitHub Actions, or a public release.
- Private keys, SignPath API tokens, and signing secrets are never stored in
  the repository. SignPath credentials, when available, are kept in GitHub
  Secrets/Environment restricted to the release job.

## Team roles

| Role | Members | Responsibilities |
|---|---|---|
| Authors / Committers | JimorMarlow ([@JimorMarlow](https://github.com/JimorMarlow)), repository owner | Maintain the source, build scripts, tests and documentation; prepare releases |
| Reviewers | JimorMarlow ([@JimorMarlow](https://github.com/JimorMarlow)) | Review proposed changes and release changes; required pull-request review on protected `main` |
| Approvers | JimorMarlow ([@JimorMarlow](https://github.com/JimorMarlow)) | Approve each SignPath signing request after verifying source, tag, build and metadata |

The repository is maintained by a single owner at present. Any expansion of
the team must update this table and the GitHub access permissions. All team
members must use multi-factor authentication for GitHub and SignPath; release
signing is not bypassed or automated without the Approver's manual decision.
GitHub branch protection requires pull requests and successful CI checks;
the owner retains an administrative override for the single-maintainer
repository, which must be used only for reviewed changes.

## Privacy

The application does not transfer data to networked systems and does not
collect telemetry. The optional status channel is a named shared-memory object
local to the current Windows session and is readable/writable by other local
processes of the same session; do not put secrets in it. Settings are stored
only in the current user's registry (`HKCU\Software\ParticleScreensaver`), and
the application is installed under `%LOCALAPPDATA%\ParticleScreensaver`.
See [PRIVACY.md](../PRIVACY.md) for the full policy.

## System changes and removal

`scripts/publish-local.ps1` changes only the current user's profile: it copies
files to `%LOCALAPPDATA%\ParticleScreensaver` and selects the screen saver via
`HKCU\Control Panel\Desktop\SCRNSAVE.EXE`. It does not require elevation or
make machine-wide changes. The README describes installation, the exact
changes, and removal. Users can remove the files and settings at any time.

## Reporting

Security issues are handled under [SECURITY.md](../SECURITY.md). Vulnerabilities
and policy violations can be reported privately to the maintainer through
GitHub's private vulnerability reporting; do not include secrets in a public
issue.
