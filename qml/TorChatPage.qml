import MoodboostAndroid
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    id: root
    property var nav
    readonly property var tor: app.torChat

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        PageHeader {
            title: "Anonymous Tor chat"
            showBack: true
            Layout.fillWidth: true
            onBack: root.nav.popPage()
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            // Status / controls
            ColumnLayout {
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.topMargin: 12
                Layout.fillWidth: true
                spacing: 10

                Card {
                    Layout.fillWidth: true
                    spacing: 8
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        Text { text: "🧅"; font.pixelSize: 26 }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Label {
                                text: root.tor.stateText + (root.tor.torRunning && !root.tor.joined ? " · Tor running" : "")
                                color: Theme.text; font.pixelSize: 17; font.bold: true
                                wrapMode: Text.Wrap
                                maximumLineCount: 2
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }
                            Label {
                                text: root.tor.statusDetail
                                color: Theme.subtext; font.pixelSize: 12
                                wrapMode: Text.Wrap; Layout.fillWidth: true
                            }
                        }
                    }
                    Label {
                        visible: root.tor.nickname.length > 0
                        Layout.fillWidth: true
                        Layout.preferredHeight: visible ? implicitHeight : 0
                        text: "Your alias: " + root.tor.nickname
                              + (root.tor.participants.length > 0 ? " · " + root.tor.participants.length + " in room" : "")
                        color: Theme.text; font.pixelSize: 13
                        wrapMode: Text.Wrap
                        maximumLineCount: 2
                        elide: Text.ElideRight
                    }
                    Label {
                        visible: root.tor.participants.length > 0
                        Layout.fillWidth: true
                        Layout.preferredHeight: visible ? implicitHeight : 0
                        text: root.tor.participants.join("  ·  ")
                        color: Theme.subtext; font.pixelSize: 11
                        wrapMode: Text.Wrap
                        maximumLineCount: 3
                        elide: Text.ElideRight
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Button {
                            text: root.tor.torRunning ? "Connect / Reconnect" : "Start Tor and join"
                            visible: !root.tor.joined
                            enabled: !root.tor.busy
                            Material.background: Theme.primary
                            Material.foreground: "white"
                            Layout.fillWidth: visible
                            Layout.preferredWidth: visible ? implicitWidth : 0
                            onClicked: root.tor.startTorAndConnect()
                        }
                        Button {
                            text: "Disconnect"
                            visible: root.tor.joined || root.tor.busy || root.tor.torRunning
                            Layout.preferredWidth: visible ? implicitWidth : 0
                            flat: true
                            onClicked: root.tor.disconnectChat()
                        }
                        Button {
                            text: "🔄 Alias"
                            flat: true
                            visible: root.tor.joined
                            Layout.preferredWidth: visible ? implicitWidth : 0
                            onClicked: root.tor.rotateNickname()
                        }
                    }
                }

                // Outside the Card: an invisible BusyIndicator inside the
                // Card inflated its height via childrenRect.
                BusyIndicator {
                    running: root.tor.busy
                    visible: root.tor.busy
                    Layout.alignment: Qt.AlignHCenter
                    Layout.preferredHeight: visible ? implicitHeight : 0
                    Layout.preferredWidth: visible ? implicitWidth : 0
                }

                Label {
                    visible: root.tor.messages.length === 0
                    text: "Opt-in only: Tor starts on this phone (bundled) when you tap “Start Tor and join”, "
                        + "routing to a fixed .onion community room over Tor. Random nickname such as CalmOwl482, "
                        + "nothing is saved. Messages disappear when you disconnect, lock the app, or close it.\n"
                        + "First connection bootstraps Tor circuits and can take a minute."
                    color: Theme.subtext; font.pixelSize: 12; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
            }

            ListView {
                id: chatList
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.topMargin: 14
                Layout.bottomMargin: 8
                spacing: 10
                clip: true
                model: root.tor.messages
                onCountChanged: positionViewAtEnd()

                delegate: Item {
                    id: msgItem
                    required property var modelData
                    readonly property string kind: msgItem.modelData.kind
                    width: ListView.view.width
                    implicitHeight: msgItem.kind === "system" ? sysLabel.implicitHeight + 16
                                                              : msgBox.height + 8

                    // system line
                    Label {
                        id: sysLabel
                        visible: msgItem.kind === "system"
                        anchors.centerIn: parent
                        width: Math.min(parent.width - 32, implicitWidth)
                        text: msgItem.modelData.content
                        color: Theme.subtext; font.pixelSize: 12
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                    }

                    Rectangle {
                        id: msgBox
                        visible: msgItem.kind !== "system"
                        anchors.right: msgItem.kind === "self" ? parent.right : undefined
                        anchors.left: msgItem.kind === "peer" ? parent.left : undefined
                        anchors.top: parent.top
                        width: Math.min(parent.width * 0.82,
                                        Math.max(72, Math.max(msgText.implicitWidth,
                                                              msgItem.kind === "peer" ? msgHead.implicitWidth : 0) + 24))
                        height: msgCol.implicitHeight + 20
                        radius: 16
                        color: msgItem.kind === "self" ? Theme.primarySoft : Theme.card
                        border.color: Theme.border
                        border.width: 1

                        ColumnLayout {
                            id: msgCol
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.leftMargin: 12
                            anchors.rightMargin: 12
                            anchors.topMargin: 10
                            anchors.bottomMargin: 10
                            spacing: 2
                            Label {
                                id: msgHead
                                visible: msgItem.kind === "peer"
                                Layout.fillWidth: true
                                Layout.preferredHeight: visible ? implicitHeight : 0
                                text: msgItem.modelData.sender + " · " + msgItem.modelData.time
                                color: Theme.primary; font.pixelSize: 12; font.bold: true
                                maximumLineCount: 1
                                elide: Text.ElideRight
                            }
                            Label {
                                id: msgText
                                text: msgItem.modelData.content
                                color: Theme.text; font.pixelSize: 15
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }
                        }
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.topMargin: 8
                Layout.bottomMargin: 6
                spacing: 10

                TextField {
                    id: inputField
                    Layout.fillWidth: true
                    placeholderText: root.tor.joined ? "Message anonymously…" : "Join the room to chat"
                    enabled: root.tor.joined
                    Material.accent: Theme.primary
                    onAccepted: sendBtn.clicked()
                }
                Button {
                    id: sendBtn
                    text: "Send"
                    Layout.alignment: Qt.AlignVCenter
                    enabled: root.tor.joined && inputField.text.trim().length > 0
                    Material.background: Theme.primary
                    Material.foreground: "white"
                    onClicked: {
                        if (root.tor.sendMessage(inputField.text)) {
                            inputField.text = "";
                            chatList.positionViewAtEnd();
                        }
                    }
                }
            }

            Label {
                Layout.fillWidth: true
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.bottomMargin: 14
                Layout.topMargin: 2
                horizontalAlignment: Text.AlignHCenter
                text: "Community room rules still apply: be kind, no personal details. In crisis, use Support and helplines."
                color: Theme.subtext; font.pixelSize: 11; wrapMode: Text.Wrap
            }
        }
    }
}
