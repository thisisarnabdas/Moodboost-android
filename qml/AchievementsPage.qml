import MoodboostAndroid
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Desktop Games > Achievements parity: all 15 definitions, locked or
// unlocked with the unlock date. Data comes from app.achievements
// (the vault's achievements table, enriched in AppController).
Item {
    id: root
    property var nav

    readonly property var definitions: [
        { "id": "streak_3", "emoji": "🔥", "title": "3-Day Spark", "description": "Log your mood for 3 consecutive days." },
        { "id": "streak_7", "emoji": "🌟", "title": "Week of Reflection", "description": "Log your mood for 7 consecutive days." },
        { "id": "streak_14", "emoji": "💪", "title": "Two-Week Habit", "description": "Log your mood for 14 consecutive days." },
        { "id": "streak_30", "emoji": "🏆", "title": "30-Day Dedication", "description": "Log your mood for 30 consecutive days." },
        { "id": "streak_60", "emoji": "💎", "title": "60-Day Steadfast", "description": "Log your mood for 60 consecutive days." },
        { "id": "streak_100", "emoji": "👑", "title": "Century Club", "description": "Log your mood for 100 consecutive days." },
        { "id": "streak_365", "emoji": "🌈", "title": "Full Year of Mindfulness", "description": "Log your mood for 365 consecutive days." },
        { "id": "snake_100", "emoji": "🐍", "title": "Snake Charmer", "description": "Score 100 or more points in Snake." },
        { "id": "snake_500", "emoji": "🐉", "title": "Serpent Master", "description": "Score 500 or more points in Snake." },
        { "id": "ttt_hard_win", "emoji": "⭕", "title": "Grand Tactician", "description": "Win a game of Tic-Tac-Toe on Hard difficulty." },
        { "id": "memory_fast", "emoji": "🧠", "title": "Sharp Mind", "description": "Complete Memory Match in record time." },
        { "id": "2048_512", "emoji": "🔢", "title": "Rising Powers", "description": "Reach the 512 tile in 2048." },
        { "id": "2048_2048", "emoji": "🎯", "title": "2048 Champion", "description": "Reach the 2048 tile in 2048." },
        { "id": "minesweeper_win", "emoji": "🚩", "title": "Mine Clearer", "description": "Clear a Minesweeper board." },
        { "id": "tetris_1000", "emoji": "🧱", "title": "Block Architect", "description": "Score 1,000 or more points in Tetris." }
    ]

    function recordFor(id) {
        for (var i = 0; i < app.achievements.length; ++i) {
            if (app.achievements[i].id === id) {
                return app.achievements[i];
            }
        }
        return null;
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        PageHeader {
            title: "Achievements"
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
                spacing: 10

                Card {
                    Layout.fillWidth: true
                    spacing: 4
                    Label {
                        text: app.achievements.length + " of " + root.definitions.length + " unlocked"
                        color: Theme.text; font.pixelSize: 18; font.bold: true
                    }
                    Label {
                        text: "Badges are earned automatically and stored only in your encrypted vault, just like on desktop."
                        color: Theme.subtext; font.pixelSize: 12; wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                }

                Repeater {
                    model: root.definitions
                    delegate: Card {
                        id: achCard
                        required property var modelData
                        readonly property var record: root.recordFor(achCard.modelData.id)
                        readonly property bool unlocked: record !== null
                        Layout.fillWidth: true
                        spacing: 2
                        opacity: achCard.unlocked ? 1.0 : 0.75

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 10
                            Text {
                                text: achCard.unlocked ? achCard.modelData.emoji : "🔒"
                                font.pixelSize: 22
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 1
                                Label {
                                    text: achCard.modelData.title
                                    color: Theme.text; font.pixelSize: 15; font.bold: true
                                    wrapMode: Text.Wrap
                                    Layout.fillWidth: true
                                }
                                Label {
                                    text: achCard.modelData.description
                                    color: Theme.subtext; font.pixelSize: 12; wrapMode: Text.Wrap
                                    Layout.fillWidth: true
                                }
                            }
                            Label {
                                text: achCard.unlocked
                                      ? "Unlocked " + achCard.record.dateLabel
                                      : "Locked"
                                color: achCard.unlocked ? Theme.primary : Theme.subtext
                                font.pixelSize: 12; font.bold: true
                                horizontalAlignment: Text.AlignRight
                            }
                        }
                    }
                }
            }
        }
    }
}
