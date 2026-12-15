import MoodboostAndroid
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    id: root
    property var nav
    readonly property var ai: app.aiCompanion

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        PageHeader {
            title: "Gratitude journal"
            showBack: true
            Layout.fillWidth: true
            onBack: root.nav.popPage()
        }

        Flickable {
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentHeight: col.implicitHeight + 24
            clip: true

            ColumnLayout {
                id: col
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.margins: 16
                spacing: 14

                Card {
                    Layout.fillWidth: true
                    spacing: 10

                    Label {
                        text: app.gratitudePrompt
                        color: Theme.text; font.pixelSize: 15; font.italic: true
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 92
                        radius: 10
                        color: Theme.chip
                        border.color: Theme.border
                        clip: true

                        TextEdit {
                            id: gratitudeField
                            anchors.fill: parent
                            anchors.margins: 10
                            wrapMode: TextEdit.Wrap
                            verticalAlignment: TextEdit.AlignTop
                            color: Theme.text
                            font.pixelSize: 15
                            selectByMouse: true
                        }
                        Label {
                            anchors.top: parent.top
                            anchors.left: parent.left
                            anchors.margins: 10
                            visible: gratitudeField.text.length === 0
                            text: "Write your reflection…"
                            color: Theme.subtext
                            font.pixelSize: 15
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Button {
                            text: "🔄 New prompt"
                            flat: true
                            onClicked: app.newGratitudePrompt()
                        }
                        Button {
                            id: saveGratitudeBtn
                            text: "Save entry"
                            enabled: gratitudeField.text.trim().length > 0
                            Material.background: Theme.primary
                            Material.foreground: "white"
                            Layout.fillWidth: true
                            onClicked: {
                                if (app.addGratitude(gratitudeField.text)) {
                                    gratitudeField.text = "";
                                    savedLabel.visible = true;
                                }
                            }
                        }
                    }

                    Label {
                        id: savedLabel
                        visible: false
                        text: "Saved. You will find it below."
                        color: Theme.primary; font.pixelSize: 13
                    }

                    Repeater {
                        model: app.gratitudeEntries.slice(0, 3)
                        delegate: ColumnLayout {
                            id: gratItem
                            required property var modelData
                            Layout.fillWidth: true
                            spacing: 1
                            Label {
                                text: gratItem.modelData.dateLabel + " · " + gratItem.modelData.prompt
                                color: Theme.subtext; font.pixelSize: 12
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }
                            Label {
                                text: gratItem.modelData.response
                                color: Theme.text; font.pixelSize: 14
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }
                            Label {
                                visible: gratItem.modelData.reflection && gratItem.modelData.reflection.length > 0
                                text: "💬 " + gratItem.modelData.reflection
                                color: Theme.subtext; font.pixelSize: 13; font.italic: true
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }
                            Button {
                                text: root.ai.busy ? "Reflecting…" : "Reflect with AI"
                                flat: true
                                enabled: !root.ai.busy
                                onClicked: app.reflectGratitude(gratItem.modelData.id, gratItem.modelData.response)
                            }
                        }
                    }
                }
            }
        }
    }
}
