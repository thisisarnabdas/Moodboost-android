import MoodboostAndroid
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    id: root
    property var nav

    // ---- breathing state (patterns ported from desktop BreathingExerciseWidget) ----
    property int patternIndex: 0
    property bool running: false
    property int phaseIndex: 0
    property int secondsLeft: 0
    property int cycles: 0
    property string phaseLabel: "Ready to breathe"

    readonly property var patterns: [
        { "name": "Box 4-4-4-4",
          "phases": [
              { "label": "Inhale", "s": 4, "from": 0.45, "to": 1.0 },
              { "label": "Hold", "s": 4, "from": 1.0, "to": 1.0 },
              { "label": "Exhale", "s": 4, "from": 1.0, "to": 0.45 },
              { "label": "Hold", "s": 4, "from": 0.45, "to": 0.45 }
          ] },
        { "name": "Calm 4-7-8",
          "phases": [
              { "label": "Inhale", "s": 4, "from": 0.45, "to": 1.0 },
              { "label": "Hold", "s": 7, "from": 1.0, "to": 1.0 },
              { "label": "Exhale", "s": 8, "from": 1.0, "to": 0.45 }
          ] }
    ]

    function currentPhases() { return patterns[patternIndex].phases; }

    function enterPhase(idx) {
        var phases = currentPhases();
        phaseIndex = ((idx % phases.length) + phases.length) % phases.length;
        var spec = phases[phaseIndex];
        secondsLeft = spec.s;
        phaseLabel = spec.label;
        circleAnim.stop();
        circleAnim.from = spec.from;
        circleAnim.to = spec.to;
        circleAnim.duration = spec.s * 1000;
        circleAnim.start();
    }

    function startSession() {
        cycles = 0;
        running = true;
        enterPhase(0);
        secondTimer.start();
    }

    function endSession() {
        running = false;
        secondTimer.stop();
        circleAnim.stop();
        breathCircle.scale = 0.45;
        phaseLabel = "Ready to breathe";
        secondsLeft = 0;
    }

    Timer {
        id: secondTimer
        interval: 1000
        repeat: true
        onTriggered: {
            if (!root.running) {
                return;
            }
            root.secondsLeft -= 1;
            if (root.secondsLeft <= 0) {
                if (root.phaseIndex + 1 >= root.currentPhases().length) {
                    root.cycles += 1;
                }
                root.enterPhase(root.phaseIndex + 1);
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 16
        spacing: 14

        PageHeader {
            title: "Breathe with me"
            showBack: true
            Layout.fillWidth: true
            Layout.leftMargin: -8
            Layout.rightMargin: -16
            onBack: root.nav.popPage()
        }

        Card {
            Layout.fillWidth: true
            spacing: 10

            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Repeater {
                    model: root.patterns
                    delegate: Button {
                        id: patBtn
                        required property int index
                        required property var modelData
                        text: patBtn.modelData.name
                        enabled: !root.running
                        flat: root.patternIndex !== index
                        Material.background: root.patternIndex === index ? Theme.primary : Theme.chip
                        Material.foreground: root.patternIndex === index ? "white" : Theme.text
                        onClicked: root.patternIndex = index
                        Layout.fillWidth: true
                    }
                }
            }

            Item {
                Layout.fillWidth: true
                implicitHeight: 210

                Rectangle {
                    anchors.centerIn: parent
                    width: 190
                    height: 190
                    radius: 95
                    color: "transparent"
                    border.color: Theme.border
                    border.width: 2
                }
                Rectangle {
                    id: breathCircle
                    anchors.centerIn: parent
                    width: 170
                    height: 170
                    radius: 85
                    scale: 0.45
                    opacity: 0.92
                    gradient: Gradient {
                        GradientStop { position: 0.0; color: "#99F6E4" }
                        GradientStop { position: 0.65; color: "#2DD4BF" }
                        GradientStop { position: 1.0; color: "#0D9488" }
                    }
                }
                Column {
                    anchors.centerIn: parent
                    width: 74
                    spacing: 0
                    Label {
                        anchors.horizontalCenter: parent.horizontalCenter
                        width: parent.width
                        horizontalAlignment: Text.AlignHCenter
                        text: root.phaseLabel
                        color: "#FFFFFF"
                        font.pixelSize: 12
                        font.bold: true
                        wrapMode: Text.Wrap
                    }
                    Label {
                        anchors.horizontalCenter: parent.horizontalCenter
                        text: root.running ? ("" + root.secondsLeft) : "–"
                        color: "#FFFFFF"
                        font.pixelSize: 22
                        font.bold: true
                    }
                }
            }

            NumberAnimation {
                id: circleAnim
                target: breathCircle
                property: "scale"
                easing.type: Easing.InOutSine
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                Button {
                    text: root.running ? "End session" : "Start session"
                    Material.background: Theme.primary
                    Material.foreground: "white"
                    Layout.fillWidth: true
                    onClicked: root.running ? root.endSession() : root.startSession()
                }
                Label {
                    visible: root.cycles > 0
                    text: root.cycles + (root.cycles === 1 ? " cycle" : " cycles")
                    color: Theme.subtext; font.pixelSize: 13
                }
            }
        }
        Item { Layout.fillHeight: true }
    }
}
