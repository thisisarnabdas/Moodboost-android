import MoodboostAndroid
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Desktop TetrisWidget parity: 10x20 board, SRS rotation with wall
// kicks, line scoring [0,100,300,500,800] x level, level every 10
// lines, soft drop +1/cell, hard drop +2/cell, gravity by level with
// mood tuning, next-piece preview, best score and tetris_1000.
Item {
    id: root
    property var nav
    focus: true

    readonly property int cols: 10
    readonly property int rows: 20

    property var board: []
    property var shownBoard: []
    property int activeType: 1
    property int nextType: 2
    property int rotation: 0
    property int posX: 3
    property int posY: 0
    property int score: 0
    property int linesCleared: 0
    property int level: 1
    property bool gameOver: false
    property bool running: false
    property int lastRecorded: 0
    property string status: "Tap Start. Left/right move, tap the board or use rotate to spin a piece."

    readonly property var shapes: {
        1: [
            [[0,1],[1,1],[2,1],[3,1]],
            [[2,0],[2,1],[2,2],[2,3]],
            [[0,2],[1,2],[2,2],[3,2]],
            [[1,0],[1,1],[1,2],[1,3]]
        ],
        2: [
            [[1,0],[2,0],[1,1],[2,1]],
            [[1,0],[2,0],[1,1],[2,1]],
            [[1,0],[2,0],[1,1],[2,1]],
            [[1,0],[2,0],[1,1],[2,1]]
        ],
        3: [
            [[1,0],[0,1],[1,1],[2,1]],
            [[1,0],[1,1],[2,1],[1,2]],
            [[0,1],[1,1],[2,1],[1,2]],
            [[1,0],[0,1],[1,1],[1,2]]
        ],
        4: [
            [[1,0],[2,0],[0,1],[1,1]],
            [[1,0],[1,1],[2,1],[2,2]],
            [[1,1],[2,1],[0,2],[1,2]],
            [[0,0],[0,1],[1,1],[1,2]]
        ],
        5: [
            [[0,0],[1,0],[1,1],[2,1]],
            [[2,0],[1,1],[2,1],[1,2]],
            [[0,1],[1,1],[1,2],[2,2]],
            [[1,0],[0,1],[1,1],[0,2]]
        ],
        6: [
            [[0,0],[0,1],[1,1],[2,1]],
            [[1,0],[2,0],[1,1],[1,2]],
            [[0,1],[1,1],[2,1],[2,2]],
            [[1,0],[1,1],[0,2],[1,2]]
        ],
        7: [
            [[2,0],[0,1],[1,1],[2,1]],
            [[1,0],[1,1],[1,2],[2,2]],
            [[0,1],[1,1],[2,1],[0,2]],
            [[0,0],[1,0],[1,1],[1,2]]
        ]
    }

    readonly property var linePoints: [0, 100, 300, 500, 800]

    function shapeBlocks(type, rot) {
        var r = ((rot % 4) + 4) % 4;
        return shapes[type][r];
    }

    function pieceColor(type) {
        var key = app.moodEntries.length > 0 ? app.moodEntries[0].moodKey : app.todayMoodKey;
        var calm = (key === "anxious" || key === "stressed");
        if (calm) {
            switch (type) {
            case 1: return "#5EEAD4";
            case 2: return "#FDE68A";
            case 3: return "#C4B5FD";
            case 4: return "#86EFAC";
            case 5: return "#FCA5A5";
            case 6: return "#93C5FD";
            default: return "#FDBA74";
            }
        }
        switch (type) {
        case 1: return "#06B6D4";
        case 2: return "#EAB308";
        case 3: return "#A855F7";
        case 4: return "#22C55E";
        case 5: return "#EF4444";
        case 6: return "#3B82F6";
        default: return "#F97316";
        }
    }

    function speedMultiplier() {
        var key = app.moodEntries.length > 0 ? app.moodEntries[0].moodKey : app.todayMoodKey;
        if (key === "anxious" || key === "stressed") return 0.80;
        if (key === "bored") return 1.15;
        return 1.0;
    }

    function gravityInterval() {
        var base = Math.max(100, 650 - (root.level - 1) * 55);
        var scaled = Math.round(base / speedMultiplier());
        return Math.max(70, Math.min(1000, scaled));
    }

    function randomType() {
        return 1 + Math.floor(Math.random() * 7);
    }

    function collides(type, rot, px, py) {
        var blocks = shapeBlocks(type, rot);
        for (var i = 0; i < blocks.length; ++i) {
            var gx = px + blocks[i][0];
            var gy = py + blocks[i][1];
            if (gx < 0 || gx >= cols || gy < 0 || gy >= rows) {
                return true;
            }
            if (gy >= 0 && board[gy * cols + gx] !== 0) {
                return true;
            }
        }
        return false;
    }

    function kicksFor(type, fromRot, toRot) {
        if (type === 2) return [[0, 0]];
        if (type === 1) {
            if ((fromRot === 0 && toRot === 1) || (fromRot === 3 && toRot === 2)) {
                return [[0,0],[-2,0],[1,0],[-2,1],[1,-2]];
            }
            if ((fromRot === 1 && toRot === 0) || (fromRot === 2 && toRot === 3)) {
                return [[0,0],[2,0],[-1,0],[2,-1],[-1,2]];
            }
            if ((fromRot === 1 && toRot === 2) || (fromRot === 0 && toRot === 3)) {
                return [[0,0],[-1,0],[2,0],[-1,-2],[2,1]];
            }
            if ((fromRot === 2 && toRot === 1) || (fromRot === 3 && toRot === 0)) {
                return [[0,0],[1,0],[-2,0],[1,2],[-2,-1]];
            }
            return [[0, 0]];
        }
        if ((fromRot === 0 && toRot === 1) || (fromRot === 2 && toRot === 1)) {
            return [[0,0],[-1,0],[-1,-1],[0,2],[-1,2]];
        }
        if ((fromRot === 1 && toRot === 0) || (fromRot === 1 && toRot === 2)) {
            return [[0,0],[1,0],[1,1],[0,-2],[1,-2]];
        }
        if ((fromRot === 2 && toRot === 3) || (fromRot === 0 && toRot === 3)) {
            return [[0,0],[1,0],[1,-1],[0,2],[1,2]];
        }
        if ((fromRot === 3 && toRot === 2) || (fromRot === 3 && toRot === 0)) {
            return [[0,0],[-1,0],[-1,1],[0,-2],[-1,-2]];
        }
        return [[0, 0]];
    }

    function tryMove(dx, dy) {
        if (gameOver) return false;
        if (!collides(activeType, rotation, posX + dx, posY + dy)) {
            posX += dx;
            posY += dy;
            return true;
        }
        return false;
    }

    function tryRotate(dir) {
        if (gameOver) return false;
        var step = dir >= 0 ? 1 : 3;
        var nextRot = (rotation + step) % 4;
        var kicks = kicksFor(activeType, rotation, nextRot);
        for (var i = 0; i < kicks.length; ++i) {
            var nx = posX + kicks[i][0];
            var ny = posY + kicks[i][1];
            if (!collides(activeType, nextRot, nx, ny)) {
                posX = nx;
                posY = ny;
                rotation = nextRot;
                return true;
            }
        }
        return false;
    }

    function ghostY() {
        var gy = posY;
        while (!collides(activeType, rotation, posX, gy + 1)) {
            gy++;
        }
        return gy;
    }

    function lockAndClearLines() {
        var blocks = shapeBlocks(activeType, rotation);
        for (var i = 0; i < blocks.length; ++i) {
            var gx = posX + blocks[i][0];
            var gy = posY + blocks[i][1];
            if (gx >= 0 && gx < cols && gy >= 0 && gy < rows) {
                board[gy * cols + gx] = activeType;
            }
        }

        var cleared = 0;
        var writeRow = rows - 1;
        var compacted = [];
        var r;
        for (r = 0; r < cols * rows; ++r) compacted.push(0);
        for (r = rows - 1; r >= 0; --r) {
            var full = true;
            for (var c = 0; c < cols; ++c) {
                if (board[r * cols + c] === 0) { full = false; break; }
            }
            if (full) {
                cleared++;
            } else {
                for (var cc = 0; cc < cols; ++cc) {
                    compacted[writeRow * cols + cc] = board[r * cols + cc];
                }
                writeRow--;
            }
        }
        board = compacted;

        if (cleared > 0) {
            score += linePoints[Math.min(cleared, 4)] * level;
            linesCleared += cleared;
            level = 1 + Math.floor(linesCleared / 10);
        }

        activeType = nextType;
        nextType = randomType();
        rotation = 0;
        posX = 3;
        posY = 0;
        if (collides(activeType, rotation, posX, posY)) {
            gameOver = true;
            running = false;
        }
        return cleared;
    }

    function syncScore() {
        if (score >= 1000 && app.unlockAchievement("tetris_1000")) {
            status = "🏅 Block Architect unlocked! Score " + score + ".";
        }
        if (score > lastRecorded) {
            app.submitScore("tetris", score);
            lastRecorded = score;
        }
    }

    function afterLock(cleared) {
        syncScore();
        if (gameOver) {
            status = "Game over. Score: " + score + ". Tap Play again.";
        } else if (cleared > 0 && status.indexOf("Block Architect") < 0) {
            status = "Cleared " + cleared + (cleared === 1 ? " line" : " lines") + ".";
        }
        refreshAll();
    }

    function hardDrop() {
        if (!running || gameOver) return;
        while (tryMove(0, 1)) {
            score += 2;
        }
        var cleared = lockAndClearLines();
        afterLock(cleared);
    }

    function softDrop() {
        if (!running || gameOver) return;
        if (tryMove(0, 1)) {
            score += 1;
            syncScore();
        } else {
            var cleared = lockAndClearLines();
            afterLock(cleared);
            return;
        }
        refreshAll();
    }

    function moveLeft() {
        if (!running || gameOver) return;
        tryMove(-1, 0);
        refreshAll();
    }

    function moveRight() {
        if (!running || gameOver) return;
        tryMove(1, 0);
        refreshAll();
    }

    function rotate(dir) {
        if (!running || gameOver) return;
        tryRotate(dir);
        refreshAll();
    }

    function gravityTick() {
        if (!running || gameOver) return;
        if (!tryMove(0, 1)) {
            var cleared = lockAndClearLines();
            afterLock(cleared);
            return;
        }
        refreshAll();
    }

    function refreshAll() {
        shownBoard = board.slice();
        boardCanvas.requestPaint();
        nextCanvas.requestPaint();
    }

    function resetGame() {
        board = [];
        for (var i = 0; i < cols * rows; ++i) board.push(0);
        score = 0;
        linesCleared = 0;
        level = 1;
        gameOver = false;
        running = false;
        lastRecorded = 0;
        activeType = randomType();
        nextType = randomType();
        rotation = 0;
        posX = 3;
        posY = 0;
        status = "Tap Start. Left/right move, tap the board or use rotate to spin a piece.";
        refreshAll();
    }

    function toggleRun() {
        if (gameOver) {
            resetGame();
            running = true;
            status = "Go. Stack blocks and clear lines.";
            forceActiveFocus();
            refreshAll();
            return;
        }
        running = !running;
        if (running) {
            forceActiveFocus();
            status = "Playing. Watch the level rise every 10 lines.";
        } else {
            status = "Paused. Tap Resume when you are ready.";
        }
        refreshAll();
    }

    Timer {
        id: gravityTimer
        interval: root.gravityInterval()
        repeat: true
        running: root.running && !root.gameOver
        onTriggered: root.gravityTick()
    }

    Component.onCompleted: {
        resetGame();
        forceActiveFocus();
    }

    Keys.onLeftPressed: root.moveLeft()
    Keys.onRightPressed: root.moveRight()
    Keys.onDownPressed: root.softDrop()
    Keys.onUpPressed: root.rotate(1)
    Keys.onPressed: function (event) {
        if (event.key === Qt.Key_A) root.moveLeft();
        else if (event.key === Qt.Key_D) root.moveRight();
        else if (event.key === Qt.Key_S) root.softDrop();
        else if (event.key === Qt.Key_W || event.key === Qt.Key_X) root.rotate(1);
        else if (event.key === Qt.Key_Z) root.rotate(-1);
        else if (event.key === Qt.Key_Space) root.hardDrop();
        else if (event.key === Qt.Key_P) root.toggleRun();
        else return;
        event.accepted = true;
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 10

        PageHeader {
            title: "Tetris"
            showBack: true
            Layout.fillWidth: true
            onBack: root.nav.popPage()
        }

        ColumnLayout {
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.fillWidth: true
            spacing: 10

            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                Label {
                    text: "Score " + root.score
                    color: Theme.text; font.pixelSize: 16; font.bold: true
                }
                Label {
                    text: "Lines " + root.linesCleared
                    color: Theme.subtext; font.pixelSize: 13
                }
                Label {
                    text: "Level " + root.level
                    color: Theme.subtext; font.pixelSize: 13
                }
                Item { Layout.fillWidth: true }
                Label {
                    text: {
                        var rev = app.gameStatsRevision;
                        return "Best " + Math.max(app.bestScore("tetris"), root.score);
                    }
                    color: Theme.subtext; font.pixelSize: 13; font.bold: true
                }
            }

            Label {
                text: root.status
                color: Theme.subtext; font.pixelSize: 12; wrapMode: Text.Wrap
                Layout.fillWidth: true
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                Layout.alignment: Qt.AlignHCenter

                Rectangle {
                    id: boardFrame
                    Layout.preferredWidth: Math.min(root.width - 150, 240)
                    Layout.preferredHeight: Layout.preferredWidth * 2
                    radius: 10
                    color: Theme.dark ? "#111827" : "#F8FAFC"
                    border.color: Theme.border
                    clip: true

                    Canvas {
                        id: boardCanvas
                        anchors.fill: parent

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
                                if (!root.running || root.gameOver) return;
                                var dx = mouse.x - startX;
                                var dy = mouse.y - startY;
                                if (Math.max(Math.abs(dx), Math.abs(dy)) < 18) {
                                    root.rotate(1);
                                } else if (Math.abs(dx) > Math.abs(dy)) {
                                    if (dx > 0) root.moveRight(); else root.moveLeft();
                                } else if (dy > 0) {
                                    root.softDrop();
                                } else {
                                    root.rotate(1);
                                }
                            }
                        }

                        onPaint: {
                            var ctx = getContext("2d");
                            var w = width, h = height;
                            ctx.reset();
                            ctx.clearRect(0, 0, w, h);
                            var cw = w / root.cols;
                            var ch = h / root.rows;

                            ctx.strokeStyle = Theme.dark ? "#1F2937" : "#E5E7EB";
                            ctx.lineWidth = 1;
                            for (var gx = 1; gx < root.cols; ++gx) {
                                ctx.beginPath();
                                ctx.moveTo(gx * cw, 0);
                                ctx.lineTo(gx * cw, h);
                                ctx.stroke();
                            }
                            for (var gy = 1; gy < root.rows; ++gy) {
                                ctx.beginPath();
                                ctx.moveTo(0, gy * ch);
                                ctx.lineTo(w, gy * ch);
                                ctx.stroke();
                            }

                            function drawCell(cx, cy, type, alpha) {
                                ctx.globalAlpha = alpha;
                                ctx.fillStyle = root.pieceColor(type);
                                ctx.fillRect(cx * cw + 1, cy * ch + 1, cw - 2, ch - 2);
                                ctx.globalAlpha = 1.0;
                            }

                            for (var y = 0; y < root.rows; ++y) {
                                for (var x = 0; x < root.cols; ++x) {
                                    var v = root.shownBoard[y * root.cols + x] || 0;
                                    if (v !== 0) {
                                        drawCell(x, y, v, 1.0);
                                    }
                                }
                            }

                            if (!root.gameOver) {
                                var gY = root.ghostY();
                                var ghostBlocks = root.shapeBlocks(root.activeType, root.rotation);
                                var gi;
                                if (gY !== root.posY) {
                                    for (gi = 0; gi < ghostBlocks.length; ++gi) {
                                        drawCell(root.posX + ghostBlocks[gi][0], gY + ghostBlocks[gi][1], root.activeType, 0.25);
                                    }
                                }
                                for (gi = 0; gi < ghostBlocks.length; ++gi) {
                                    var bx = root.posX + ghostBlocks[gi][0];
                                    var by = root.posY + ghostBlocks[gi][1];
                                    if (by >= 0 && by < root.rows) {
                                        drawCell(bx, by, root.activeType, 1.0);
                                    }
                                }
                            }
                        }
                    }

                    Rectangle {
                        anchors.centerIn: parent
                        visible: !root.running
                        width: Math.min(parent.width - 24, 210)
                        height: 92
                        radius: 12
                        color: Theme.card
                        border.color: Theme.border
                        ColumnLayout {
                            anchors.centerIn: parent
                            spacing: 4
                            Label {
                                text: root.gameOver ? "Game over" : "Paused"
                                color: Theme.text; font.pixelSize: 16; font.bold: true
                                Layout.alignment: Qt.AlignHCenter
                            }
                            Label {
                                text: root.gameOver ? "Score: " + root.score : "Press Start or P"
                                color: Theme.subtext; font.pixelSize: 12
                                Layout.alignment: Qt.AlignHCenter
                            }
                        }
                    }
                }

                ColumnLayout {
                    spacing: 10
                    Layout.alignment: Qt.AlignTop

                    Label { text: "Next"; color: Theme.subtext; font.pixelSize: 12; font.bold: true }
                    Canvas {
                        id: nextCanvas
                        Layout.preferredWidth: 84
                        Layout.preferredHeight: 84
                        onPaint: {
                            var ctx = getContext("2d");
                            ctx.reset();
                            ctx.clearRect(0, 0, width, height);
                            var blocks = root.shapeBlocks(root.nextType, 0);
                            var minX = 99, maxX = -99, minY = 99, maxY = -99;
                            for (var i = 0; i < blocks.length; ++i) {
                                minX = Math.min(minX, blocks[i][0]);
                                maxX = Math.max(maxX, blocks[i][0]);
                                minY = Math.min(minY, blocks[i][1]);
                                maxY = Math.max(maxY, blocks[i][1]);
                            }
                            var bw = maxX - minX + 1;
                            var bh = maxY - minY + 1;
                            var cs = Math.min(20, Math.floor(Math.min(width / Math.max(1, bw), height / Math.max(1, bh))));
                            var ox = (width - bw * cs) / 2;
                            var oy = (height - bh * cs) / 2;
                            ctx.fillStyle = root.pieceColor(root.nextType);
                            for (var j = 0; j < blocks.length; ++j) {
                                ctx.fillRect(ox + (blocks[j][0] - minX) * cs + 1,
                                             oy + (blocks[j][1] - minY) * cs + 1,
                                             cs - 2, cs - 2);
                            }
                        }
                    }

                    Button {
                        text: root.gameOver ? "Play again" : (root.running ? "Pause" : (root.score === 0 && root.linesCleared === 0 ? "Start" : "Resume"))
                        Material.background: Theme.primary
                        Material.foreground: "white"
                        Layout.preferredWidth: 110
                        onClicked: root.toggleRun()
                    }
                    Button {
                        text: "Restart"
                        flat: true
                        Layout.preferredWidth: 110
                        onClicked: {
                            root.resetGame();
                            root.running = true;
                            root.status = "Go. Stack blocks and clear lines.";
                            root.forceActiveFocus();
                        }
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Button { text: "CCW"; Layout.fillWidth: true; onClicked: root.rotate(-1) }
                Button { text: "◀"; Layout.fillWidth: true; onClicked: root.moveLeft() }
                Button { text: "▶"; Layout.fillWidth: true; onClicked: root.moveRight() }
                Button { text: "CW"; Layout.fillWidth: true; onClicked: root.rotate(1) }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Button { text: "▼ Soft"; Layout.fillWidth: true; onClicked: root.softDrop() }
                Button {
                    text: "Drop"
                    Material.background: Theme.primary
                    Material.foreground: "white"
                    Layout.fillWidth: true
                    onClicked: root.hardDrop()
                }
            }
        }
        Item { Layout.fillHeight: true }
    }
}
