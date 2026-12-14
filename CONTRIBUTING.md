# Contributing to Desk2XR / コントリビュートガイド

Thank you for your interest in Desk2XR! We want contributing — whether by human developers or AI coding agents — to be low-friction and welcoming.

Desk2XR へのコントリビュートに関心をお寄せいただきありがとうございます。開発者ご自身による修正はもちろん、AI コーディングエージェントを活用した PR も気軽に送れるよう、手続きを最小限にしています。

---

## English

### Low-Friction Contribution Policy

- **No DCO or real-name sign-off required**: GitHub `noreply` emails (`@users.noreply.github.com`) and pseudonymous handles are welcome and encouraged for privacy.
- **No mandatory pre-approval Issue**: For small bug fixes, UX polish, documentation, or localization improvements, feel free to open a Pull Request directly without filing an Issue first. For major architectural changes, opening an Issue briefly beforehand helps avoid wasted effort.
- **Any language & AI translation welcome**: Issues and PR descriptions written in English, Japanese, or via AI translation are all completely fine.

### AI-Assisted and AI-Authored Pull Requests

- Desk2XR itself is built alongside AI coding agents, and PRs created with Claude Code, Cursor, Codex, Antigravity, GitHub Copilot, or any other assistant are warmly welcome.
- Point your agent to [`AGENTS.md`](AGENTS.md) for non-negotiable architecture rules, repository layout, and exact build/test commands.
- Please make sure your changes compile and pass empirical checks before opening a PR (unverified or non-compiling automated spam will be closed):
  - Windows Host builds cleanly via `.\host-windows\build.bat` and `.\host-windows\build\desk2xr-host.exe --self-test` exits `0` *(when touching `host-windows/`)*
  - Android XR client builds cleanly via `gradle -p android-xr assembleDebug` *(when touching `android-xr/`)*
  - `pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Test-PrivacyCheck.ps1` passes with zero machine-specific or personal identifiers

### Review, Re-Implementation & Contributor Credit

- Maintainers prioritize architectural simplicity, minimal UI surface, low latency, and strict **Android XR Home Space** coexistence (never locking users into an isolated Full Space environment).
- Submitted PRs may be merged as-is, adopted partially, refactored, or cleanly re-implemented to fit the codebase. **Whenever your PR's fix, feature, or idea is adopted — even if re-implemented — we will credit your GitHub handle in the release notes and `README.md` Acknowledgments** (unless you ask not to be listed).

### License

All contributions are licensed under the `GPL-3.0-or-later` license.

---

## 日本語 (Japanese)

### 参加しやすいコントリビュート方針

- **本名・DCO 署名不要**: GitHub の `noreply` メールアドレス（`@users.noreply.github.com`）やハンドルネームでのコントリビュートを歓迎します（プライバシー保護のためむしろ推奨しています）。
- **事前の Issue 合意は必須ではありません**: 小規模なバグ修正・UX 改善・ドキュメント修正・多言語翻訳などは、事前に Issue を立てずそのまま PR を出していただいて構いません（大きな設計変更を伴う場合のみ、手戻り防止のため事前に軽くご相談いただけると助かります）。
- **言語不問・AI 翻訳歓迎**: Issue や PR の本文は日本語・英語・AI 翻訳のいずれでも問題ありません。

### AI コーディングエージェントによる PR について

- Desk2XR 自身も AI コーディングエージェントを活用して開発されており、Claude Code / Cursor / Codex / Antigravity 等で生成・支援された PR を大歓迎します。
- AI エージェントに作業させる際は、構成図と規約をまとめた [`AGENTS.md`](AGENTS.md) を参照させてください。
- ただし未検証・ビルド不能なスパム投稿を防ぐため、提出前に以下の実測確認を通過させてください:
  - Windows Host を変更した場合: `.\host-windows\build.bat` が通り、`.\host-windows\build\desk2xr-host.exe --self-test` が終了コード `0` で通過すること
  - Android XR クライアントを変更した場合: `gradle -p android-xr assembleDebug` が通過すること
  - 共通: `pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Test-PrivacyCheck.ps1` が通過すること（個人情報・端末情報・ローカルパスの混入禁止）

### レビュー・再実装・クレジット方針

- メンテナは「シンプルさ」「UI の最小限維持」「低遅延」「Android XR Home Space 共存（Full Space へのロックイン禁止）」を最優先にしています。
- いただいた PR はそのままマージするほか、アイデアや一部のみを採用したり、コードベースに合わせて整理・再実装して取り込む場合がありますが、**修正・機能・アイデアを採用した際は（再実装であっても）リリースノートおよび `README.md` の謝辞欄に GitHub ハンドルを必ず明記して感謝を表します**（非掲載希望の場合はお知らせください）。

### ライセンス

すべてのコントリビューションは `GPL-3.0-or-later` ライセンスの下で提供されます。
