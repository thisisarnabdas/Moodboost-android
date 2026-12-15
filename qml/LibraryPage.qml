import MoodboostAndroid
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    id: root
    property var nav

    function thumbEmoji(mediaType) {
        var mt = ("" + mediaType).toLowerCase();
        if (mt === "texts") return "📖";
        if (mt === "movies") return "🎬";
        if (mt === "audio") return "🎧";
        return "✨";
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 10

        PageHeader {
            title: "Library"
            showBack: true
            Layout.fillWidth: true
            onBack: root.nav.popPage()
        }

        ColumnLayout {
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.fillWidth: true
            spacing: 8

            Label {
                text: "Free books, talks and audio from archive.org, matched to how you feel. Opens in your browser."
                color: Theme.subtext; font.pixelSize: 13; wrapMode: Text.Wrap
                Layout.fillWidth: true
            }

            Button {
                text: app.todayMoodKey.length > 0 ? "✨ Match my mood today" : "✨ Surprise me (wellness picks)"
                Layout.fillWidth: true
                Material.background: Theme.primary
                Material.foreground: "white"
                onClicked: app.searchLibrary("", app.todayMoodKey)
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                TextField {
                    id: searchField
                    Layout.fillWidth: true
                    placeholderText: "Search books, poetry, talks…"
                    onAccepted: searchBtn.clicked()
                }
                Button {
                    id: searchBtn
                    text: "Search"
                    enabled: searchField.text.trim().length > 0 && !app.libraryBusy
                    Material.background: Theme.primary
                    Material.foreground: "white"
                    onClicked: app.searchLibrary(searchField.text, "")
                }
            }

            Flow {
                Layout.fillWidth: true
                spacing: 8
                Repeater {
                    model: [
                        { "t": "Calm me", "m": "anxious" },
                        { "t": "Comfort", "m": "sad" },
                        { "t": "Sleep", "m": "tired" },
                        { "t": "Focus", "m": "neutral" },
                        { "t": "Unbored", "m": "bored" }
                    ]
                    delegate: Button {
                        id: chipBtn
                        required property var modelData
                        text: chipBtn.modelData.t
                        flat: true
                        Material.background: Theme.chip
                        onClicked: app.searchLibrary("", chipBtn.modelData.m)
                    }
                }
            }

            RowLayout {
                visible: app.libraryBusy
                Layout.fillWidth: true
                spacing: 10
                BusyIndicator {
                    running: app.libraryBusy
                }
                Label { text: "Searching archive.org…"; color: Theme.subtext; font.pixelSize: 13 }
            }

            Label {
                visible: !app.libraryBusy && app.libraryError.length > 0
                text: app.libraryError
                color: Theme.danger; font.pixelSize: 13; wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
        }

        ListView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.bottomMargin: 16
            spacing: 10
            clip: true
            model: app.libraryItems

            delegate: Card {
                id: libCard
                required property var modelData
                width: ListView.view.width - 32
                spacing: 4

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 10
                    Rectangle {
                        Layout.preferredWidth: 76
                        Layout.preferredHeight: 76
                        radius: 10
                        color: Theme.chip
                        border.color: Theme.border
                        border.width: 1
                        clip: true
                        Text {
                            anchors.centerIn: parent
                            text: root.thumbEmoji(libCard.modelData.mediaType)
                            font.pixelSize: 30
                        }
                        Image {
                            anchors.fill: parent
                            anchors.margins: 1
                            source: libCard.modelData.thumbnail !== undefined ? libCard.modelData.thumbnail : ""
                            fillMode: Image.PreserveAspectCrop
                            asynchronous: true
                            visible: status === Image.Ready
                        }
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 4
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Label {
                                text: libCard.modelData.title
                                color: Theme.text; font.pixelSize: 15; font.bold: true
                                wrapMode: Text.Wrap; Layout.fillWidth: true
                            }
                            Rectangle {
                                visible: libCard.modelData.mediaType.length > 0
                                implicitWidth: typeLabel.implicitWidth + 16
                                implicitHeight: 24
                                radius: 12
                                color: Theme.primarySoft
                                Text {
                                    id: typeLabel
                                    anchors.centerIn: parent
                                    text: libCard.modelData.mediaType
                                    color: Theme.text; font.pixelSize: 11
                                }
                            }
                        }
                        Label {
                            visible: libCard.modelData.description.length > 0
                            text: libCard.modelData.description
                            color: Theme.subtext; font.pixelSize: 13
                            wrapMode: Text.Wrap; Layout.fillWidth: true
                            maximumLineCount: 3
                            elide: Text.ElideRight
                        }
                    }
                }
                Button {
                    text: "Open on archive.org ›"
                    flat: true
                    onClicked: app.openUrl(libCard.modelData.url)
                }
            }

            Label {
                anchors.centerIn: parent
                visible: app.libraryItems.length === 0 && !app.libraryBusy
                width: parent.width - 48
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: "Nothing here yet 📚\nTap “Match my mood today” or search for something gentle."
                color: Theme.subtext; font.pixelSize: 15
            }
        }
    }
}
