<div align="center">

<img src="qml/assets/app_logo.png" width="110" alt="Moodboost logo">

# Moodboost Android

### Your calm little space, right in your pocket 📱💚

**Track your mood · Journal your thoughts · Breathe · Play · Talk to a private AI friend**

[![Latest Release](https://img.shields.io/github/v/release/thisisarnabdas/Moodboost-android?style=for-the-badge&color=0F766E)](https://github.com/thisisarnabdas/Moodboost-android/releases/latest)
[![Build](https://img.shields.io/github/actions/workflow/status/thisisarnabdas/Moodboost-android/build.yml?style=for-the-badge&label=build)](https://github.com/thisisarnabdas/Moodboost-android/actions)
[![License](https://img.shields.io/badge/License-GPLv3-blue?style=for-the-badge)](LICENSE)
[![Android](https://img.shields.io/badge/Android-ARM64-brightgreen?style=for-the-badge&logo=android)](https://github.com/thisisarnabdas/Moodboost-android/releases/latest)

**No accounts, ads, or tracking. Your data stays on your phone.** 🔒

[⬇️ Download the APK](https://github.com/thisisarnabdas/Moodboost-android/releases/latest) · [✨ See what's new](https://github.com/thisisarnabdas/Moodboost-android/releases/tag/v2.0.0) · [🖥️ Desktop Moodboost](https://github.com/thisisarnabdas/Moodboost)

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

Moodboost is a wellness companion that lives entirely on your phone. Log your mood, write in your journal, tick off tasks, take a breathing break, or play a game. Your streaks build as you go. 🌱

Your journal is encrypted with a master passphrase. There's no account, and nothing leaves your phone unless you export a backup.

It's the Android sibling of the [desktop Moodboost app](https://github.com/thisisarnabdas/Moodboost). Both use the same vault format, so you can move your data between phone and computer.

---

## ✨ Features you'll love

|  | Feature | What's inside |
|---|---|---|
| 🏠 | **Home** | Daily affirmation, streaks 🔥, a 12-mood check-in, notes, and picks matched to your mood |
| 📔 | **Journal** | Write entries, edit or delete them, and get an optional AI reflection |
| ✅ | **Tasks + Focus Timer** | Priorities, due dates, tags, search, sorting, drag-free reordering, and a 25-minute Pomodoro 🍅 |
| 📈 | **Analytics** | Mood distribution, 7-day trend, best days, and streak milestones |
| 🎮 | **Games** | Tic Tac Toe, Memory Match, Snake, Minesweeper, Tetris, and 2048, all offline with saved best scores |
| 🏅 | **Achievements** | 15 badges to collect as you build streaks and clear games |
| 🫁 | **Breathe with me** | Guided breathing on its own calm page |
| 🙏 | **Gratitude journal** | Daily prompts and space to notice the good things |
| 🤖 | **AI Companion** | A supportive listener that runs on your phone. The optional model download is ~174 MB; safety checks work even without it |
| 🧅 | **Anonymous Tor chat** | A `.onion` community room over built-in Tor, with a fresh nickname each time |
| 📚 | **Library** | Free books, talks, and audio from archive.org, matched to your mood |
| 🆘 | **Support** | Real helplines, always a tap away |

---

## 🚀 Quick start

1. **Download** the APK from the [latest release](https://github.com/thisisarnabdas/Moodboost-android/releases/latest) (Android 9+, ARM64).
2. **Install** it, allowing installs from unknown sources if your browser or files app asks.
3. **Create your vault** with a display name and a strong master passphrase. That's it. 👋

> 💡 Forgot the passphrase? There's no recovery, by design. Keep an encrypted `moodboost.jwe` backup somewhere safe.

---

## 🔐 Your data, your rules

- **Encrypted vault:** one JWE file (`moodboost.jwe`, PBES2-HS512+A256KW + A256GCM, PBKDF2 from your master passphrase), in the same format as desktop. It locks when the app goes to the background.
- **Seamless with desktop:** copy `moodboost.jwe` between phone and PC and open it with the same passphrase in either app. Export writes a copy to your shared **Downloads** folder; import finds it there, in the app folder, or through the system file picker.
- **No accounts, ads, or analytics.** The app uses the network only for Library suggestions, the AI model download, and Tor chat.

---

## 🛠️ Build it yourself

To build it yourself, you need C++23 + QML, Qt 6.12.0, Android arm64-v8a, NDK r30, JDK 21, and Android SDK 37 (minSdk 28 / targetSdk 37):

```sh
# xonsh-native build/sign (portable toolchains under your user profile)
xonsh build-apk.xsh
```

GitHub Actions also builds a debug-signed APK artifact on pushes to `main`. See the [Build APK workflow](https://github.com/thisisarnabdas/Moodboost-android/actions). ⚙️

---

## 🤝 Credits

- **Creator & Lead Developer:** Arnab Das
- Built with Qt 6, cjose, Jansson, OpenSSL, MNN, Tor, and the Internet Archive.

## 📄 License

GPL-3.0-or-later — see [LICENSE](LICENSE).

---

<div align="center">

Made with 💚 for calmer days.

*The companion is here to listen — it is not a replacement for care from a person. If you are struggling, please reach out to the helplines in the Support tab.*

</div>
