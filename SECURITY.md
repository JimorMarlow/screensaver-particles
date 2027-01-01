# Security policy

## Reporting a vulnerability

Please report suspected vulnerabilities **privately**, without publishing
exploit details, secrets, personal data or crash dumps that may contain them.

Use GitHub's private vulnerability reporting for this repository:

<https://github.com/JimorMarlow/screensaver-particles/security/advisories/new>

If that form is unavailable, open a minimal public issue asking the maintainer
to arrange a private channel; do not include vulnerability details there.
The maintainer is [@JimorMarlow](https://github.com/JimorMarlow).

Please include: affected version/commit, Windows version, a short reproduction
description, and the expected impact. Allow the maintainer a reasonable
coordinated-disclosure period before public discussion. Reports about the
status channel, installer, update/signing process, or the GitHub repository
are in scope.

## Supported versions

Security fixes are made on the current `main` branch and included in the next
release. Users are encouraged to use the latest tagged release.

## Secrets

Never send API keys, tokens, signing certificates or passwords in a status
string, issue, pull request, screenshot or log. The status channel is local
shared memory readable by other processes in the same Windows session.
