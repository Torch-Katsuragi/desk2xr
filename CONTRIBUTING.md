# Contributing to Desk2XR / コントリビュートガイド

Thank you for your interest in Desk2XR. Please read these guidelines before opening a Pull Request.

Desk2XR へのコントリビュートに関心をお寄せいただきありがとうございます。Pull Request を作成する前に以下の方針をご確認ください。

---

## 日本語 (Japanese)

### AI コーディングエージェントによる PR について

- Desk2XR 自身も AI コーディングエージェントを積極的に活用して開発されており、AI が作成・支援した PR も歓迎します。
- ただし、ある程度性能の高いモデルを用いて設計・実装され、以下の検証を通過した有益な変更に限ります（無検証の AI 生成スパムや、動作しないコードの大量投稿はクローズします）。
  - Windows Host のビルドおよび `desk2xr-host.exe --self-test` が通過すること
  - Android XR アプリのビルドが通過すること
  - `scripts/Test-PrivacyCheck.ps1 -IncludeHistory` が通過すること（個人情報・端末情報・ローカルパスの混入禁止）

### PR のレビュー・採用方針

- メンテナは「シンプルさ」「UI の最小限維持」「低遅延」「Android XR Home Space 専用（Full Space へのロックイン禁止）」を最優先にしています。
- いただいた PR は、そのままの形ではマージせず、アイデアや一部のみを採用したり、コードベースに合わせて大幅に改変・再実装したうえで取り込む場合があります。あらかじめご了承ください。

---

## English

### AI-Assisted and AI-Authored Pull Requests

- Desk2XR itself is heavily developed with AI coding agents, and we welcome AI-assisted or AI-authored PRs.
- However, PRs must be produced with capable models, solve a real problem cleanly, and pass empirical verification before submission (unverified, low-effort, or hallucinated AI spam will be closed without merge):
  - Windows Host builds cleanly and `desk2xr-host.exe --self-test` exits `0`
  - Android XR app builds cleanly
  - `scripts/Test-PrivacyCheck.ps1 -IncludeHistory` passes with zero machine-specific or personal identifiers

### Review & Adoption Policy

- Maintainers prioritize architectural simplicity, minimal UI surface, low latency, and strict **Android XR Home Space** coexistence (never locking the user into Full Space).
- Submitted PRs are not guaranteed to be merged verbatim. Maintainers may adopt ideas partially, refactor or heavily modify the diff before merging, or re-implement the solution cleanly to match the repository's architecture.

### License

All contributions are licensed under the `GPL-3.0-or-later` license.
