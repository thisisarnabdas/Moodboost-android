import MoodboostAndroid
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    id: root
    property var nav
    readonly property var ai: app.aiCompanion

    function activeProfileSize() {
        for (var i = 0; i < ai.profiles.length; ++i) {
            if (ai.profiles[i].id === ai.activeProfileId) {
                return ai.profiles[i].sizeMB;
            }
        }
        return "";
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.rightMargin: 8
            PageHeader {
                title: "Companion"
                showBack: true
                Layout.fillWidth: true
                onBack: root.nav.popPage()
            }
            Button {
                text: "Clear"
                flat: true
                enabled: app.chatMessages.length > 0
                onClicked: app.clearChat()
            }
        }

        // Crisis support banner (shown when crisis language is detected)
        Rectangle {
            visible: app.crisisAlert
            Layout.fillWidth: true
            Layout.margins: 16
            Layout.bottomMargin: 4
            implicitHeight: crisisCol.implicitHeight + 24
            radius: Theme.radius
            color: Theme.dark ? "#3B1D1D" : "#FEF2F2"
            border.color: Theme.danger
            border.width: 1

            ColumnLayout {
                id: crisisCol
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: 12
                spacing: 8
                Label {
                    text: "You don't have to go through this alone 💛"
                    color: Theme.text; font.pixelSize: 15; font.bold: true
                    wrapMode: Text.Wrap; Layout.fillWidth: true
                }
                Label {
                    text: "Free, confidential helplines are available 24/7. In an emergency, call your local emergency number."
                    color: Theme.subtext; font.pixelSize: 13; wrapMode: Text.Wrap; Layout.fillWidth: true
                }
                RowLayout {
                    spacing: 8
                    Button {
                        text: "Support and helplines"
                        Material.background: Theme.danger
                        Material.foreground: "white"
                        onClicked: root.nav.pushPage("SupportPage")
                    }
                    Button {
                        text: "Dismiss"
                        flat: true
                        onClicked: app.dismissCrisisAlert()
                    }
                }
            }
        }

        // On-device AI model card (llama.cpp). Until a model is downloaded
        // the built-in offline replies below are used automatically.
        Card {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.topMargin: 8
            spacing: 8

            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Text { text: "🤖"; font.pixelSize: 22 }
                Label {
                    text: root.ai.loaded ? "On-device AI · model loaded" : "On-device AI model"
                    color: Theme.text; font.pixelSize: 15; font.bold: true
                    Layout.fillWidth: true
                }
                Button {
                    text: "Unload"
                    visible: root.ai.loaded
                    flat: true
                    onClicked: root.ai.unloadModel()
                }
            }
            Label {
                text: root.ai.statusText
                color: Theme.subtext; font.pixelSize: 12
                wrapMode: Text.Wrap; Layout.fillWidth: true
            }

            Repeater {
                model: root.ai.profiles
                delegate: RowLayout {
                    id: profRow
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 8
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        Label {
                            text: profRow.modelData.name + (profRow.modelData.downloaded ? "  ✓" : "")
                            color: Theme.text; font.pixelSize: 13; font.bold: profRow.modelData.active
                            wrapMode: Text.Wrap; Layout.fillWidth: true
                        }
                        Label {
                            text: profRow.modelData.sizeMB + " · needs ~" + profRow.modelData.ramMB + " MB RAM free"
                            color: Theme.subtext; font.pixelSize: 11
                        }
                    }
                    Button {
                        text: profRow.modelData.active ? "Active" : "Use"
                        enabled: !profRow.modelData.active && !root.ai.busy && !root.ai.downloading
                        flat: !profRow.modelData.active
                        Material.background: profRow.modelData.active ? Theme.primary : Theme.chip
                        Material.foreground: profRow.modelData.active ? "white" : Theme.text
                        onClicked: root.ai.selectProfile(profRow.modelData.id)
                    }
                }
            }

            RowLayout {
                visible: !root.ai.activeDownloaded && !root.ai.downloading
                Layout.fillWidth: true
                spacing: 8
                Button {
                    text: "Download active model (" + root.activeProfileSize() + ")"
                    Material.background: Theme.primary
                    Material.foreground: "white"
                    Layout.fillWidth: true
                    onClicked: root.ai.downloadProfile(root.ai.activeProfileId)
                }
            }
            RowLayout {
                visible: root.ai.downloading
                Layout.fillWidth: true
                spacing: 8
                ProgressBar {
                    Layout.fillWidth: true
                    from: 0; to: 1
                    value: root.ai.downloadProgress < 0 ? 0 : root.ai.downloadProgress
                    indeterminate: root.ai.downloadProgress < 0
                    Material.accent: Theme.primary
                }
                Label {
                    visible: root.ai.downloadProgress >= 0
                    text: Math.round(root.ai.downloadProgress * 100) + "%"
                    color: Theme.text; font.pixelSize: 14; font.bold: true
                }
                Label {
                    visible: root.ai.downloadTotal > 0
                    text: Math.round(root.ai.downloadReceived / 1048576) + " / "
                          + Math.round(root.ai.downloadTotal / 1048576) + " MB"
                    color: Theme.subtext; font.pixelSize: 11
                }
                Button {
                    text: "Cancel"
                    flat: true
                    onClicked: root.ai.cancelDownload()
                }
            }
            Label {
                visible: root.ai.activeDownloaded
                text: "Downloads once over Wi-Fi (verified). After that, every reply is generated offline on this phone. SmolLM2-1.7B-Instruct replies take a few seconds."
                color: Theme.subtext; font.pixelSize: 11; wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
        }

        Label {
            visible: root.ai.busy
            text: "Typing…"
            color: Theme.primary; font.pixelSize: 13; font.bold: true
            Layout.leftMargin: 16
            Layout.topMargin: 6
        }

        ListView {
            id: chatList
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: 16
            spacing: 10
            clip: true
            model: app.chatMessages
            onCountChanged: positionViewAtEnd()

            delegate: Item {
                id: msgRow
                required property var modelData
                readonly property bool fromUser: msgRow.modelData.role === "user"
                width: ListView.view.width
                implicitHeight: msgBox.height + 8

                Rectangle {
                    id: msgBox
                    anchors.right: msgRow.fromUser ? parent.right : undefined
                    anchors.left: !msgRow.fromUser ? parent.left : undefined
                    anchors.top: parent.top
                    width: Math.min(parent.width * 0.82, msgText.implicitWidth + 24)
                    height: msgText.implicitHeight + 20
                    radius: 16
                    color: msgRow.fromUser ? Theme.primarySoft : Theme.card
                    border.color: Theme.border
                    border.width: 1

                    Label {
                        id: msgText
                        anchors.fill: parent
                        anchors.leftMargin: 12
                        anchors.rightMargin: 12
                        anchors.topMargin: 10
                        anchors.bottomMargin: 10
                        text: msgRow.modelData.content
                        color: Theme.text
                        font.pixelSize: 15
                        wrapMode: Text.Wrap
                        verticalAlignment: Text.AlignTop
                    }
                }
            }

            Label {
                anchors.centerIn: parent
                visible: app.chatMessages.length === 0
                width: parent.width - 48
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: "Hi, I'm here to listen 🌿\nEverything runs offline on this phone, and nothing leaves your device.\nTell me how today feels, in your own words."
                color: Theme.subtext
                font.pixelSize: 15
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 12
            Layout.topMargin: 4
            spacing: 8

            TextField {
                id: inputField
                Layout.fillWidth: true
                placeholderText: "How are you, really?"
                enabled: !root.ai.busy
                onAccepted: sendBtn.clicked()
            }
            Button {
                id: sendBtn
                text: "Send"
                enabled: inputField.text.trim().length > 0 && !root.ai.busy
                Material.background: Theme.primary
                Material.foreground: "white"
                onClicked: {
                    var text = inputField.text;
                    inputField.text = "";
                    app.sendCompanion(text);
                    chatList.positionViewAtEnd();
                }
            }
        }

        Label {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.bottomMargin: 10
            horizontalAlignment: Text.AlignHCenter
            text: "Supportive companion, not a therapist. In a crisis please contact a helpline."
            color: Theme.subtext
            font.pixelSize: 11
            wrapMode: Text.Wrap
        }
    }
}
