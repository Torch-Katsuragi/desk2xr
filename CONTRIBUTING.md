# Contributing to Desk2XR

Thank you for your interest in Desk2XR! We keep contribution steps lightweight and low-friction.

---

## Low-Friction Contribution Policy

- **No DCO or real-name sign-off required**: GitHub `noreply` emails (`@users.noreply.github.com`) and pseudonymous handles are welcome and encouraged for privacy.
- **No mandatory pre-approval Issue**: For small bug fixes, UX polish, documentation, or localization improvements, feel free to open a Pull Request directly without filing an Issue first. For major architectural changes, opening an Issue briefly beforehand helps avoid wasted effort.
- **Any language & AI translation welcome**: Issues and PR descriptions written in English, Japanese, or via AI translation are all completely fine.

## Verification & Tooling

- Automated or AI-assisted PRs are welcome as long as they are tested and kept focused; see [`AGENTS.md`](AGENTS.md) for architecture invariants, repository layout, and build/test commands.
- Please make sure your changes compile and pass empirical checks before opening a PR (unverified or non-compiling automated spam will be closed):
  - Windows Host builds cleanly via `.\host-windows\build.bat` and `.\host-windows\build\desk2xr-host.exe --self-test` exits `0` *(when touching `host-windows/`)*
  - Android XR client builds cleanly via `.\android-xr\gradlew.bat -p android-xr assembleDebug` (or `./android-xr/gradlew -p android-xr assembleDebug` on macOS/Linux) *(when touching `android-xr/`)*
  - `pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Test-PrivacyCheck.ps1` passes with zero machine-specific or personal identifiers

## Review, Re-Implementation & Contributor Credit

- Maintainers prioritize architectural simplicity, minimal UI surface, low latency, and strict **Android XR Home Space** coexistence (never locking users into an isolated Full Space environment).
- Submitted PRs may be merged as-is, adopted partially, refactored, or cleanly re-implemented to fit the codebase. **Whenever your PR's fix, feature, or idea is adopted — even if re-implemented — we will credit your GitHub handle in the release notes, `README.md` Special Thanks, and `special-thanks/`** (unless you ask not to be listed).

## License

Outwardly, Desk2XR is distributed under the `GPL-3.0-or-later` license (see [`LICENSE`](LICENSE)).

To preserve the project's ability to transition its license in the future (including a repository-wide move to `Apache-2.0` at the maintainers' discretion), **all submitted contributions are dual-licensed under both `GPL-3.0-or-later` and `Apache-2.0`** (explicitly superseding the GitHub Terms of Service Section D.6 inbound=outbound default, and consenting to future `Apache-2.0` relicensing and redistribution by the maintainers).

In addition, contributions must **not** include third-party copyleft-only code (`GPL-only`, `AGPL`, or `LGPL` copies or translated ports). Submitted code must be original work or cleanly compatible with permissive licenses (`Apache-2.0`, `MIT`, `BSD`, or official OS/SDK documentation).
