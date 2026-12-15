import MoodboostAndroid
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    id: root
    property var nav

    function bestSuffix(game, variant) {
        if (game === "minesweeper") {
            var ms = app.bestTimeMs("minesweeper", "beginner");
            return ms > 0 ? "   · best " + (ms / 1000).toFixed(1) + "s" : "";
        }
        if (game === "memory") {
            var ms2 = app.bestTimeMs("memory", "");
            return ms2 > 0 ? "   · best " + (ms2 / 1000).toFixed(1) + "s" : "";
        }
        var b = app.bestScoreFor(game, variant || "");
        return b > 0 ? "   · best " + b : "";
    }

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
                title: "Games"
                Layout.fillWidth: true
                Layout.leftMargin: -8
                Layout.rightMargin: -16
            }

            // ---- Games ----
            Card {
                Layout.fillWidth: true
                spacing: 4
                Label { text: "Mindful games"; color: Theme.text; font.pixelSize: 18; font.bold: true }
                Label {
                    text: "Short offline breaks. Scores stay on this phone."
                    color: Theme.subtext; font.pixelSize: 12
                }
                Repeater {
                    model: [
                        { "emoji": "🎮", "t": "Tic Tac Toe", "game": "tictactoe", "p": "TicTacToePage" },
                        { "emoji": "🃏", "t": "Memory Match", "game": "memory", "p": "MemoryPage" },
                        { "emoji": "🔢", "t": "2048", "game": "game2048", "p": "Game2048Page" },
                        { "emoji": "🐍", "t": "Snake", "game": "snake", "p": "SnakePage" },
                        { "emoji": "💣", "t": "Minesweeper", "game": "minesweeper", "p": "MinesweeperPage" },
                        { "emoji": "🧱", "t": "Tetris", "game": "tetris", "p": "TetrisPage" }
                    ]
                    delegate: ItemDelegate {
                        id: gameRow
                        required property var modelData
                        Layout.fillWidth: true
                        text: {
                            var rev = app.gameStatsRevision;
                            return gameRow.modelData.emoji + "  " + gameRow.modelData.t
                                   + root.bestSuffix(gameRow.modelData.game, "");
                        }
                        font.pixelSize: 15
                        onClicked: root.nav.pushPage(gameRow.modelData.p)
                    }
                }
            
                ItemDelegate {
                    Layout.fillWidth: true
                    text: "🫁  Breathe with me"
                    font.pixelSize: 15
                    onClicked: root.nav.pushPage("BreathingPage")
                }
                                ItemDelegate {
                    Layout.fillWidth: true
                    text: "🌿  Gratitude journal"
                    font.pixelSize: 15
                    onClicked: root.nav.pushPage("GratitudePage")
                }
                }

            // ---- Achievements (desktop Games tab parity) ----
            Card {
                Layout.fillWidth: true
                spacing: 8
                Label { text: "Achievements"; color: Theme.text; font.pixelSize: 18; font.bold: true }
                Label {
                    text: app.achievements.length + " of 15 unlocked. Streaks, games and clear times earn badges that stay in your vault."
                    color: Theme.subtext; font.pixelSize: 12; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                Button {
                    text: "View achievements"
                    Material.background: Theme.primary
                    Material.foreground: "white"
                    Layout.fillWidth: true
                    onClicked: root.nav.pushPage("AchievementsPage")
                }
            }


        }
    }
}
