---
name: release-and-privacy
description: >-
  Guides version bumps, surgical git staging, mandatory privacy/PII scanning,
  release packaging (Package-Release.ps1), 10-language README/store listing
  updates, and GitHub or Play Store releases for Desk2XR. Use this skill when
  preparing a release, tagging a version, updating public docs, or committing
  changes in a dirty working tree.
---

# Release Packaging & Privacy Checks

Checklist for keeping Desk2XR releases, multi-language docs, and commits clean and privacy-safe.

## 1. Version-Bearing Files (Update All 8 Together)

When bumping the Desk2XR version or Android `versionCode`, update all 8 files in lockstep:

1. `android-xr/app/build.gradle.kts` (`versionCode` and `versionName`)
2. `host-windows/src/updater_win.hpp`
3. `host-windows/res/desk2xr_host.rc`
4. `host-windows/installer/desk2xr-host.iss`
5. `scripts/Package-Release.ps1`
6. `host-linux/src/config.hpp`
7. `host-macos/src/Config.swift`
8. `host-macos/Info.plist`

## 2. Surgical Git Staging

When unrelated edits or untracked local analysis artifacts (such as `*.cpg.yaml`) exist in the working tree:

- Never run `git add .` or `git add -A`.
- Stage only explicit target paths with `git add -- <path1> <path2> ...`.
- Inspect `git diff --cached --name-only` before every commit.

## 3. Mandatory Privacy & Content Check

Run the privacy scanner before committing public docs, pushing tags, or publishing release assets:

```powershell
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Test-PrivacyCheck.ps1 -IncludeHistory
```

Verify:

- Zero local user paths, real LAN IPs (use `192.168.x.x`), ADB serials, tokens, or personal emails.
- Commits use a GitHub `noreply` email (`@users.noreply.github.com`).
- Public docs, release notes, and commit messages stay focused on Desk2XR without naming competing third-party products.

## 4. Packaging & Multi-Language Documentation Parity

- Package release artifacts into `dist/` with:
  ```powershell
  pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Package-Release.ps1
  ```
- Keep the 10 READMEs (`README.md` and `docs/readme/README.{ja,ko,zh-CN,zh-TW,de,fr,es,pt,ru}.md`) and 10 store listings (`docs/store/listing-{en-US,ja-JP,ko-KR,zh-CN,zh-TW,de-DE,fr-FR,es-ES,pt-BR,ru-RU}.txt`) aligned when shipping user-facing features.
- Prepend a new release entry to `docs/changelog/index.html` across all 35 supported languages using plain, user-facing wording without internal developer jargon or direct `.apk` download links.

## 5. Branching & Release Strategy (Modified Trunk-Based)

- **Main trunk development**: Avoid long-lived monolithic feature branches. Integrate work onto `main` as small, verified commits or short-lived pull requests, and target all external pull requests at `main`.
- **Experimental feature flags**: Gate in-progress major features behind default-OFF experimental flags (with zero-interference guards when disabled) so `main` always stays buildable, passes `--self-test`, and remains releasable.
- **Tag-based releases & on-demand patch branches**: Cut normal releases (`v0.x.y`) directly from verified commits on `main`. Do not maintain a permanent `stable` branch; only create an on-demand `release/v0.x` branch from an existing release tag when an urgent patch must be cherry-picked without shipping newer work on `main`.
