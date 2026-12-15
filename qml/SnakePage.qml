import MoodboostAndroid
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    id: root
    property var nav

    readonly property int cols: 14
    readonly property int rows: 18

    property var snake: []
    property var food: ({ "x": 8, "y": 8 })
    property int dirX: 1
    property int dirY: 0
    property int pendingX: 1
    property int pendingY: 0
    property int score: 0
    property bool running: false
    property bool over: false
    property string status: "Tap Start, then steer with swipes or the pad."

    function speedMultiplier() {
        // Desktop GameMoodTuning: gentler for anxious/stressed, brisker for bored.
        var key = app.moodEntries.length > 0 ? app.moodEntries[0].moodKey : app.todayMoodKey;
        if (key === "anxious" || key === "stressed") return 0.80;
        if (key === "bored") return 1.15;
        return 1.0;
    }

    function stepInterval() {
        var base = Math.max(60, 150 - Math.floor(root.score / 20) * 5);
        var scaled = Math.round(base / speedMultiplier());
        return Math.max(60, Math.min(1000, scaled));
    }

    function randomFood() {
        var occupied = {};
        for (var i = 0; i < snake.length; ++i) {
            occupied[snake[i].x + "," + snake[i].y] = true;
        }
        var candidates = [];
        for (var x = 0; x < cols; ++x) {
            for (var y = 0; y < rows; ++y) {
                if (!occupied[x + "," + y]) {
                    candidates.push({ "x": x, "y": y });
                }
            }
        }
        if (candidates.length > 0) {
            food = candidates[Math.floor(Math.random() * candidates.length)];
        }
    }

    function resetGame() {
        snake = [
            { "x": 6, "y": 9 }, { "x": 5, "y": 9 }, { "x": 4, "y": 9 }
        ];
        dirX = 1; dirY = 0; pendingX = 1; pendingY = 0;
        score = 0;
        over = false;
        running = false;
        status = "Tap Start, then steer with swipes or the pad.";
        randomFood();
        canvas.requestPaint();
    }

    function setDirection(x, y) {
        // No 180° turns.
        if (x === -dirX && y === -dirY) {
            return;
        }
        pendingX = x;
        pendingY = y;
    }

    function step() {
        dirX = pendingX;
        dirY = pendingY;
        var head = { "x": snake[0].x + dirX, "y": snake[0].y + dirY };

        var hitWall = head.x < 0 || head.x >= cols || head.y < 0 || head.y >= rows;
        var hitSelf = false;
        for (var i = 0; i < snake.length; ++i) {
            if (snake[i].x === head.x && snake[i].y === head.y) {
                hitSelf = true;
                break;
            }
        }
        if (hitWall || hitSelf) {
            over = true;
            running = false;
            status = "Game over. Score " + score + ". Tap Start to play again.";
            if (score > 0) {
                app.submitScore("snake", score);
            }
            canvas.requestPaint();
            return;
        }

        snake.unshift(head);
        if (head.x === food.x && head.y === food.y) {
            score += 10;
            status = "Score " + score + ". Nice work! 🍎";
            if (score >= 100 && app.unlockAchievement("snake_100")) {
                status += " 🏅 Snake Charmer unlocked!";
            }
            if (score >= 500 && app.unlockAchievement("snake_500")) {
                status += " 🏅 Serpent Master unlocked!";
            }
            app.submitScore("snake", score);
            randomFood();
        } else {
            snake.pop();
        }
        canvas.requestPaint();
    }

    Timer {
        id: gameTimer
        interval: root.stepInterval()
        repeat: true
        running: root.running && !root.over
        onTriggered: root.step()
    }

    Component.onCompleted: resetGame()

    ColumnLayout {
        anchors.fill: parent
        spacing: 10

        PageHeader {
            title: "Snake"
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
                spacing: 10
                Label {
                    text: "Score " + root.score
                    color: Theme.text; font.pixelSize: 17; font.bold: true
                }
                Item { Layout.fillWidth: true }
                Label {
                    text: "Best " + Math.max(app.bestScore("snake"), root.score)
                    color: Theme.subtext; font.pixelSize: 14
                }
            }
            Label {
                text: root.status
                color: Theme.subtext; font.pixelSize: 13
                wrapMode: Text.Wrap; Layout.fillWidth: true
            }

            Canvas {
                id: canvas
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignHCenter
                implicitWidth: Math.min(root.width - 32, 360)
                implicitHeight: implicitWidth * (root.rows / root.cols)

                onPaint: {
                    var ctx = getContext("2d");
                    var w = width, h = height;
                    ctx.reset();
                    ctx.fillStyle = Theme.dark ? "#141A1F" : "#EEF3EE";
                    ctx.fillRect(0, 0, w, h);

                    var cw = w / root.cols;
                    var ch = h / root.rows;

                    // subtle checker
                    ctx.fillStyle = Theme.dark ? "#182026" : "#E4EFE4";
                    for (var x = 0; x < root.cols; ++x) {
                        for (var y = 0; y < root.rows; ++y) {
                            if ((x + y) % 2 === 0) {
                                ctx.fillRect(x * cw, y * ch, cw, ch);
                            }
                        }
                    }

                    if (root.snake.length === 0) {
                        return;
                    }

                    // food
                    var fx = root.food.x * cw + cw / 2;
                    var fy = root.food.y * ch + ch / 2;
                    ctx.fillStyle = "#DC2626";
                    ctx.beginPath();
                    ctx.arc(fx, fy + 2, Math.min(cw, ch) * 0.36, 0, Math.PI * 2);
                    ctx.fill();
                    ctx.fillStyle = "#16A34A";
                    ctx.fillRect(fx - 1, fy - ch * 0.42, 2, ch * 0.18);

                    // snake (tail first so the head draws on top)
                    for (var i = root.snake.length - 1; i >= 0; --i) {
                        var seg = root.snake[i];
                        ctx.fillStyle = i === 0 ? "#0F766E" : "#14B8A6";
                        var pad = i === 0 ? 1 : 2;
                        ctx.fillRect(seg.x * cw + pad, seg.y * ch + pad,
                                     cw - pad * 2, ch - pad * 2);
                    }
                }

                MouseArea {
                    anchors.fill: parent
                    property real startX: 0
                    property real startY: 0
                    onPressed: function (mouse) {
                        startX = mouse.x;
                        startY = mouse.y;
                    }
                    onReleased: function (mouse) {
                        var dx = mouse.x - startX;
                        var dy = mouse.y - startY;
                        if (Math.max(Math.abs(dx), Math.abs(dy)) < 20) {
                            return;
                        }
                        if (Math.abs(dx) > Math.abs(dy)) {
                            root.setDirection(dx > 0 ? 1 : -1, 0);
                        } else {
                            root.setDirection(0, dy > 0 ? 1 : -1);
                        }
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                Button {
                    text: root.running ? "Pause" : (root.over || root.score === 0 ? "Start" : "Resume")
                    Material.background: Theme.primary
                    Material.foreground: "white"
                    Layout.fillWidth: true
                    onClicked: {
                        if (root.over) {
                            root.resetGame();
                        }
                        root.running = !root.running;
                        if (root.running) {
                            root.status = "Steer with swipes or the pad below.";
                        }
                    }
                }
                Button {
                    text: "Restart"
                    flat: true
                    onClicked: root.resetGame()
                }
            }

            // D-pad (reliable on touch screens)
            ColumnLayout {
                Layout.alignment: Qt.AlignHCenter
                spacing: 6
                Button {
                    text: "▲"
                    Layout.alignment: Qt.AlignHCenter
                    Layout.preferredWidth: 76
                    Layout.preferredHeight: 52
                    onClicked: root.setDirection(0, -1)
                }
                RowLayout {
                    spacing: 6
                    Button {
                        text: "◀"
                        Layout.preferredWidth: 76
                        Layout.preferredHeight: 52
                        onClicked: root.setDirection(-1, 0)
                    }
                    Button {
                        text: "▼"
                        Layout.preferredWidth: 76
                        Layout.preferredHeight: 52
                        onClicked: root.setDirection(0, 1)
                    }
                    Button {
                        text: "▶"
                        Layout.preferredWidth: 76
                        Layout.preferredHeight: 52
                        onClicked: root.setDirection(1, 0)
                    }
                }
            }
        }
        Item { Layout.fillHeight: true }
    }
}
