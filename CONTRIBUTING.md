# Contributing to Desk2XR / コントリビュートガイド

Thank you for your interest in Desk2XR! We keep contribution steps lightweight and low-friction.

Desk2XR へのコントリビュートに関心をお寄せいただきありがとうございます。どなたでも気軽に PR を送れるよう、事前手続きを最小限にしています。

---

## English

### Low-Friction Contribution Policy

- **No DCO or real-name sign-off required**: GitHub `noreply` emails (`@users.noreply.github.com`) and pseudonymous handles are welcome and encouraged for privacy.
- **No mandatory pre-approval Issue**: For small bug fixes, UX polish, documentation, or localization improvements, feel free to open a Pull Request directly without filing an Issue first. For major architectural changes, opening an Issue briefly beforehand helps avoid wasted effort.
- **Any language & AI translation welcome**: Issues and PR descriptions written in English, Japanese, or via AI translation are all completely fine.

### Verification & Tooling

- Automated or AI-assisted PRs are welcome as long as they are tested and kept focused; see [`AGENTS.md`](AGENTS.md) for architecture invariants, repository layout, and build/test commands.
- Please make sure your changes compile and pass empirical checks before opening a PR (unverified or non-compiling automated spam will be closed):
  - Windows Host builds cleanly via `.\host-windows\build.bat` and `.\host-windows\build\desk2xr-host.exe --self-test` exits `0` *(when touching `host-windows/`)*
  - Android XR client builds cleanly via `.\android-xr\gradlew.bat -p android-xr assembleDebug` (or `./android-xr/gradlew -p android-xr assembleDebug` on macOS/Linux) *(when touching `android-xr/`)*
  - `pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Test-PrivacyCheck.ps1` passes with zero machine-specific or personal identifiers

### Review, Re-Implementation & Contributor Credit

- Maintainers prioritize architectural simplicity, minimal UI surface, low latency, and strict **Android XR Home Space** coexistence (never locking users into an isolated Full Space environment).
- Submitted PRs may be merged as-is, adopted partially, refactored, or cleanly re-implemented to fit the codebase. **Whenever your PR's fix, feature, or idea is adopted — even if re-implemented — we will credit your GitHub handle in the release notes, `README.md` Special Thanks, and `special-thanks/`** (unless you ask not to be listed).

### License

Outwardly, Desk2XR is distributed under the `GPL-3.0-or-later` license (see [`LICENSE`](LICENSE)).

To preserve the project's ability to transition its license in the future (including a repository-wide move to `Apache-2.0` at the maintainers' discretion), **all submitted contributions are dual-licensed under both `GPL-3.0-or-later` and `Apache-2.0`** (explicitly superseding the GitHub Terms of Service Section D.6 inbound=outbound default, and consenting to future `Apache-2.0` relicensing and redistribution by the maintainers).

In addition, contributions must **not** include third-party copyleft-only code (`GPL-only`, `AGPL`, or `LGPL` copies or translated ports). Submitted code must be original work or cleanly compatible with permissive licenses (`Apache-2.0`, `MIT`, `BSD`, or official OS/SDK documentation).

---

## 日本語 (Japanese)

### 参加しやすいコントリビュート方針

- **本名・DCO 署名不要**: GitHub の `noreply` メールアドレス（`@users.noreply.github.com`）やハンドルネームでのコントリビュートを歓迎します（プライバシー保護のためむしろ推奨しています）。
- **事前の Issue 合意は必須ではありません**: 小規模なバグ修正・UX 改善・ドキュメント修正・多言語翻訳などは、事前に Issue を立てずそのまま PR を出していただいて構いません（大きな設計変更を伴う場合のみ、手戻り防止のため事前に軽くご相談いただけると助かります）。
- **言語不問・AI 翻訳歓迎**: Issue や PR の本文は日本語・英語・AI 翻訳のいずれでも問題ありません。

### 事前検証と開発支援ツール

- コーディング支援ツール・エージェントを併用した PR も歓迎します（構成図と設計規約は [`AGENTS.md`](AGENTS.md) を参照してください）。
- ただし未検証・ビルド不能なスパム投稿を防ぐため、提出前に以下の実測確認を通過させてください:
  - Windows Host を変更した場合: `.\host-windows\build.bat` が通り、`.\host-windows\build\desk2xr-host.exe --self-test` が終了コード `0` で通過すること
  - Android XR クライアントを変更した場合: `.\android-xr\gradlew.bat -p android-xr assembleDebug`（macOS/Linux は `./android-xr/gradlew -p android-xr assembleDebug`）が通過すること
  - 共通: `pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Test-PrivacyCheck.ps1` が通過すること（個人情報・端末情報・ローカルパスの混入禁止）

### レビュー・再実装・クレジット方針

- メンテナは「シンプルさ」「UI の最小限維持」「低遅延」「Android XR Home Space 共存（Full Space へのロックイン禁止）」を最優先にしています。
- いただいた PR はそのままマージするほか、アイデアや一部のみを採用したり、コードベースに合わせて整理・再実装して取り込む場合がありますが、**修正・機能・アイデアを採用した際は（再実装であっても）リリースノート、`README.md` の Special Thanks、および `special-thanks/` に GitHub ハンドルを必ず明記して感謝を表します**（非掲載希望の場合はお知らせください）。

### ライセンス

Desk2XR の外向き配布ライセンスは現行どおり `GPL-3.0-or-later`（[`LICENSE`](LICENSE) を参照）を維持しますが、将来的にメンテナの判断でリポジトリ全体を `Apache-2.0` へ移行・再配布できる権利を保持するため、**すべてのコントリビューションは `GPL-3.0-or-later` および `Apache-2.0` のデュアルライセンスで許諾されます**（GitHub 利用規約 第 D.6 条の原則に対するインバウンド許諾規定として、メンテナによる将来の `Apache-2.0` へのライセンス変更・再配布への同意を含みます）。

あわせて、コントリビューション内には第三者のコピーレフト専用コード（`GPL-only` / `AGPL` / `LGPL` 由来のコードのコピー・翻訳移植）を含めないでください（オリジナル実装、または `Apache-2.0` / `MIT` / `BSD` 等の寛容型互換コード・公式 OS/SDK ドキュメントに基づく実装のみ可とします）。
