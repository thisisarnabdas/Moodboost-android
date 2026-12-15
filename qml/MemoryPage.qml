import MoodboostAndroid
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    id: root
    property var nav
    property var cards: []
    property var shownCards: []
    property int firstIdx: -1
    property int pendingSecond: -1
    property bool lockBoard: false
    property int attempts: 0
    property int matchedPairs: 0
    property string status: "Tap two cards to find a pair."
    property real startMs: 0
    property int elapsedSeconds: 0

    // Same 8 symbols as desktop MemoryMatchWidget.
    readonly property var faces: ["🌿", "🌸", "🌊", "☀️", "🌙", "⭐", "🦋", "🕊️"]

    function formatTime(sec) {
        var m = Math.floor(sec / 60);
        var s = sec % 60;
        return m + ":" + (s < 10 ? "0" + s : "" + s);
    }

    function bestText() {
        var rev = app.gameStatsRevision;
        var ms = app.bestTimeMs("memory", "");
        return ms > 0 ? "Best: " + (ms / 1000).toFixed(1) + " s" : "Best: --";
    }

    function newGame() {
        uiTimer.stop();
        startMs = 0;
        elapsedSeconds = 0;
        var deck = [];
        for (var i = 0; i < faces.length; ++i) {
            deck.push({ "face": faces[i], "matched": false });
            deck.push({ "face": faces[i], "matched": false });
        }
        // Fisher-Yates shuffle
        for (var j = deck.length - 1; j > 0; --j) {
            var k = Math.floor(Math.random() * (j + 1));
            var tmp = deck[j];
            deck[j] = deck[k];
            deck[k] = tmp;
        }
        cards = deck;
        shownCards = deck.slice();
        firstIdx = -1;
        pendingSecond = -1;
        lockBoard = false;
        attempts = 0;
        matchedPairs = 0;
        status = "Tap two cards to find a pair.";
    }

    function isFaceUp(idx) {
        return idx === firstIdx || pendingSecond === idx || cards[idx].matched;
    }

    function tapCard(idx) {
        if (lockBoard || cards[idx].matched || isFaceUp(idx)) {
            return;
        }
        if (startMs === 0) {
            startMs = Date.now();
            uiTimer.start();
        }
        if (firstIdx < 0) {
            firstIdx = idx;
            shownCards = cards.slice();
            status = "Nice. Now find its match.";
            return;
        }
        pendingSecond = idx;
        shownCards = cards.slice();
        lockBoard = true;
        attempts++;
        if (cards[firstIdx].face === cards[idx].face) {
            cards[firstIdx].matched = true;
            cards[idx].matched = true;
            matchedPairs++;
            firstIdx = -1;
            pendingSecond = -1;
            lockBoard = false;
            shownCards = cards.slice();
            if (matchedPairs === faces.length) {
                uiTimer.stop();
                var elapsedMs = Math.round(Date.now() - startMs);
                elapsedSeconds = Math.floor(elapsedMs / 1000);
                app.submitTime("memory", elapsedMs, "");
                status = "All matched in " + formatTime(elapsedSeconds) + "! 🎉";
                if (elapsedMs < 45000 && app.unlockAchievement("memory_fast")) {
                    status += " 🏅 Sharp Mind unlocked!";
                }
            } else {
                status = "Match! " + matchedPairs + " of " + faces.length + " found.";
            }
        } else {
            status = "Not this time. Try to remember those two cards.";
            hideTimer.start();
        }
    }

    Timer {
        id: hideTimer
        interval: 750
        repeat: false
        onTriggered: {
            root.firstIdx = -1;
            root.pendingSecond = -1;
            root.lockBoard = false;
            root.shownCards = root.cards.slice();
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

    Component.onCompleted: newGame()

    ColumnLayout {
        anchors.fill: parent
        spacing: 12

        PageHeader {
            title: "Memory Match"
            showBack: true
            Layout.fillWidth: true
            onBack: root.nav.popPage()
        }

        ColumnLayout {
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.fillWidth: true
            spacing: 12

            Label {
                text: root.status
                color: Theme.text; font.pixelSize: 17; font.bold: true
                wrapMode: Text.Wrap
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
            }
            Label {
                text: "Pairs: " + root.matchedPairs + "/" + root.faces.length
                      + "  ·  Attempts: " + root.attempts
                      + "  ·  Time: " + root.formatTime(root.elapsedSeconds)
                color: Theme.subtext; font.pixelSize: 13
                Layout.alignment: Qt.AlignHCenter
            }
            Label {
                text: root.bestText()
                color: Theme.subtext; font.pixelSize: 13
                Layout.alignment: Qt.AlignHCenter
            }

            GridLayout {
                columns: 4
                columnSpacing: 10
                rowSpacing: 10
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignHCenter

                Repeater {
                    model: root.shownCards
                    delegate: Rectangle {
                        id: memCard
                        required property int index
                        required property var modelData
                        readonly property bool faceUp: root.isFaceUp(index)
                        Layout.preferredWidth: Math.min(root.width - 64, 340) / 4 - 8
                        Layout.preferredHeight: Layout.preferredWidth
                        radius: 14
                        color: memCard.modelData.matched ? Theme.primarySoft
                               : memCard.faceUp ? Theme.card : Theme.primary
                        border.color: memCard.faceUp || memCard.modelData.matched ? Theme.border : Theme.primary
                        border.width: 1
                        Text {
                            anchors.centerIn: parent
                            visible: memCard.faceUp
                            text: memCard.modelData.face
                            font.pixelSize: 30
                        }
                        Text {
                            anchors.centerIn: parent
                            visible: !memCard.faceUp
                            text: "?"
                            color: "white"
                            font.pixelSize: 26
                            font.bold: true
                        }
                        MouseArea {
                            anchors.fill: parent
                            onClicked: root.tapCard(memCard.index)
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
