# Contributing

Thanks for considering a contribution to Particle Screensaver.

1. Open a focused pull request against `main`. Describe what changed, how it
   was tested, and which Windows version/GPU was used for visual changes.
2. Keep `VERSION` as the single version source and freeze the version bump in
   the same commit only when changing code, resources or behavior. Docs/tests
   only may use the current version prefix without a bump (see [AGENTS.md](AGENTS.md)).
3. Run `git diff --check`, build Release and Debug with
   `powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -Configuration Release`
   (then `Debug`), and run the smoke tests in `tests/smoke.ps1` where a desktop
   session is available.
4. Never commit `.signing/`, `build/`, certificates, tokens or personal paths.
   Do not switch the project to another license without the owner's decision.
5. Changes to build scripts, release automation and signing configuration get
   the same review as runtime code because they affect the reproducible build.
6. By contributing, you agree that your contribution is licensed under the
   repository's Apache-2.0 license.

Releases are tagged `vX.Y.Z`; new signing requests require manual approval by
the Approver listed in [docs/code-signing-policy.md](docs/code-signing-policy.md).

Please follow the [Code of Conduct](CODE_OF_CONDUCT.md).
