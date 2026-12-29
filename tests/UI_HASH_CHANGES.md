# UI hash changes — desktop-enhancements port

Android QML restored byte-identical to the user's Android main tree,
with exactly one allowed change: old -> new spelling spelling
(user confirmed 2026-12-29), in qml/MorePage.qml (GitHub URL text).
No layout, design, or logic UI changes. Extra UI-surface pages from
the earlier v2-v6 line (FeedbackPage, TorSettingsDialog,
ModerationBanner, SettingSwitchRow) are NOT present, matching the
user's tree. Manifest regenerated for qml/** + launcher + screenshots.

## Stale-copy fix (2026-12-29)

User approved fixing stale UI copy. Copy-only changes in
qml/AuthPage.qml, qml/CompanionPage.qml, qml/MorePage.qml
(JWE vault, .jwe backup, English-only companion ~174 MB, chats not
saved, current library credits). No layout, design, or logic changes.
Manifest hashes regenerated for those three files.

## Delete-existing-vault option (2026-12-29)

User-approved UI addition in `qml/AuthPage.qml`: an "Existing vault"
card with an explicit "Delete existing vault…" button and confirmation
dialog, shown while `app.vaultExists` on the starting screen.
`AppController::createVault()` again refuses to overwrite an existing
vault; the user deletes it first via this option.

## 2.0.0 version bump (2026-12-29)

Copy-only version string update in `qml/MorePage.qml` (1.1.0 -> 2.0.0)
to match the release. Manifest hashes updated for `qml/AuthPage.qml`
and `qml/MorePage.qml`.

## Automatic version display (2026-12-29)

`qml/MorePage.qml` now reads `app.appVersion` instead of a hard-coded
version string, so the About text follows the release built by CI. The
visible text is unchanged at 1.0. Manifest hash updated for
`qml/MorePage.qml`; `AppController::appVersion()` exposes the value set
from `QCoreApplication::applicationVersion()`.
