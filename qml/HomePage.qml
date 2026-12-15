import MoodboostAndroid
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    id: root
    property var nav
    property string selectedMood: ""
    property bool showMoreMoods: false

    function primaryMoods() {
        var out = [];
        for (var i = 0; i < app.moodDefinitions.length; ++i) {
            if (app.moodDefinitions[i].primary) {
                out.push(app.moodDefinitions[i]);
            }
        }
        return out;
    }

    function secondaryMoods() {
        var out = [];
        for (var i = 0; i < app.moodDefinitions.length; ++i) {
            if (!app.moodDefinitions[i].primary) {
                out.push(app.moodDefinitions[i]);
            }
        }
        return out;
    }

    function moodLabelFor(key) {
        for (var i = 0; i < app.moodDefinitions.length; ++i) {
            if (app.moodDefinitions[i].key === key) {
                return app.moodDefinitions[i].label;
            }
        }
        return "";
    }

    function badgeFor(mediaType) {
        var mt = ("" + mediaType).toLowerCase();
        if (mt === "texts") return "📖 Book";
        if (mt === "movies") return "🎬 Video";
        if (mt === "audio") return "🎧 Audio";
        return "✨ Pick";
    }

    function thumbEmoji(mediaType) {
        var mt = ("" + mediaType).toLowerCase();
        if (mt === "texts") return "📖";
        if (mt === "movies") return "🎬";
        if (mt === "audio") return "🎧";
        return "✨";
    }

    Component.onCompleted: {
        selectedMood = app.todayMoodKey;
        // Auto-load mood-matched suggestions (desktop Home behaviour).
        if (app.libraryItems.length === 0 && !app.libraryBusy) {
            app.searchLibrary("", app.todayMoodKey);
        }
    }

    Component {
        id: homeMoodCellComp

        Rectangle {
            id: moodCell
            required property var modelData
            readonly property bool picked: root.selectedMood === modelData.key
            Layout.fillWidth: true
            implicitHeight: 72
            radius: 14
            color: picked ? Theme.primarySoft : Theme.chip
            border.color: picked ? Theme.primary : Theme.border
            border.width: picked ? 2 : 1
            Column {
                anchors.centerIn: parent
                spacing: 2
                Text { text: moodCell.modelData.emoji; font.pixelSize: 26; anchors.horizontalCenter: parent.horizontalCenter }
                Text { text: moodCell.modelData.label; color: Theme.text; font.pixelSize: 12; anchors.horizontalCenter: parent.horizontalCenter }
            }
            MouseArea {
                anchors.fill: parent
                onClicked: root.selectedMood = moodCell.modelData.key
            }
        }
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

            ColumnLayout {
                spacing: 2
                Layout.fillWidth: true
                Label {
                    text: app.displayName.length > 0 ? "Welcome, " + app.displayName : "Moodboost"
                    color: Theme.text
                    font.pixelSize: 26
                    font.bold: true
                }
                Label {
                    text: Qt.formatDate(new Date(), "dddd d MMMM")
                    color: Theme.subtext
                    font.pixelSize: 14
                }
            }

            // Daily affirmation
            Card {
                Layout.fillWidth: true
                Label { text: "Today's affirmation"; color: Theme.subtext; font.pixelSize: 13; font.bold: true }
                Label {
                    text: "“" + app.dailyAffirmation + "”"
                    color: Theme.text; font.pixelSize: 16
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                RowLayout {
                    Layout.fillWidth: true
                    Button {
                        text: "🔄 New affirmation"
                        flat: true
                        onClicked: app.refreshAffirmation()
                    }
                    Item { Layout.fillWidth: true }
                }
            }

            // Streak / totals strip
            Card {
                Layout.fillWidth: true
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    ColumnLayout {
                        Layout.fillWidth: true
                        Label { text: "🔥"; font.pixelSize: 22; Layout.alignment: Qt.AlignHCenter }
                        Label {
                            text: app.streakDays + (app.streakDays === 1 ? " day" : " days")
                            color: Theme.text; font.pixelSize: 15; font.bold: true
                            Layout.alignment: Qt.AlignHCenter
                        }
                        Label { text: "streak"; color: Theme.subtext; font.pixelSize: 12; Layout.alignment: Qt.AlignHCenter }
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        Label { text: "🏅"; font.pixelSize: 22; Layout.alignment: Qt.AlignHCenter }
                        Label { text: "" + app.longestStreak; color: Theme.text; font.pixelSize: 15; font.bold: true; Layout.alignment: Qt.AlignHCenter }
                        Label { text: "longest"; color: Theme.subtext; font.pixelSize: 12; Layout.alignment: Qt.AlignHCenter }
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        Label { text: "🌱"; font.pixelSize: 22; Layout.alignment: Qt.AlignHCenter }
                        Label { text: "" + app.totalEntries; color: Theme.text; font.pixelSize: 15; font.bold: true; Layout.alignment: Qt.AlignHCenter }
                        Label { text: "check-ins"; color: Theme.subtext; font.pixelSize: 12; Layout.alignment: Qt.AlignHCenter }
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        Label { text: "☑"; font.pixelSize: 22; Layout.alignment: Qt.AlignHCenter }
                        Label { text: "" + app.openTasks; color: Theme.text; font.pixelSize: 15; font.bold: true; Layout.alignment: Qt.AlignHCenter }
                        Label { text: "open tasks"; color: Theme.subtext; font.pixelSize: 12; Layout.alignment: Qt.AlignHCenter }
                    }
                }
            }

            // Highlighted dashboard shortcuts: AI companion and Tor chat
            // live here on Home (desktop parity), not in the tab bar.
            RowLayout {
                Layout.fillWidth: true
                spacing: 12

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 174
                    radius: 18
                    color: Theme.primarySoft
                    border.color: Theme.primary
                    border.width: 1.5

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 12
                        spacing: 4
                        Text { text: "💬"; font.pixelSize: 26 }
                        Label {
                            text: "AI Companion"
                            color: Theme.text; font.pixelSize: 15; font.bold: true
                            wrapMode: Text.Wrap; Layout.fillWidth: true
                        }
                        Label {
                            text: "Private on-device companion. No cloud, no account."
                            color: Theme.subtext; font.pixelSize: 11; wrapMode: Text.Wrap
                            Layout.fillWidth: true
                        }
                        Item { Layout.fillHeight: true }
                        Label {
                            text: "Tap to open ›"
                            color: Theme.primary; font.pixelSize: 12; font.bold: true
                        }
                    }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: root.nav.pushPage("CompanionPage")
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 174
                    radius: 18
                    color: Theme.card
                    border.color: Theme.accent
                    border.width: 1.5

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 12
                        spacing: 4
                        Text { text: "🧅"; font.pixelSize: 26 }
                        Label {
                            text: "Anonymous Tor chat"
                            color: Theme.text; font.pixelSize: 15; font.bold: true
                            wrapMode: Text.Wrap; Layout.fillWidth: true
                        }
                        Label {
                            text: "Fresh onion address each time. No names."
                            color: Theme.subtext; font.pixelSize: 11; wrapMode: Text.Wrap
                            Layout.fillWidth: true
                        }
                        Item { Layout.fillHeight: true }
                        Label {
                            text: "Tap to open ›"
                            color: Theme.primary; font.pixelSize: 12; font.bold: true
                        }
                    }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: root.nav.pushPage("TorChatPage")
                    }
                }
            }

            // Daily check-in
            Card {
                Layout.fillWidth: true
                spacing: 12
                Label {
                    text: "How are you feeling?"
                    color: Theme.text; font.pixelSize: 18; font.bold: true
                }
                // Primary moods first; the rest sit behind the same
                // "Show more emotions" toggle as the Journal logger.
                GridLayout {
                    columns: 4
                    columnSpacing: 8
                    rowSpacing: 8
                    Layout.fillWidth: true
                    Repeater {
                        model: root.primaryMoods()
                        delegate: homeMoodCellComp
                    }
                }
                GridLayout {
                    columns: 4
                    columnSpacing: 8
                    rowSpacing: 8
                    Layout.fillWidth: true
                    visible: root.showMoreMoods
                    Repeater {
                        model: root.secondaryMoods()
                        delegate: homeMoodCellComp
                    }
                }
                Button {
                    text: root.showMoreMoods ? "Show fewer emotions" : "Show more emotions"
                    flat: true
                    checkable: true
                    checked: root.showMoreMoods
                    Material.foreground: Theme.primary
                    onClicked: root.showMoreMoods = !root.showMoreMoods
                    Layout.alignment: Qt.AlignRight
                }
                TextField {
                    id: noteField
                    Layout.fillWidth: true
                    placeholderText: "Add a note (optional, just for you)"
                }
                Button {
                    text: "Save check-in"
                    Layout.fillWidth: true
                    enabled: root.selectedMood.length > 0
                    Material.background: Theme.primary
                    Material.foreground: "white"
                    onClicked: {
                        if (app.addMood(root.selectedMood, noteField.text)) {
                            noteField.text = "";
                            // Refresh mood-matched suggestions for the new mood.
                            app.searchLibrary("", root.selectedMood);
                        }
                    }
                }
                Label {
                    visible: app.todayMoodKey.length > 0
                    text: "Logged today. You can log another moment any time."
                    color: Theme.subtext; font.pixelSize: 12
                }
            }

            // Mood-matched suggestions (desktop HomeWidget parity)
            Card {
                Layout.fillWidth: true
                spacing: 8

                Label {
                    text: "Suggested for your mood"
                    color: Theme.text; font.pixelSize: 16; font.bold: true
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Rectangle {
                        implicitWidth: moodBadge.implicitWidth + 16
                        implicitHeight: 24
                        radius: 12
                        color: Theme.primarySoft
                        Text {
                            id: moodBadge
                            anchors.centerIn: parent
                            text: app.todayMoodKey.length > 0 ? root.moodLabelFor(app.todayMoodKey) : "General wellness"
                            color: Theme.text; font.pixelSize: 11
                        }
                    }
                    Button {
                        text: "Refresh"
                        flat: true
                        enabled: !app.libraryBusy
                        onClicked: app.searchLibrary("", app.todayMoodKey)
                    }
                }

                Label {
                    visible: app.libraryBusy
                    text: "Finding books, talks and audio for your mood on archive.org…"
                    color: Theme.subtext; font.pixelSize: 12; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                Label {
                    visible: !app.libraryBusy && app.libraryError.length > 0 && app.libraryItems.length === 0
                    text: app.libraryError + " Suggestions need internet; everything else works offline."
                    color: Theme.subtext; font.pixelSize: 12; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                Label {
                    visible: !app.libraryBusy && app.libraryItems.length === 0 && app.libraryError.length === 0
                    text: "Books, quotes, songs, motivational speeches, and calming videos tailored to your latest mood. Tap Refresh to load."
                    color: Theme.subtext; font.pixelSize: 12; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }

                Repeater {
                    model: app.libraryItems.slice(0, 4)
                    delegate: ItemDelegate {
                        id: suggRow
                        required property var modelData
                        Layout.fillWidth: true
                        contentItem: RowLayout {
                            spacing: 10
                            Rectangle {
                                Layout.preferredWidth: 56
                                Layout.preferredHeight: 56
                                radius: 10
                                color: Theme.chip
                                border.color: Theme.border
                                border.width: 1
                                clip: true
                                Text {
                                    anchors.centerIn: parent
                                    text: root.thumbEmoji(suggRow.modelData.mediaType)
                                    font.pixelSize: 24
                                }
                                Image {
                                    id: suggThumb
                                    anchors.fill: parent
                                    anchors.margins: 1
                                    source: suggRow.modelData.thumbnail !== undefined ? suggRow.modelData.thumbnail : ""
                                    fillMode: Image.PreserveAspectCrop
                                    asynchronous: true
                                    visible: status === Image.Ready
                                }
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2
                                Label {
                                    text: root.badgeFor(suggRow.modelData.mediaType)
                                    color: Theme.primary; font.pixelSize: 11; font.bold: true
                                }
                                Label {
                                    text: suggRow.modelData.title
                                    color: Theme.text; font.pixelSize: 14
                                    wrapMode: Text.Wrap
                                    maximumLineCount: 2
                                    elide: Text.ElideRight
                                    Layout.fillWidth: true
                                }
                            }
                            Text {
                                text: "›"
                                color: Theme.primary; font.pixelSize: 16
                            }
                        }
                        onClicked: app.openUrl(suggRow.modelData.url)
                    }
                }

                ItemDelegate {
                    Layout.fillWidth: true
                    text: "Browse Library →"
                    font.pixelSize: 14
                    onClicked: root.nav.pushPage("LibraryPage")
                }
            }

            // Quick links
            Card {
                Layout.fillWidth: true
                spacing: 4
                Label { text: "Explore"; color: Theme.text; font.pixelSize: 17; font.bold: true }
                Repeater {
                    model: [
                        { "t": "📈  Analytics and patterns", "tab": 2 },
                        { "t": "📚  Library matched to my mood", "p": "LibraryPage" },
                        { "t": "🎮  Games, breathing and gratitude", "tab": 3 },
                        { "t": "🆘  Support and helplines", "p": "SupportPage" }
                    ]
                    delegate: ItemDelegate {
                        id: linkRow
                        required property var modelData
                        Layout.fillWidth: true
                        text: modelData.t
                        font.pixelSize: 15
                        onClicked: {
                            if (modelData.tab !== undefined) {
                                root.nav.goTab(modelData.tab);
                            } else {
                                root.nav.pushPage(modelData.p);
                            }
                        }
                    }
                }
            }

            // Recent entries
            Label {
                text: "Recent check-ins"
                color: Theme.text; font.pixelSize: 17; font.bold: true
                visible: app.moodEntries.length > 0
            }
            Repeater {
                model: app.moodEntries.slice(0, 3)
                delegate: Card {
                    id: recentCard
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 2
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        Text { text: recentCard.modelData.emoji; font.pixelSize: 26 }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0
                            Label {
                                text: recentCard.modelData.label
                                color: Theme.text; font.pixelSize: 15; font.bold: true
                            }
                            Label {
                                text: recentCard.modelData.dateLabel + " · " + recentCard.modelData.timeLabel
                                color: Theme.subtext; font.pixelSize: 12
                            }
                            Label {
                                visible: recentCard.modelData.note.length > 0
                                text: recentCard.modelData.note
                                color: Theme.text; font.pixelSize: 13
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }
                        }
                    }
                }
            }

            Label {
                visible: app.moodEntries.length === 0
                text: "Your check-ins will appear here. No account and no tracking. Everything stays on this phone."
                color: Theme.subtext; font.pixelSize: 13; wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
        }
    }
}
