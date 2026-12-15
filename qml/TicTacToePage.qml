import MoodboostAndroid
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    id: root
    property var nav
    property var board: ["", "", "", "", "", "", "", "", ""]
    property bool gameOver: false
    property bool playerTurn: true
    property string status: "Your turn (X)"
    property string difficulty: "medium"
    property int wins: 0
    property int losses: 0
    property int draws: 0

    readonly property var lines: [
        [0, 1, 2], [3, 4, 5], [6, 7, 8],
        [0, 3, 6], [1, 4, 7], [2, 5, 8],
        [0, 4, 8], [2, 4, 6]
    ]

    function difficultyLabel() {
        if (difficulty === "easy") return "Easy";
        if (difficulty === "hard") return "Hard";
        return "Medium";
    }

    function loadRecord() {
        var rec = app.matchRecord("tictactoe", root.difficulty);
        wins = rec.wins || 0;
        losses = rec.losses || 0;
        draws = rec.draws || 0;
    }

    function winnerOn(b) {
        for (var i = 0; i < lines.length; ++i) {
            var l = lines[i];
            if (b[l[0]] !== "" && b[l[0]] === b[l[1]] && b[l[1]] === b[l[2]]) {
                return b[l[0]];
            }
        }
        return "";
    }

    function winnerOf() { return winnerOn(board); }

    function isFullOn(b) {
        for (var i = 0; i < b.length; ++i) {
            if (b[i] === "") {
                return false;
            }
        }
        return true;
    }

    function isFull() { return isFullOn(board); }

    function refresh() {
        var b = board.slice();
        board = [];
        board = b;
    }

    function finishIfNeeded() {
        var w = winnerOf();
        if (w === "X") {
            gameOver = true;
            wins++;
            app.recordOutcome("tictactoe", 1, difficulty);
            status = "You win! 🎉";
            if (difficulty === "hard" && app.unlockAchievement("ttt_hard_win")) {
                status += " 🏅 Grand Tactician unlocked!";
            }
            return true;
        }
        if (w === "O") {
            gameOver = true;
            losses++;
            app.recordOutcome("tictactoe", -1, difficulty);
            status = "Computer wins. Try again.";
            return true;
        }
        if (isFull()) {
            gameOver = true;
            draws++;
            app.recordOutcome("tictactoe", 0, difficulty);
            status = "It's a draw 🤝";
            return true;
        }
        return false;
    }

    // Minimax for O (computer), mirrors desktop computeBestMoveMinimax.
    function minimax(b, depth, isMax) {
        var w = winnerOn(b);
        if (w === "O") return 10 - depth;
        if (w === "X") return depth - 10;
        if (isFullOn(b)) return 0;

        if (isMax) {
            var bestMax = -1000;
            for (var i = 0; i < 9; ++i) {
                if (b[i] === "") {
                    b[i] = "O";
                    bestMax = Math.max(bestMax, minimax(b, depth + 1, false));
                    b[i] = "";
                }
            }
            return bestMax;
        }
        var bestMin = 1000;
        for (var j = 0; j < 9; ++j) {
            if (b[j] === "") {
                b[j] = "X";
                bestMin = Math.min(bestMin, minimax(b, depth + 1, true));
                b[j] = "";
            }
        }
        return bestMin;
    }

    function bestMove() {
        var b = board.slice();
        var bestScore = -1000;
        var move = -1;
        for (var i = 0; i < 9; ++i) {
            if (b[i] === "") {
                b[i] = "O";
                var s = minimax(b, 0, false);
                b[i] = "";
                if (s > bestScore) {
                    bestScore = s;
                    move = i;
                }
            }
        }
        return move;
    }

    function randomMove() {
        var empty = [];
        for (var i = 0; i < board.length; ++i) {
            if (board[i] === "") {
                empty.push(i);
            }
        }
        if (empty.length === 0) {
            return -1;
        }
        return empty[Math.floor(Math.random() * empty.length)];
    }

    function computerMove() {
        if (gameOver) {
            return;
        }
        var move = -1;
        if (difficulty === "easy") {
            move = randomMove();
        } else if (difficulty === "medium") {
            move = Math.random() < 0.6 ? bestMove() : randomMove();
        } else {
            move = bestMove();
        }
        if (move < 0) {
            move = randomMove();
        }
        if (move < 0) {
            return;
        }
        board[move] = "O";
        refresh();
        if (!finishIfNeeded()) {
            playerTurn = true;
            status = "Your turn (X)";
        }
    }

    function tapCell(idx) {
        if (gameOver || !playerTurn || board[idx] !== "") {
            return;
        }
        board[idx] = "X";
        refresh();
        if (finishIfNeeded()) {
            return;
        }
        playerTurn = false;
        status = "Computer thinking…";
        aiTimer.start();
    }

    function newGame() {
        board = ["", "", "", "", "", "", "", "", ""];
        gameOver = false;
        playerTurn = true;
        status = "Your turn (X)";
    }

    function setDifficulty(d) {
        if (root.difficulty === d) {
            return;
        }
        root.difficulty = d;
        loadRecord();
        newGame();
    }

    Timer {
        id: aiTimer
        interval: 380
        repeat: false
        onTriggered: root.computerMove()
    }

    Component.onCompleted: loadRecord()

    ColumnLayout {
        anchors.fill: parent
        spacing: 12

        PageHeader {
            title: "Tic Tac Toe"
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
                spacing: 8
                Label { text: "Difficulty:"; color: Theme.text; font.pixelSize: 14 }
                Repeater {
                    model: [
                        { "v": "easy", "t": "Easy" },
                        { "v": "medium", "t": "Medium" },
                        { "v": "hard", "t": "Hard" }
                    ]
                    delegate: Button {
                        id: diffBtn
                        required property var modelData
                        text: diffBtn.modelData.t
                        flat: root.difficulty !== diffBtn.modelData.v
                        Material.background: root.difficulty === diffBtn.modelData.v ? Theme.primary : Theme.chip
                        Material.foreground: root.difficulty === diffBtn.modelData.v ? "white" : Theme.text
                        Layout.fillWidth: true
                        onClicked: root.setDifficulty(diffBtn.modelData.v)
                    }
                }
            }

            Label {
                text: root.status
                color: Theme.text; font.pixelSize: 19; font.bold: true
                Layout.alignment: Qt.AlignHCenter
            }
            Label {
                text: "Record (" + root.difficultyLabel() + "): " + root.wins + " W  ·  " + root.draws + " D  ·  " + root.losses + " L"
                color: Theme.subtext; font.pixelSize: 14
                Layout.alignment: Qt.AlignHCenter
            }

            GridLayout {
                columns: 3
                columnSpacing: 10
                rowSpacing: 10
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignHCenter

                Repeater {
                    model: 9
                    delegate: Rectangle {
                        id: cell
                        required property int index
                        readonly property string mark: root.board[index] || ""
                        Layout.preferredWidth: Math.min(root.width - 64, 320) / 3 - 8
                        Layout.preferredHeight: Layout.preferredWidth
                        radius: 16
                        color: cell.mark === "X" ? Theme.primarySoft : Theme.card
                        border.color: Theme.border
                        border.width: 1
                        Text {
                            anchors.centerIn: parent
                            text: cell.mark
                            color: cell.mark === "X" ? Theme.primary : Theme.accent
                            font.pixelSize: 44
                            font.bold: true
                        }
                        MouseArea {
                            anchors.fill: parent
                            onClicked: root.tapCell(cell.index)
                        }
                    }
                }
            }

            Button {
                text: "New game"
                Material.background: Theme.primary
                Material.foreground: "white"
                Layout.alignment: Qt.AlignHCenter
                Layout.preferredWidth: 200
                onClicked: root.newGame()
            }
        }
        Item { Layout.fillHeight: true }
    }
}
