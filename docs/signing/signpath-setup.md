# SignPath setup after approval

This is the post-approval checklist for the SignPath Foundation setup. Nothing
in this file is active until the foundation approves the project and the
GitHub environment/secrets exist.

## 1. GitHub App and SignPath project

1. Install the SignPath GitHub App on `JimorMarlow/screensaver-particles`.
2. In SignPath create organization/project **Particle Screensaver** (suggested
   slug `particle-screensaver`) and subproject `windows`.
3. Enable 2FA for the SignPath account and keep the owner's role minimal.
4. Create signing policy **release-signing** with **manual approval required**
   for every request. The Approver is **JimorMarlow**; no bypass routine is
   permitted.
5. Create artifact configuration **particle-screensaver-binaries** (suggested
   slug `particle-screensaver-binaries`):
   - allowed files: `ParticleScreensaver.scr`, `ScreensaverStatus.exe` only;
   - both are PE files; no ZIP is submitted to SignPath;
   - metadata restrictions: `ProductName = Particle Screensaver`,
     `ProductVersion = <version passed as artifact parameter>`, and matching
     `FileVersion = <version>.0`; `OriginalFilename` must be the two names
     above;
   - no arbitrary paths or extra files allowed.

Suggested artifact parameter `version` is passed by CI from `VERSION`, for
example `1.6.1`.

## 2. GitHub environment, variables and secrets

Create a protected environment named **signing** (or `release-signing`) with
`JimorMarlow` as required reviewer. Add only there:

| Name | Kind | Value |
|---|---|---|
| `SIGNPATH_API_TOKEN` | secret | SignPath REST API token |
| `SIGNPATH_ORGANIZATION_ID` | secret or variable | SignPath organization id |
| `SIGNPATH_PROJECT_SLUG` | variable | `particle-screensaver` (if this slug is used) |
| `SIGNPATH_SIGNING_POLICY_SLUG` | variable | `release-signing` |
| `SIGNPATH_ARTIFACT_CONFIGURATION_SLUG` | variable | `particle-screensaver-binaries` |

Never commit tokens or private certificates. The normal build workflow never
receives these secrets. The release workflow has `contents: write` only in the
`sign-and-release` job and `contents: read` in the build job.

## 3. Activate the release workflow

After approval and after filling the values above:

1. Copy [signpath-release-workflow.yml](signpath-release-workflow.yml) to
   `.github/workflows/release.yml`.
2. Confirm the pinned actions in the template are still the approved versions:
   `actions/checkout@3d3c42...`, `actions/upload-artifact@cf430e...`,
   `signpath/github-action-submit-signing-request@f6fab6...`.
3. Push a signed release tag `vX.Y.Z`. The build job builds Release and Debug,
   runs smoke tests and uploads only the two unsigned PE files. The signing job
   waits for manual SignPath approval, downloads signed files, verifies
   `AuthenticodeStatus=Valid` and signer `SignPath Foundation`, compares
   metadata, rebuilds the ZIP/SHA256SUMS/SBOM, and creates the GitHub release.
4. Check the release page again after the flow: it must link to the Code
   signing policy and Privacy policy. Never publish a signed release with a
   failed verification step.
5. On a clean Windows 11 machine verify both Authenticode chains, SmartScreen
   behavior, every SHA-256 checksum and the ZIP contents. Keep v1.6.0 as the
   historical locally-signed release.

If the application is rejected, publish an unsigned release without claims of
a SignPath signature and continue improving public project history.
