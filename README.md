<div align="center">

<img src="qml/assets/app_logo.png" width="110" alt="Moodboost logo">

# Moodboost Android

### Your calm little space, right in your pocket 📱💚

**Track your mood · Journal your thoughts · Breathe · Play · Talk to a private AI friend**

[![Latest Release](https://img.shields.io/github/v/release/thisisarnabdas/Moodboost-android?style=for-the-badge&color=0F766E)](https://github.com/thisisarnabdas/Moodboost-android/releases/latest)
[![Build](https://img.shields.io/github/actions/workflow/status/thisisarnabdas/Moodboost-android/build.yml?style=for-the-badge&label=build)](https://github.com/thisisarnabdas/Moodboost-android/actions)
[![License: GPLv3](https://img.shields.io/badge/License-GPLv3-blue?style=for-the-badge)](LICENSE)
[![Android](https://img.shields.io/badge/Android-ARM64-brightgreen?style=for-the-badge&logo=android)](https://github.com/thisisarnabdas/Moodboost-android/releases/latest)

**No accounts. No ads. No tracking. Your data stays on your phone.** 🔒

[⬇️ Download the APK](https://github.com/thisisarnabdas/Moodboost-android/releases/latest) · [✨ See what's new](https://github.com/thisisarnabdas/Moodboost-android/releases/tag/v1.1.0) · [🖥️ Desktop Moodboost](https://github.com/thisisarnabdas/Moodboost)

</div>

---

## 📸 Screenshots

### ☀️ Light mode

| Home | Journal | Tasks | Games | 2048 |
|:---:|:---:|:---:|:---:|:---:|
| <img src="docs/screenshots/light-home.png" width="200"> | <img src="docs/screenshots/light-journal.png" width="200"> | <img src="docs/screenshots/light-tasks.png" width="200"> | <img src="docs/screenshots/light-games.png" width="200"> | <img src="docs/screenshots/light-2048.png" width="200"> |

### 🌙 Dark mode

| Home | Journal | Tasks | Games | 2048 |
|:---:|:---:|:---:|:---:|:---:|
| <img src="docs/screenshots/dark-home.png" width="200"> | <img src="docs/screenshots/dark-journal.png" width="200"> | <img src="docs/screenshots/dark-tasks.png" width="200"> | <img src="docs/screenshots/dark-games.png" width="200"> | <img src="docs/screenshots/dark-2048.png" width="200"> |

---

## 💚 What is Moodboost?

Moodboost is a gentle wellness companion that lives entirely on your phone. Check in with your mood in seconds, write a few honest lines, tick off small tasks, take a breathing break, play a calming game — and watch your streaks grow. 🌱

Everything is **private by design**: your journal is encrypted with a master passphrase, there's no account to create, and nothing leaves your phone unless *you* export a backup.

It is the Android sibling of the [desktop Moodboost app](https://github.com/thisisarnabdas/Moodboost) — same vault format, so your data can travel between phone and computer freely.

---

## ✨ Features you'll love

|  | Feature | What's inside |
|---|---|---|
| 🏠 | **Home** | Daily affirmation first, then your streaks 🔥, a 12-mood check-in, notes, and picks matched to your mood |
| 📔 | **Journal** | Log entries right from the Journal tab, edit or delete them anytime, and get an optional gentle **AI reflection** on your entry |
| ✅ | **Tasks + Focus Timer** | Priorities, due dates, tags, search, sorting, drag-free reordering — plus a 25-minute Pomodoro so one small step at a time feels doable 🍅 |
| 📈 | **Analytics** | Your mood patterns at a glance: distribution, 7-day trend, best days and streak milestones |
| 🎮 | **Games** | Tic Tac Toe, Memory Match, Snake, Minesweeper, Tetris and 2048 — offline, touch-friendly, with best scores saved |
| 🏅 | **Achievements** | 15 little badges to collect as you build your streaks and clear games |
| 🫁 | **Breathe with me** | Guided breathing on its own calm page |
| 🙏 | **Gratitude journal** | Daily prompts and space to notice the good things |
| 🤖 | **AI Companion** | A supportive listener that runs **100% on your phone** (optional 1 GB model download, same model as desktop). Safety-first: crisis, medical-advice, and injection handling always works, even without the model |
| 🧅 | **Anonymous Tor chat** | A friendly `.onion` community room over built-in Tor — fresh nickname every time, no names |
| 📚 | **Library** | Free books, talks and audio from archive.org, matched to your mood |
| 🆘 | **Support** | Real helplines, always a tap away |

---

## 🚀 Quick start

1. **Download** the APK from the [latest release](https://github.com/thisisarnabdas/Moodboost-android/releases/latest) (Android 9+, ARM64 — basically every modern phone).
2. **Install** it (allow "install from unknown sources" for your browser/files app if prompted).
3. **Create your vault** — pick a display name and a strong master passphrase. That's it. Welcome aboard! 👋

> 💡 Forgot the passphrase? There is no recovery by design — that's what makes it private. Keep an encrypted `moodboost.jwe` backup somewhere safe.

---

## 🔐 Your data, your rules

- **Encrypted vault:** one JWE file (`moodboost.jwe`, PBES2-HS512+A256KW key wrapping + A256GCM content encryption, PBKDF2 from your master passphrase) — the *same* format as desktop. Auto-locks when the app goes to the background.
- **Seamless with desktop:** copy the single `moodboost.jwe` file between phone and PC (backup/export is just a copy of it), and either app opens it with the same passphrase. Export publishes to your shared **Downloads** folder; import finds it there, in the app folder, or via the system file picker.
- **No accounts, no ads, no analytics.** Network is used only when you ask for it (Library suggestions, AI model download, Tor chat).

---

## 🛠️ Build it yourself (for curious humans)

You only need this if you want to tinker. The app is C++23 + QML (Qt 6.12.0, Android ARM64 only), NDK r30, JDK 21, Android SDK 37 (minSdk 28 / targetSdk 37):

```sh
# xonsh-native build/sign (same pins; portable toolchains under your user profile)
xonsh build-apk.xsh
```

PowerShell users can still run `.\build-apk.ps1` (same steps).

GitHub Actions builds it too — push to `main` and watch the [Build APK workflow](https://github.com/thisisarnabdas/Moodboost-android/actions) produce a signed release APK automatically. ⚙️

---

## 🤝 Credits

- **Creator & Lead Developer:** Arnab Das
- Built with open-source projects we love: Qt 6, cjose, Jansson, OpenSSL, MNN, Tor, and the Internet Archive.

## 📄 License

GPL-3.0-or-later — see [LICENSE](LICENSE). Free as in freedom. 🕊️

---

<div align="center">

Made with 💚 for calmer days.

*The companion is here to listen — it is not a replacement for care from a person. If you are struggling, please reach out to the helplines in the Support tab.*

</div>
