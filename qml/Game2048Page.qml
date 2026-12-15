import MoodboostAndroid
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    id: root
    property var nav
    property var board: []
    property var shownBoard: []
    property int score: 0
    property bool over: false
    property bool won: false
    property var prevBoard: []
    property int prevScore: 0
    property bool hasUndo: false
    property string status: "Swipe or tap the arrows to merge tiles."

    function tileColor(v) {
        switch (v) {
        case 2: return Theme.dark ? "#2A323B" : "#EFE9DE";
        case 4: return Theme.dark ? "#3A2E1F" : "#FDE68A";
        case 8: return "#F59E0B";
        case 16: return "#F97316";
        case 32: return "#EF4444";
        case 64: return "#DC2626";
        case 128: return "#0F766E";
        case 256: return "#115E59";
        case 512: return "#0D9488";
        case 1024: return "#14B8A6";
        case 2048: return "#FACC15";
        default: return Theme.primary;
        }
    }

    function tileTextColor(v) {
        return (v === 2 || v === 4 || v === 2048) ? (v === 2048 ? "#713F12" : Theme.text) : "white";
    }

    function emptyIndices() {
        var out = [];
        for (var i = 0; i < board.length; ++i) {
            if (board[i] === 0) {
                out.push(i);
            }
        }
        return out;
    }

    function addRandom() {
        var empty = emptyIndices();
        if (empty.length === 0) {
            return;
        }
        var idx = empty[Math.floor(Math.random() * empty.length)];
        board[idx] = Math.random() < 0.9 ? 2 : 4;
    }

    function lineIndices(dir, n) {
        // Returns 4 lines (arrays of 4 board indices) in movement order.
        var lines = [];
        var r, c, line;
        for (n = 0; n < 4; ++n) {
            line = [];
            for (var k = 0; k < 4; ++k) {
                if (dir === "left") {
                    line.push(n * 4 + k);
                } else if (dir === "right") {
                    line.push(n * 4 + (3 - k));
                } else if (dir === "up") {
                    line.push(k * 4 + n);
                } else { // down
                    line.push((3 - k) * 4 + n);
                }
            }
            lines.push(line);
        }
        return lines;
    }

    function canMove() {
        if (emptyIndices().length > 0) {
            return true;
        }
        for (var r = 0; r < 4; ++r) {
            for (var c = 0; c < 4; ++c) {
                var v = board[r * 4 + c];
                if (c < 3 && board[r * 4 + c + 1] === v) {
                    return true;
                }
                if (r < 3 && board[(r + 1) * 4 + c] === v) {
                    return true;
                }
            }
        }
        return false;
    }

    function move(dir) {
        if (over || board.length !== 16) {
            return;
        }
        var snapshot = board.slice();
        var snapshotScore = score;
        var changed = false;
        var gain = 0;
        var lines = lineIndices(dir, 0);
        for (var li = 0; li < lines.length; ++li) {
            var idxs = lines[li];
            var vals = [];
            for (var k = 0; k < 4; ++k) {
                vals.push(board[idxs[k]]);
            }
            var compact = vals.filter(function (x) { return x !== 0; });
            var merged = [];
            for (var i = 0; i < compact.length; ++i) {
                if (i + 1 < compact.length && compact[i] === compact[i + 1]) {
                    var doubled = compact[i] * 2;
                    merged.push(doubled);
                    gain += doubled;
                    if (doubled >= 512 && app.unlockAchievement("2048_512")) {
                        status = "🏅 Rising Powers unlocked! You reached the " + doubled + " tile.";
                    }
                    if (doubled >= 2048 && app.unlockAchievement("2048_2048")) {
                        status = "🏅 2048 Champion unlocked! You reached the " + doubled + " tile. 🎉";
                    }
                    if (doubled === 2048 && !won) {
                        won = true;
                        if (status.indexOf("2048 Champion") < 0) {
                            status = "You reached 2048! 🎉 Keep going for a higher score.";
                        }
                    }
                    i++;
                } else {
                    merged.push(compact[i]);
                }
            }
            while (merged.length < 4) {
                merged.push(0);
            }
            for (var j = 0; j < 4; ++j) {
                if (board[idxs[j]] !== merged[j]) {
                    changed = true;
                }
                board[idxs[j]] = merged[j];
            }
        }
        if (!changed) {
            return;
        }
        prevBoard = snapshot;
        prevScore = snapshotScore;
        hasUndo = true;
        score += gain;
        addRandom();
        shownBoard = board.slice();
        if (score > app.bestScore("game2048")) {
            app.submitScore("game2048", score);
        }
        if (!canMove()) {
            over = true;
            status = "No moves left. Final score " + score + ".";
        }
    }

    function undo() {
        if (!hasUndo || prevBoard.length !== 16) {
            return;
        }
        board = prevBoard.slice();
        score = prevScore;
        over = false;
        hasUndo = false;
        shownBoard = board.slice();
        status = "Undone. One step back, no harm done.";
    }

    function newGame() {
        board = [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0];
        score = 0;
        over = false;
        won = false;
        hasUndo = false;
        status = "Swipe or tap the arrows to merge tiles.";
        addRandom();
        addRandom();
        shownBoard = board.slice();
    }

    Component.onCompleted: newGame()

    ColumnLayout {
        anchors.fill: parent
        spacing: 12

        PageHeader {
            title: "2048"
            showBack: true
            Layout.fillWidth: true
            onBack: root.nav.popPage()
        }

        ColumnLayout {
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.fillWidth: true
            spacing: 12

            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                Card {
                    Layout.fillWidth: true
                    spacing: 1
                    Label { text: "SCORE"; color: Theme.subtext; font.pixelSize: 11; Layout.alignment: Qt.AlignHCenter }
                    Label {
                        text: "" + root.score
                        color: Theme.text; font.pixelSize: 22; font.bold: true
                        Layout.alignment: Qt.AlignHCenter
                    }
                }
                Card {
                    Layout.fillWidth: true
                    spacing: 1
                    Label { text: "BEST"; color: Theme.subtext; font.pixelSize: 11; Layout.alignment: Qt.AlignHCenter }
                    Label {
                        text: "" + Math.max(app.bestScore("game2048"), root.score)
                        color: Theme.text; font.pixelSize: 22; font.bold: true
                        Layout.alignment: Qt.AlignHCenter
                    }
                }
            }

            Label {
                text: root.status
                color: Theme.subtext; font.pixelSize: 13
                wrapMode: Text.Wrap; Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
            }

            Rectangle {
                id: boardRect
                Layout.fillWidth: true
                Layout.preferredHeight: width
                radius: 16
                color: Theme.border

                GridLayout {
                    anchors.fill: parent
                    anchors.margins: 10
                    columns: 4
                    columnSpacing: 10
                    rowSpacing: 10

                    Repeater {
                        model: root.shownBoard
                        delegate: Rectangle {
                            id: tile
                            required property int index
                            required property int modelData
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            radius: 10
                            color: root.tileColor(tile.modelData)
                            opacity: tile.modelData === 0 ? 0.0 : 1.0
                            Text {
                                anchors.centerIn: parent
                                visible: tile.modelData > 0
                                text: "" + tile.modelData
                                color: root.tileTextColor(tile.modelData)
                                font.pixelSize: tile.modelData < 100 ? 30 : (tile.modelData < 1000 ? 24 : 19)
                                font.bold: true
                            }
                        }
                    }
                }

                MouseArea {
                    anchors.fill: parent
                    property real startX: 0
                    property real startY: 0
                    onPressed: function (mouse) {
                        startX = mouse.x;
                        startY = mouse.y;
                        root.forceActiveFocus();
                    }
                    onReleased: function (mouse) {
                        var dx = mouse.x - startX;
                        var dy = mouse.y - startY;
                        if (Math.max(Math.abs(dx), Math.abs(dy)) < 24) {
                            return;
                        }
                        if (Math.abs(dx) > Math.abs(dy)) {
                            root.move(dx > 0 ? "right" : "left");
                        } else {
                            root.move(dy > 0 ? "down" : "up");
                        }
                    }
                }
            }

            // D-pad (reliable on touch screens, same as Snake)
            ColumnLayout {
                Layout.alignment: Qt.AlignHCenter
                spacing: 6
                Button {
                    text: "▲"
                    Layout.alignment: Qt.AlignHCenter
                    Layout.preferredWidth: 76
                    Layout.preferredHeight: 52
                    onClicked: root.move("up")
                }
                RowLayout {
                    spacing: 6
                    Button {
                        text: "◀"
                        Layout.preferredWidth: 76
                        Layout.preferredHeight: 52
                        onClicked: root.move("left")
                    }
                    Button {
                        text: "▼"
                        Layout.preferredWidth: 76
                        Layout.preferredHeight: 52
                        onClicked: root.move("down")
                    }
                    Button {
                        text: "▶"
                        Layout.preferredWidth: 76
                        Layout.preferredHeight: 52
                        onClicked: root.move("right")
                    }
                }
            }

            RowLayout {
                Layout.alignment: Qt.AlignHCenter
                spacing: 10
                Button {
                    text: "Undo"
                    flat: true
                    enabled: root.hasUndo
                    onClicked: root.undo()
                }
                Button {
                    text: "New game"
                    Material.background: Theme.primary
                    Material.foreground: "white"
                    Layout.preferredWidth: 200
                    onClicked: root.newGame()
                }
            }
        }
        Item { Layout.fillHeight: true }
    }

    focus: true
    Keys.onLeftPressed: root.move("left")
    Keys.onRightPressed: root.move("right")
    Keys.onUpPressed: root.move("up")
    Keys.onDownPressed: root.move("down")
}
