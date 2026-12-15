import MoodboostAndroid
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    id: root
    property var nav
    property bool debugCopied: false

    Flickable {
        anchors.fill: parent
        contentHeight: col.implicitHeight + 32
        clip: true

        ColumnLayout {
            id: col
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.margins: 16
            spacing: 14

            PageHeader {
                title: "Settings"
                Layout.fillWidth: true
                Layout.leftMargin: -8
                Layout.rightMargin: -16
            }

            // Menu
            Card {
                Layout.fillWidth: true
                spacing: 4
                Repeater {
                    model: [
                        { "t": "📚  Library: books, talks, audio", "p": "LibraryPage" },
                        { "t": "🆘  Support and helplines", "p": "SupportPage" },
                        { "t": "🏅  Achievements", "p": "AchievementsPage" },
                    ]
                    delegate: ItemDelegate {
                        id: menuRow
                        required property var modelData
                        Layout.fillWidth: true
                        text: menuRow.modelData.t
                        font.pixelSize: 15
                        onClicked: root.nav.pushPage(menuRow.modelData.p)
                    }
                }
            }

            // Settings
            Card {
                Layout.fillWidth: true
                spacing: 10
                Label { text: "Settings"; color: Theme.text; font.pixelSize: 17; font.bold: true }

                RowLayout {
                    Layout.fillWidth: true
                    Label {
                        text: "Dark mode"
                        color: Theme.text; font.pixelSize: 15
                        Layout.fillWidth: true
                    }
                    Switch {
                        checked: app.darkMode
                        onToggled: app.setDarkMode(checked)
                    }
                }

                Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.border }

                Label {
                    text: app.vaultUnlocked ? "🔒 Vault unlocked" : "🔓 Vault locked"
                    color: Theme.text; font.pixelSize: 15; font.bold: true
                }
                Label {
                    text: "Your journal is encrypted on this device (SQLCipher + Argon2id, same format as desktop). It locks when the app goes to the background."
                    color: Theme.subtext; font.pixelSize: 12; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    TextField {
                        id: displayNameField
                        Layout.fillWidth: true
                        placeholderText: "Display name (greeting on Home)"
                        text: app.displayName
                    }
                    Button {
                        text: "Save name"
                        flat: true
                        onClicked: app.setDisplayName(displayNameField.text)
                    }
                }

                Label { text: "Change passphrase"; color: Theme.text; font.pixelSize: 14; font.bold: true }
                TextField {
                    id: curPassField
                    Layout.fillWidth: true
                    placeholderText: "Current passphrase"
                    echoMode: TextInput.Password
                }
                TextField {
                    id: newPassField
                    Layout.fillWidth: true
                    placeholderText: "New passphrase (10+ characters)"
                    echoMode: TextInput.Password
                }
                Button {
                    text: "Change passphrase"
                    Layout.fillWidth: true
                    enabled: !app.vaultBusy && newPassField.text.length >= 10
                    onClicked: {
                        if (app.changePassphrase(curPassField.text, newPassField.text)) {
                            curPassField.text = "";
                            newPassField.text = "";
                        }
                    }
                }
                Button {
                    text: "Lock vault now"
                    visible: app.vaultUnlocked
                    Material.background: Theme.primary
                    Material.foreground: "white"
                    Layout.fillWidth: true
                    onClicked: app.lockNow()
                }

                Label { text: "Encrypted backup (.mbbackup)"; color: Theme.text; font.pixelSize: 14; font.bold: true }
                TextField {
                    id: backupPassField
                    Layout.fillWidth: true
                    placeholderText: "Backup passphrase (10+ characters)"
                    echoMode: TextInput.Password
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Button {
                        text: "Export backup"
                        flat: true
                        enabled: !app.vaultBusy && backupPassField.text.length >= 10
                        onClicked: {
                            if (app.exportVaultBackup(backupPassField.text)) {
                                backupPassField.text = "";
                            }
                        }
                    }
                    Button {
                        text: "Import backup"
                        flat: true
                        enabled: !app.vaultBusy && backupPassField.text.length >= 10
                        onClicked: {
                            if (app.importVaultBackup(backupPassField.text)) {
                                backupPassField.text = "";
                            }
                        }
                    }
                }
                Label {
                    visible: app.vaultStatusText.length > 0
                    text: app.vaultStatusText
                    color: Theme.subtext; font.pixelSize: 12; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                BusyIndicator {
                    visible: app.vaultBusy
                    running: app.vaultBusy
                    Layout.alignment: Qt.AlignHCenter
                }
            }

            // Data
            Card {
                Layout.fillWidth: true
                spacing: 10
                Label { text: "Your data"; color: Theme.text; font.pixelSize: 17; font.bold: true }
                Label {
                    text: "Everything is stored only on this phone (app-private storage). Export a readable JSON backup whenever you like."
                    color: Theme.subtext; font.pixelSize: 12; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                TextArea {
                    id: exportArea
                    visible: text.length > 0
                    Layout.fillWidth: true
                    implicitHeight: 150
                    readOnly: true
                    wrapMode: TextArea.Wrap
                    font.pixelSize: 11
                    background: Rectangle {
                        radius: 10
                        color: Theme.chip
                        border.color: Theme.border
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Button {
                        text: "Export JSON"
                        flat: true
                        onClicked: exportArea.text = app.exportJson()
                    }
                    Button {
                        visible: exportArea.text.length > 0
                        text: "Copy backup"
                        flat: true
                        onClicked: {
                            app.copyText(exportArea.text);
                            copyMsg.visible = true;
                        }
                    }
                }
                Label {
                    id: copyMsg
                    visible: false
                    text: "Copied. Paste it somewhere safe."
                    color: Theme.primary; font.pixelSize: 13
                }
                Button {
                    text: "Erase everything…"
                    Material.background: Theme.danger
                    Material.foreground: "white"
                    Layout.fillWidth: true
                    onClicked: wipeDialog.open()
                }
            }

            // About
            Card {
                Layout.fillWidth: true
                spacing: 6
                Label { text: "About Moodboost Android"; color: Theme.text; font.pixelSize: 17; font.bold: true }
                Label {
                    text: "Version 1.0.0. Offline first. No accounts, ads or tracking.\n\n"
                        + "This is a lighter Android version of the desktop app. It keeps the parts people use every day: mood journal, streaks, "
                        + "tasks, breathing, gratitude, games, inspiration and support.\n\n"
                        + "It also includes the on-device AI companion. Download SmolLM2-1.7B-Instruct Q4_K_M, the same model used on desktop, "
                        + "in the Companion tab, then chat works fully offline. Anonymous Tor chat is included too. Tor runs on this phone "
                        + "when you choose to start it. See the Tor chat page for details.\n\n"
                        + "Your data is kept in an encrypted vault on this phone, protected by your master passphrase, the same as desktop.\n\n"
                        + "The companion is here to listen. It is not a replacement for care from a person."
                    color: Theme.subtext; font.pixelSize: 13; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                Label {
                    text: "Copyright (C) 2026 Arnab Das · GPL-3.0-or-later\n"
                        + "Project Home: github.com/thisisarnabdas/MoodBoost"
                    color: Theme.subtext; font.pixelSize: 13; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }

                // Contributors (desktop About tab parity)
                Label { text: "Contributors"; color: Theme.text; font.pixelSize: 17; font.bold: true }
                Label {
                    text: "Creator & Lead Developer\nArnab Das\n\n"
                        + "Open-Source Projects & Libraries\n"
                        + "• Qt 6 (LGPLv3 / GPLv3)\n"
                        + "• SQLCipher & SQLite (BSD / MIT)\n"
                        + "• Botan Cryptography Library (BSD-2-Clause)\n"
                        + "• llama.cpp / GGML (MIT)\n"
                        + "• Tor (Guardian Project libtor, BSD-3-Clause)\n"
                        + "• Internet Archive (archive.org open-license books, audio & media)"
                    color: Theme.subtext; font.pixelSize: 13; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }

                // Debug Info (desktop About tab parity)
                Label { text: "Debug Info"; color: Theme.text; font.pixelSize: 17; font.bold: true }
                TextArea {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 180
                    readOnly: true
                    text: app.debugInfoText
                    font.family: "monospace"
                    font.pixelSize: 12
                    Material.accent: Theme.primary
                    wrapMode: TextArea.Wrap
                }
                Button {
                    text: root.debugCopied ? "Copied!" : "Copy to Clipboard"
                    flat: true
                    Material.foreground: Theme.primary
                    Layout.alignment: Qt.AlignRight
                    onClicked: {
                        app.copyText(app.debugInfoText);
                        root.debugCopied = true;
                    }
                }
            }
        }
    }

    Dialog {
        id: wipeDialog
        modal: true
        title: "Erase everything?"
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 360)
        standardButtons: Dialog.Yes | Dialog.No
        onAccepted: {
            app.wipeAll();
            exportArea.text = "";
            copyMsg.visible = false;
        }
        Label {
            text: "This permanently deletes all moods, tasks, gratitude entries and chats on this phone. This cannot be undone."
            wrapMode: Text.Wrap
            width: parent.width
        }
    }
}
