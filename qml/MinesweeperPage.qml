import MoodboostAndroid
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Desktop MinesweeperWidget parity: Beginner 9x9/10, Intermediate
// 16x16/40, Expert 30x16/99, guaranteed safe first click, iterative
// flood reveal, flags, timer and per-variant best completion times.
Item {
    id: root
    property var nav

    property string variant: "beginner"
    property int cols: 9
    property int rows: 9
    property int totalMines: 10
    property int cellSize: 36
    property var cells: []
    property var shownCells: []
    property bool minesPlaced: false
    property bool exploded: false
    property bool won: false
    property bool flagMode: false
    property real startMs: 0
    property int elapsedSeconds: 0
    property string status: "Tap a tile to start. The first tap is always safe."

    function variantInfo(v) {
        if (v === "intermediate") {
            return { "cols": 16, "rows": 16, "mines": 40, "cell": 26, "label": "Intermediate (16x16, 40)" };
        }
        if (v === "expert") {
            return { "cols": 30, "rows": 16, "mines": 99, "cell": 24, "label": "Expert (30x16, 99)" };
        }
        return { "cols": 9, "rows": 9, "mines": 10, "cell": 36, "label": "Beginner (9x9, 10)" };
    }

    function idx(x, y) { return y * cols + x; }
    function inBounds(x, y) { return x >= 0 && x < cols && y >= 0 && y < rows; }

    function flaggedCount() {
        var n = 0;
        for (var i = 0; i < cells.length; ++i) {
            if (cells[i].flagged) n++;
        }
        return n;
    }

    function bestText() {
        var rev = app.gameStatsRevision;
        var ms = app.bestTimeMs("minesweeper", root.variant);
        return ms > 0 ? "Best: " + (ms / 1000).toFixed(1) + "s" : "Best: --";
    }

    function refreshBoard() {
        cells = cells.slice();
        shownCells = cells.slice();
        boardCanvas.requestPaint();
    }

    function resetGame(v) {
        uiTimer.stop();
        startMs = 0;
        elapsedSeconds = 0;
        if (v) variant = v;
        var info = variantInfo(variant);
        cols = info.cols;
        rows = info.rows;
        totalMines = info.mines;
        cellSize = info.cell;
        cells = [];
        for (var i = 0; i < cols * rows; ++i) {
            cells.push({ "mine": false, "revealed": false, "flagged": false, "adj": 0 });
        }
        minesPlaced = false;
        exploded = false;
        won = false;
        flagMode = false;
        status = "Tap a tile to start. The first tap is always safe.";
        refreshBoard();
    }

    function placeMinesSafeFirstClick(sx, sy) {
        var total = cols * rows;
        var exclude3x3 = (total - totalMines >= 9);
        var candidates = [];
        for (var y = 0; y < rows; ++y) {
            for (var x = 0; x < cols; ++x) {
                if (exclude3x3) {
                    if (Math.abs(x - sx) <= 1 && Math.abs(y - sy) <= 1) continue;
                } else if (x === sx && y === sy) {
                    continue;
                }
                candidates.push(idx(x, y));
            }
        }
        for (var i = candidates.length - 1; i > 0; --i) {
            var j = Math.floor(Math.random() * (i + 1));
            var tmp = candidates[i];
            candidates[i] = candidates[j];
            candidates[j] = tmp;
        }
        var toPlace = Math.min(totalMines, candidates.length);
        for (var k = 0; k < toPlace; ++k) {
            cells[candidates[k]].mine = true;
        }
        minesPlaced = true;
        recomputeAdjacency();
    }

    function recomputeAdjacency() {
        for (var y = 0; y < rows; ++y) {
            for (var x = 0; x < cols; ++x) {
                var c = cells[idx(x, y)];
                if (c.mine) {
                    c.adj = 0;
                    continue;
                }
                var count = 0;
                for (var dy = -1; dy <= 1; ++dy) {
                    for (var dx = -1; dx <= 1; ++dx) {
                        if (dx === 0 && dy === 0) continue;
                        if (inBounds(x + dx, y + dy) && cells[idx(x + dx, y + dy)].mine) count++;
                    }
                }
                c.adj = count;
            }
        }
    }

    function startTimerIfNeeded() {
        if (startMs === 0) {
            startMs = Date.now();
            uiTimer.start();
        }
    }

    function stopTimer() {
        uiTimer.stop();
        if (startMs > 0) {
            elapsedSeconds = Math.floor((Date.now() - startMs) / 1000);
        }
    }

    function checkWin() {
        if (exploded) return false;
        for (var i = 0; i < cells.length; ++i) {
            if (!cells[i].mine && !cells[i].revealed) return false;
        }
        won = true;
        for (var j = 0; j < cells.length; ++j) {
            if (cells[j].mine) cells[j].flagged = true;
        }
        return true;
    }

    function reveal(x, y) {
        if (exploded || won || !inBounds(x, y)) {
            return;
        }
        var start = cells[idx(x, y)];
        if (start.revealed || start.flagged) {
            return;
        }
        startTimerIfNeeded();
        if (!minesPlaced) {
            placeMinesSafeFirstClick(x, y);
        }
        if (cells[idx(x, y)].mine) {
            cells[idx(x, y)].revealed = true;
            exploded = true;
            stopTimer();
            for (var m = 0; m < cells.length; ++m) {
                if (cells[m].mine) cells[m].revealed = true;
            }
            status = "Boom. That tile had a mine. Tap New game to try again.";
            refreshBoard();
            return;
        }

        var queue = [{ "x": x, "y": y }];
        cells[idx(x, y)].revealed = true;
        var head = 0;
        while (head < queue.length) {
            var cur = queue[head++];
            if (cells[idx(cur.x, cur.y)].adj !== 0) {
                continue;
            }
            for (var dy = -1; dy <= 1; ++dy) {
                for (var dx = -1; dx <= 1; ++dx) {
                    if (dx === 0 && dy === 0) continue;
                    var nx = cur.x + dx;
                    var ny = cur.y + dy;
                    if (!inBounds(nx, ny)) continue;
                    var n = cells[idx(nx, ny)];
                    if (n.revealed || n.flagged || n.mine) continue;
                    n.revealed = true;
                    if (n.adj === 0) {
                        queue.push({ "x": nx, "y": ny });
                    }
                }
            }
        }

        if (checkWin()) {
            var elapsedMs = startMs > 0 ? Math.round(Date.now() - startMs) : 0;
            stopTimer();
            app.submitTime("minesweeper", elapsedMs, variant);
            status = "Board cleared in " + (elapsedMs / 1000).toFixed(1) + " seconds. 🎉";
            if (app.unlockAchievement("minesweeper_win")) {
                status += " 🏅 Mine Clearer unlocked!";
            }
        } else {
            status = "Keep going. Long press a tile, or switch to Flag mode, to mark a mine.";
        }
        refreshBoard();
    }

    function toggleFlag(x, y) {
        if (exploded || won || !inBounds(x, y)) {
            return;
        }
        var c = cells[idx(x, y)];
        if (c.revealed) {
            return;
        }
        c.flagged = !c.flagged;
        refreshBoard();
    }

    function numberColor(n) {
        switch (n) {
        case 1: return "#2563EB";
        case 2: return "#16A34A";
        case 3: return "#DC2626";
        case 4: return "#4F46E5";
        case 5: return "#991B1B";
        case 6: return "#0D9488";
        case 7: return Theme.dark ? "#E2E8F0" : "#1E293B";
        case 8: return "#475569";
        default: return "#0F172A";
        }
    }

    Timer {
        id: uiTimer
        interval: 250
        repeat: true
        onTriggered: {
            if (root.startMs > 0) {
                root.elapsedSeconds = Math.floor((Date.now() - root.startMs) / 1000);
            }
        }
    }

    Component.onCompleted: resetGame("beginner")

    ColumnLayout {
        anchors.fill: parent
        spacing: 10

        PageHeader {
            title: "Minesweeper"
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
                spacing: 6
                Repeater {
                    model: [
                        { "v": "beginner", "t": "Beginner" },
                        { "v": "intermediate", "t": "Intermediate" },
                        { "v": "expert", "t": "Expert" }
                    ]
                    delegate: Button {
                        id: varBtn
                        required property var modelData
                        text: varBtn.modelData.t
                        flat: root.variant !== varBtn.modelData.v
                        Material.background: root.variant === varBtn.modelData.v ? Theme.primary : Theme.chip
                        Material.foreground: root.variant === varBtn.modelData.v ? "white" : Theme.text
                        Layout.fillWidth: true
                        onClicked: root.resetGame(varBtn.modelData.v)
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Label {
                    text: "Mines: " + (root.totalMines - root.flaggedCount())
                    color: Theme.text; font.pixelSize: 14; font.bold: true
                }
                Label {
                    text: "Time: " + root.elapsedSeconds + "s"
                    color: Theme.text; font.pixelSize: 14; font.bold: true
                }
                Item { Layout.fillWidth: true }
                Label {
                    text: root.bestText()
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
                spacing: 8
                Button {
                    text: "Reveal"
                    flat: root.flagMode
                    Material.background: root.flagMode ? Theme.chip : Theme.primary
                    Material.foreground: root.flagMode ? Theme.text : "white"
                    Layout.fillWidth: true
                    onClicked: root.flagMode = false
                }
                Button {
                    text: "🚩 Flag"
                    flat: !root.flagMode
                    Material.background: root.flagMode ? Theme.primary : Theme.chip
                    Material.foreground: root.flagMode ? "white" : Theme.text
                    Layout.fillWidth: true
                    onClicked: root.flagMode = true
                }
                Button {
                    text: "New game"
                    Material.background: Theme.primary
                    Material.foreground: "white"
                    Layout.fillWidth: true
                    onClicked: root.resetGame(root.variant)
                }
            }

            Flickable {
                id: viewport
                Layout.fillWidth: true
                Layout.fillHeight: true
                contentWidth: boardItem.width
                contentHeight: boardItem.height
                boundsBehavior: Flickable.StopAtBounds
                clip: true

                Item {
                    id: boardItem
                    x: Math.max(0, (viewport.width - width) / 2)
                    width: root.cols * root.cellSize
                    height: root.rows * root.cellSize

                    Canvas {
                        id: boardCanvas
                        anchors.fill: parent

                        onPaint: {
                            var ctx = getContext("2d");
                            var w = width, h = height;
                            ctx.reset();
                            ctx.clearRect(0, 0, w, h);
                            var cs = root.cellSize;
                            for (var y = 0; y < root.rows; ++y) {
                                for (var x = 0; x < root.cols; ++x) {
                                    var c = root.shownCells[root.idx(x, y)];
                                    if (!c) continue;
                                    var px = x * cs, py = y * cs;
                                    if (c.revealed) {
                                        ctx.fillStyle = c.mine ? "#FECACA" : (Theme.dark ? "#1E293B" : "#F8FAFC");
                                        ctx.fillRect(px, py, cs, cs);
                                        ctx.strokeStyle = Theme.dark ? "#334155" : "#CBD5E1";
                                        ctx.lineWidth = 1;
                                        ctx.strokeRect(px + 0.5, py + 0.5, cs - 1, cs - 1);
                                        if (c.mine) {
                                            ctx.font = Math.floor(cs * 0.62) + "px sans-serif";
                                            ctx.textAlign = "center";
                                            ctx.textBaseline = "middle";
                                            ctx.fillStyle = "#991B1B";
                                            ctx.fillText("💣", px + cs / 2, py + cs / 2 + 1);
                                        } else if (c.adj > 0) {
                                            ctx.font = "bold " + Math.floor(cs * 0.52) + "px sans-serif";
                                            ctx.textAlign = "center";
                                            ctx.textBaseline = "middle";
                                            ctx.fillStyle = root.numberColor(c.adj);
                                            ctx.fillText("" + c.adj, px + cs / 2, py + cs / 2 + 1);
                                        }
                                    } else {
                                        ctx.fillStyle = Theme.chip;
                                        ctx.fillRect(px, py, cs, cs);
                                        ctx.strokeStyle = Theme.dark ? "#475569" : "#B8AFA0";
                                        ctx.lineWidth = 1;
                                        ctx.strokeRect(px + 0.5, py + 0.5, cs - 1, cs - 1);
                                        if (c.flagged) {
                                            ctx.font = Math.floor(cs * 0.58) + "px sans-serif";
                                            ctx.textAlign = "center";
                                            ctx.textBaseline = "middle";
                                            ctx.fillText("🚩", px + cs / 2, py + cs / 2 + 1);
                                        }
                                    }
                                }
                            }
                        }

                        MouseArea {
                            anchors.fill: parent
                            acceptedButtons: Qt.LeftButton | Qt.RightButton
                            pressAndHoldInterval: 450
                            property bool holdHandled: false
                            onPressed: function (mouse) {
                                holdHandled = false;
                                if (mouse.button === Qt.RightButton) {
                                    var rx = Math.floor(mouse.x / root.cellSize);
                                    var ry = Math.floor(mouse.y / root.cellSize);
                                    root.toggleFlag(rx, ry);
                                    holdHandled = true;
                                }
                            }
                            onPressAndHold: function (mouse) {
                                var hx = Math.floor(mouse.x / root.cellSize);
                                var hy = Math.floor(mouse.y / root.cellSize);
                                if (!root.flagMode) {
                                    root.toggleFlag(hx, hy);
                                }
                                holdHandled = true;
                            }
                            onReleased: function (mouse) {
                                if (holdHandled) {
                                    return;
                                }
                                var cx = Math.floor(mouse.x / root.cellSize);
                                var cy = Math.floor(mouse.y / root.cellSize);
                                if (root.flagMode) {
                                    root.toggleFlag(cx, cy);
                                } else {
                                    root.reveal(cx, cy);
                                }
                            }
                        }
                    }
                }
            }

            Label {
                text: "Tap to reveal, long press to flag. Expert boards scroll sideways."
                color: Theme.subtext; font.pixelSize: 11
                horizontalAlignment: Text.AlignHCenter
                Layout.fillWidth: true
            }
        }
    }
}
