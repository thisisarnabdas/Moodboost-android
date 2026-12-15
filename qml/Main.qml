import MoodboostAndroid
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    visible: true
    width: 420
    height: 800
    title: "Moodboost"
    color: Theme.bg

    Material.theme: Theme.dark ? Material.Dark : Material.Light
    Material.primary: "#0F766E"
    Material.accent: "#0F766E"
    Material.background: Theme.bg
    Material.foreground: Theme.text

    property int currentTab: 0
    property bool authHidden: false
    // Direction of the last tab switch: +1 = moving to a tab on the
    // right, -1 = moving to a tab on the left. Drives replace transitions.
    property int navDir: 1

    Binding {
        target: Theme
        property: "dark"
        value: app.darkMode
    }

    // Auto-lock the vault when the app goes to the background.
    Connections {
        target: Qt.application
        function onStateChanged(state) {
            if (state !== Qt.ApplicationActive && !app.backupPickerActive) {
                app.lockNow();
            }
        }
    }

    // Android hardware/gesture back: pop sub-pages first.
    Shortcut {
        sequence: "Back"
        enabled: stack.depth > 1 && app.vaultUnlocked
        onActivated: stack.pop()
    }

    Connections {
        target: stack
        function onDepthChanged() {
            if (stack.depth === 1) {
                win.authHidden = false;
            }
        }
    }

    function openSupportFromAuth() {
        authHidden = true;
        pushPage("SupportPage");
    }

    function popPage() {
        if (stack.depth > 1) {
            stack.pop();
        }
    }

    function pushPage(name) {
        var comp = null;
        switch (name) {
        case "InsightsPage": comp = insightsComp; break;
        case "CompanionPage": comp = companionComp; break;
        case "LibraryPage": comp = libraryComp; break;
        case "SupportPage": comp = supportComp; break;
        case "TorChatPage": comp = torChatComp; break;
        case "TicTacToePage": comp = tictactoeComp; break;
        case "MemoryPage": comp = memoryComp; break;
        case "Game2048Page": comp = game2048Comp; break;
        case "SnakePage": comp = snakeComp; break;
        case "MinesweeperPage": comp = minesweeperComp; break;
        case "TetrisPage": comp = tetrisComp; break;
        case "AchievementsPage": comp = achievementsComp; break;
        case "BreathingPage": comp = breathingComp; break;
        case "GratitudePage": comp = gratitudeComp; break;
        default: break;
        }
        if (comp) {
            stack.push(comp);
        }
    }

    function goTab(index) {
        if (index > currentTab) {
            navDir = 1;
        } else if (index < currentTab) {
            navDir = -1;
        }
        currentTab = index;
        var comps = [homeComp, journalComp, insightsComp, calmComp, tasksComp, moreComp];
        while (stack.depth > 1) {
            stack.pop();
        }
        if (stack.currentItem) {
            stack.replace(comps[index]);
        } else {
            stack.push(comps[index]);
        }
    }

    // ---- page components (created lazily by StackView -> fast start) ----
    Component { id: homeComp; HomePage { nav: win } }
    Component { id: journalComp; JournalPage { nav: win } }
    Component { id: calmComp; CalmPage { nav: win } }
    Component { id: tasksComp; TasksPage { nav: win } }
    Component { id: moreComp; MorePage { nav: win } }
    Component { id: insightsComp; InsightsPage { nav: win } }
    Component { id: companionComp; CompanionPage { nav: win } }
    Component { id: libraryComp; LibraryPage { nav: win } }
    Component { id: supportComp; SupportPage { nav: win } }
    Component { id: torChatComp; TorChatPage { nav: win } }
    Component { id: tictactoeComp; TicTacToePage { nav: win } }
    Component { id: memoryComp; MemoryPage { nav: win } }
    Component { id: game2048Comp; Game2048Page { nav: win } }
    Component { id: snakeComp; SnakePage { nav: win } }
    Component { id: minesweeperComp; MinesweeperPage { nav: win } }
    Component { id: tetrisComp; TetrisPage { nav: win } }
    Component { id: achievementsComp; AchievementsPage { nav: win } }
    Component { id: breathingComp; BreathingPage { nav: win } }
    Component { id: gratitudeComp; GratitudePage { nav: win } }

    Rectangle {
        anchors.fill: parent
        color: Theme.bg
    }

    StackView {
        id: stack
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: tabBar.top
        initialItem: homeComp

        // Directional page animations: pushing a sub-page enters from
        // the right; popping exits to the right. Tab switches follow
        // the tapped side (right tab: enter from right, exit left;
        // left tab: enter from left, exit right) via win.navDir.
        pushEnter: Transition {
            ParallelAnimation {
                NumberAnimation { property: "x"; from: stack.width; to: 0; duration: 240; easing.type: Easing.OutCubic }
                NumberAnimation { property: "opacity"; from: 0.4; to: 1.0; duration: 240 }
            }
        }
        pushExit: Transition {
            ParallelAnimation {
                NumberAnimation { property: "x"; from: 0; to: -stack.width * 0.35; duration: 240; easing.type: Easing.OutCubic }
                NumberAnimation { property: "opacity"; from: 1.0; to: 0.4; duration: 240 }
            }
        }
        popEnter: Transition {
            ParallelAnimation {
                NumberAnimation { property: "x"; from: -stack.width * 0.35; to: 0; duration: 240; easing.type: Easing.OutCubic }
                NumberAnimation { property: "opacity"; from: 0.4; to: 1.0; duration: 240 }
            }
        }
        popExit: Transition {
            ParallelAnimation {
                NumberAnimation { property: "x"; from: 0; to: stack.width; duration: 240; easing.type: Easing.OutCubic }
                NumberAnimation { property: "opacity"; from: 1.0; to: 0.4; duration: 240 }
            }
        }
        replaceEnter: Transition {
            ParallelAnimation {
                NumberAnimation {
                    property: "x"
                    from: win.navDir >= 0 ? stack.width : -stack.width
                    to: 0; duration: 260; easing.type: Easing.OutCubic
                }
                NumberAnimation { property: "opacity"; from: 0.3; to: 1.0; duration: 260 }
            }
        }
        replaceExit: Transition {
            ParallelAnimation {
                NumberAnimation {
                    property: "x"
                    from: 0
                    to: win.navDir >= 0 ? -stack.width : stack.width
                    duration: 260; easing.type: Easing.OutCubic
                }
                NumberAnimation { property: "opacity"; from: 1.0; to: 0.3; duration: 260 }
            }
        }
    }

    // Database/storage error banner (should normally stay hidden).
    Rectangle {
        visible: app.errorText.length > 0
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        height: visible ? 44 : 0
        color: Theme.danger
        z: 50
        Label {
            anchors.centerIn: parent
            width: parent.width - 24
            text: app.errorText
            color: "white"
            font.pixelSize: 13
            elide: Text.ElideRight
            horizontalAlignment: Text.AlignHCenter
        }
    }

    // ---- bottom tab bar (only on root pages) ----
    Rectangle {
        id: tabBar
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: stack.depth === 1 ? 68 : 0
        visible: height > 0
        color: Theme.card
        border.color: Theme.border
        border.width: 1

        RowLayout {
            anchors.fill: parent
            anchors.margins: 6
            spacing: 4

            Repeater {
                model: [
                    { "icon": "🏠", "label": "Home" },
                    { "icon": "▤", "label": "Journal" },
                    { "icon": "📈", "label": "Analytics" },
                    { "icon": "🎮", "label": "Games" },
                    { "icon": "☑", "label": "Tasks" },
                    { "icon": "⚙️", "label": "Settings" }
                ]
                delegate: Item {
                    id: tabItem
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    readonly property bool selected: win.currentTab === index

                    MouseArea {
                        anchors.fill: parent
                        onClicked: win.goTab(index)
                    }
                    Column {
                        anchors.centerIn: parent
                        spacing: 1
                        Text {
                            anchors.horizontalCenter: parent.horizontalCenter
                            text: modelData.icon
                            color: tabItem.selected ? Theme.primary : Theme.subtext
                            font.pixelSize: 21
                            font.bold: tabItem.selected
                        }
                        Text {
                            anchors.horizontalCenter: parent.horizontalCenter
                            text: modelData.label
                            color: tabItem.selected ? Theme.primary : Theme.subtext
                            font.pixelSize: 11
                            font.bold: tabItem.selected
                        }
                    }
                }
            }
        }
    }

    // ---- Vault auth overlay (Welcome / Create / Unlock) ----
    AuthPage {
        id: authPage
        anchors.fill: parent
        visible: !app.vaultUnlocked && !win.authHidden
        z: 100
    }
}
