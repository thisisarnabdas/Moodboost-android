import MoodboostAndroid
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Desktop-parity auth flow (Welcome -> Create/Unlock), shown as a
// full-screen overlay while the vault is locked.
Item {
    id: root
    property var nav
    property string mode: app.vaultExists ? "unlock" : "welcome"
    property bool showSetupPass: false
    property bool showUnlockPass: false

    Connections {
        target: app
        function onDataChanged() {
            if (root.mode === "welcome" && app.vaultExists) {
                root.mode = "unlock";
            }
        }
    }

    Connections {
        target: root
        function onVisibleChanged() {
            if (root.visible) {
                root.mode = app.vaultExists ? "unlock" : "welcome";
                setupPassField.text = "";
                setupConfirmField.text = "";
                unlockPassField.text = "";
            }
        }
    }

    Rectangle {
        anchors.fill: parent
        color: Theme.bg
    }

    Flickable {
        anchors.fill: parent
        contentHeight: col.implicitHeight + 48
        clip: true

        ColumnLayout {
            id: col
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 24
            spacing: 14

            Image {
                source: "qrc:/qml/assets/app_logo.png"
                Layout.alignment: Qt.AlignHCenter
                Layout.preferredWidth: 76
                Layout.preferredHeight: 76
                fillMode: Image.PreserveAspectFit
            }
            Label {
                visible: root.mode === "welcome"
                text: "Welcome to Moodboost"
                color: Theme.text; font.pixelSize: 24; font.bold: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignHCenter
            }
            Label {
                visible: root.mode === "welcome"
                text: "Private mood journal and wellness vault. Your data is encrypted at all times"
                color: Theme.subtext; font.pixelSize: 13
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            Label {
                visible: root.mode === "setup"
                text: "Create Moodboost Vault"
                color: Theme.text; font.pixelSize: 24; font.bold: true
                horizontalAlignment: Text.AlignHCenter
                Layout.fillWidth: true
            }
            Label {
                visible: root.mode === "unlock"
                text: "Unlock Moodboost Vault"
                color: Theme.text; font.pixelSize: 24; font.bold: true
                horizontalAlignment: Text.AlignHCenter
                Layout.fillWidth: true
            }
            Label {
                visible: root.mode !== "welcome"
                text: "Stored encrypted on this device only."
                color: Theme.subtext; font.pixelSize: 12
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }

            // ---------- Existing vault (delete before creating a new one) ----------
            Card {
                visible: app.vaultExists
                Layout.fillWidth: true
                spacing: 10

                Label {
                    text: "Existing vault"
                    color: Theme.text; font.pixelSize: 15; font.bold: true
                }
                Label {
                    text: "A vault is already stored on this phone. To start over with a new vault, delete it first. This permanently removes its moods, tasks, gratitude entries and settings. Export a .jwe backup first if you want to keep it."
                    color: Theme.subtext; font.pixelSize: 12; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                Button {
                    text: "Delete existing vault…"
                    Layout.fillWidth: true
                    Material.background: Theme.danger
                    Material.foreground: "white"
                    enabled: !app.vaultBusy
                    onClicked: deleteVaultDialog.open()
                }
            }

            // ---------- Welcome ----------
            Card {
                visible: root.mode === "welcome"
                Layout.fillWidth: true
                spacing: 10

                Button {
                    text: "Create new vault…"
                    Layout.fillWidth: true
                    Material.background: Theme.primary
                    Material.foreground: "white"
                    onClicked: root.mode = "setup"
                }
                Button {
                    text: "Open existing vault"
                    Layout.fillWidth: true
                    onClicked: app.openExistingFromDownloads()
                }
                Label {
                    visible: app.legacyPending
                    text: "Your data from the earlier version of this app will be moved into your new encrypted vault after setup."
                    color: Theme.subtext; font.pixelSize: 12; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                Label {
                    visible: app.recentVaults.length > 0
                    text: "Recent Vaults:"
                    color: Theme.subtext; font.pixelSize: 13; font.bold: true
                }
                Repeater {
                    model: app.recentVaults
                    delegate: ItemDelegate {
                        id: recentRow
                        required property var modelData
                        Layout.fillWidth: true
                        contentItem: Label {
                            text: recentRow.modelData
                            color: Theme.text
                            font.pixelSize: 12
                            elide: Text.ElideMiddle
                            verticalAlignment: Text.AlignVCenter
                        }
                        onClicked: {
                            if (app.vaultExists) {
                                root.mode = "unlock";
                            } else {
                                app.openExistingFromDownloads();
                            }
                        }
                    }
                }

                Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.border }

                Label {
                    text: "Import backup (.jwe from Downloads)"
                    color: Theme.text; font.pixelSize: 14; font.bold: true
                }
                TextField {
                    Material.accent: Theme.primary
                    id: importPassField
                    Layout.fillWidth: true
                    placeholderText: "Backup passphrase"
                    echoMode: TextInput.Password
                    onAccepted: importBtn.clicked()
                }
                Button {
                    id: importBtn
                    text: "Import backup and unlock"
                    Layout.fillWidth: true
                    enabled: importPassField.text.length >= 10 && !app.vaultBusy
                    onClicked: {
                        if (app.importVaultBackup(importPassField.text)) {
                            importPassField.text = "";
                        }
                    }
                }
            }

            // ---------- Create ----------
            Card {
                visible: root.mode === "setup"
                Layout.fillWidth: true
                spacing: 10

                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: warnCol.implicitHeight + 16
                    radius: 10
                    color: Theme.dark ? "#3B2F16" : "#FEF3C7"
                    border.color: Theme.accent
                    ColumnLayout {
                        id: warnCol
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: 8
                        Label {
                            text: "There is no password recovery. Losing your master password permanently locks your vault, so please keep an encrypted backup."
                            color: Theme.text; font.pixelSize: 13; wrapMode: Text.Wrap
                            Layout.fillWidth: true
                        }
                    }
                }

                Label { text: "Display Name (optional):"; color: Theme.text; font.pixelSize: 14 }
                TextField {
                    Material.accent: Theme.primary
                    id: nameField
                    Layout.fillWidth: true
                    placeholderText: "Optional greeting name"
                }
                Label { text: "Enter Password:"; color: Theme.text; font.pixelSize: 14 }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    TextField {
                        Material.accent: Theme.primary
                        id: setupPassField
                        Layout.fillWidth: true
                        placeholderText: "Minimum 10 characters"
                        echoMode: root.showSetupPass ? TextInput.Normal : TextInput.Password
                    }
                    Button {
                        text: root.showSetupPass ? "Hide" : "Show"
                        flat: true
                        checkable: true
                        checked: root.showSetupPass
                        onToggled: root.showSetupPass = checked
                    }
                }
                ProgressBar {
                    Layout.fillWidth: true
                    from: 0; to: 100
                    value: app.passphraseStrength(setupPassField.text).score
                    Material.accent: Theme.primary
                }
                Label {
                    text: {
                        var s = app.passphraseStrength(setupPassField.text);
                        var confirm = setupConfirmField.text;
                        return (confirm.length > 0 && confirm !== setupPassField.text)
                            ? s.feedback + " Passwords do not match yet." : s.feedback;
                    }
                    color: Theme.subtext; font.pixelSize: 12; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                Label { text: "Repeat Password:"; color: Theme.text; font.pixelSize: 14 }
                TextField {
                    Material.accent: Theme.primary
                    id: setupConfirmField
                    Layout.fillWidth: true
                    placeholderText: "Repeat master password"
                    echoMode: root.showSetupPass ? TextInput.Normal : TextInput.Password
                    onAccepted: createBtn.clicked()
                }
                Label {
                    visible: app.vaultStatusText.length > 0 && root.mode === "setup"
                    text: app.vaultStatusText
                    color: Theme.subtext; font.pixelSize: 13; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Button {
                        id: createBtn
                        text: "Create Vault"
                        Material.background: Theme.primary
                        Material.foreground: "white"
                        Layout.fillWidth: true
                        enabled: !app.vaultBusy && setupPassField.text.length >= 10
                                   && setupPassField.text === setupConfirmField.text
                        onClicked: {
                            if (app.createVault(nameField.text, setupPassField.text)) {
                                setupPassField.text = "";
                                setupConfirmField.text = "";
                            }
                        }
                    }
                    Button {
                        text: "Close"
                        flat: true
                        onClicked: root.mode = "welcome"
                    }
                }
            }

            // ---------- Unlock ----------
            Card {
                visible: root.mode === "unlock"
                Layout.fillWidth: true
                spacing: 10

                Label { text: "Enter Password:"; color: Theme.text; font.pixelSize: 14 }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    TextField {
                        Material.accent: Theme.primary
                        id: unlockPassField
                        Layout.fillWidth: true
                        placeholderText: "Master password"
                        echoMode: root.showUnlockPass ? TextInput.Normal : TextInput.Password
                        onAccepted: unlockBtn.clicked()
                    }
                    Button {
                        text: root.showUnlockPass ? "Hide" : "Show"
                        flat: true
                        checkable: true
                        checked: root.showUnlockPass
                        onToggled: root.showUnlockPass = checked
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    Item { Layout.fillWidth: true }
                    Label {
                        text: "Support resources"
                        color: Theme.primary; font.pixelSize: 13
                        MouseArea {
                            anchors.fill: parent
                            onClicked: root.nav.openSupportFromAuth()
                        }
                    }
                }
                ProgressBar {
                    visible: app.vaultBusy
                    Layout.fillWidth: true
                    indeterminate: true
                    Material.accent: Theme.primary
                }
                Label {
                    visible: app.vaultBackoffSeconds > 0
                    text: "Too many failed attempts. Please wait " + app.vaultBackoffSeconds + " second(s) before trying again."
                    color: Theme.danger; font.pixelSize: 13; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                Label {
                    visible: app.vaultStatusText.length > 0 && app.vaultBackoffSeconds === 0
                    text: app.vaultStatusText
                    color: Theme.subtext; font.pixelSize: 13; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Button {
                        id: unlockBtn
                        text: "Unlock"
                        Material.background: Theme.primary
                        Material.foreground: "white"
                        Layout.fillWidth: true
                        enabled: !app.vaultBusy && app.vaultBackoffSeconds === 0
                                 && unlockPassField.text.length > 0
                        onClicked: {
                            var pw = unlockPassField.text;
                            unlockPassField.text = "";
                            app.unlockVault(pw);
                        }
                    }
                    Button {
                        text: "Close"
                        flat: true
                        onClicked: root.mode = "welcome"
                    }
                }
            }

            BusyIndicator {
                visible: app.vaultBusy
                running: app.vaultBusy
                Layout.alignment: Qt.AlignHCenter
            }
            Label {
                visible: app.vaultStatusText.length > 0 && root.mode === "welcome"
                text: app.vaultStatusText
                color: Theme.subtext; font.pixelSize: 13; wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
                Layout.fillWidth: true
            }
        }
    }

    Dialog {
        id: deleteVaultDialog
        modal: true
        title: "Delete existing vault?"
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 360)
        standardButtons: Dialog.Yes | Dialog.No
        onAccepted: {
            app.wipeAll();
            nameField.text = "";
            importPassField.text = "";
            setupPassField.text = "";
            setupConfirmField.text = "";
            unlockPassField.text = "";
            root.mode = "welcome";
        }
        Label {
            text: "This permanently deletes the existing encrypted vault and all its data on this phone. This cannot be undone. Export a .jwe backup first if you want to keep it."
            wrapMode: Text.Wrap
            width: parent.width
        }
    }
}
