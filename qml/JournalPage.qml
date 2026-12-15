import MoodboostAndroid
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Desktop MoodJournalWidget parity: log a check-in right here (primary
// moods first, more behind a toggle), optional note, opt-in AI reflection
// that is previewed before saving, and a tappable history where each
// entry can be edited or deleted (with confirmation).
Item {
    id: root
    property var nav
    property string selectedMood: ""
    property bool showMore: false
    property string badgeOverride: ""
    property bool reflectionSaved: false

    // The entry the Reflect button acts on (desktop m_lastLoggedEntryId).
    readonly property string lastNote: {
        var id = app.lastMoodEntryId;
        if (id <= 0) {
            return "";
        }
        for (var i = 0; i < app.moodEntries.length; ++i) {
            if (app.moodEntries[i].id === id) {
                return app.moodEntries[i].note || "";
            }
        }
        return "";
    }
    readonly property bool canReflect: app.lastMoodEntryId > 0
                                       && root.lastNote.trim().length > 0
                                       && app.aiCompanion.activeDownloaded

    // Edit overlay state
    property int editEntryId: 0
    property string editMoodKey: ""
    property int pendingDeleteId: 0

    function moodLabelFor(key) {
        for (var i = 0; i < app.moodDefinitions.length; ++i) {
            if (app.moodDefinitions[i].key === key) {
                return app.moodDefinitions[i].label;
            }
        }
        return "";
    }

    function moodEmojiFor(key) {
        for (var i = 0; i < app.moodDefinitions.length; ++i) {
            if (app.moodDefinitions[i].key === key) {
                return app.moodDefinitions[i].emoji;
            }
        }
        return "";
    }

    function badgeText() {
        if (root.badgeOverride.length > 0) {
            return root.badgeOverride;
        }
        if (root.selectedMood.length > 0) {
            return "Selected: " + root.moodEmojiFor(root.selectedMood) + " " + root.moodLabelFor(root.selectedMood);
        }
        return "Select a mood";
    }

    function saveEntry() {
        var key = root.selectedMood;
        var note = noteArea.text;
        if (app.addMood(key, note)) {
            noteArea.text = "";
            root.selectedMood = "";
            root.badgeOverride = "Entry saved!";
            root.reflectionSaved = false;
            // Desktop hides any previous reflection card on a new save.
            if (app.moodReflectionPreview.length > 0 || app.moodReflectionBusy) {
                app.dismissMoodReflection();
            }
            // Same refresh Home does after a check-in.
            app.searchLibrary("", key);
        }
    }

    function openEdit(entry) {
        root.editEntryId = entry.id;
        root.editMoodKey = entry.moodKey;
        editNoteArea.text = entry.note || "";
        editOverlay.visible = true;
    }

    function saveEdit() {
        if (root.editMoodKey.length === 0) {
            return;
        }
        if (app.updateMood(root.editEntryId, root.editMoodKey, editNoteArea.text)) {
            editOverlay.visible = false;
        }
    }

    function openDeleteConfirm(entry) {
        root.pendingDeleteId = entry.id;
        deleteDialog.open();
    }

    Connections {
        target: app
        function onDataChanged() {
            if (!app.vaultUnlocked) {
                // Desktop clearForLock: note, selection and reflection go.
                root.selectedMood = "";
                noteArea.text = "";
                root.showMore = false;
                root.badgeOverride = "";
                root.reflectionSaved = false;
                editOverlay.visible = false;
            }
        }
    }

    // Mood cell for the logger grids (drives root.selectedMood).
    Component {
        id: moodCellComp

        Rectangle {
            id: cell
            required property var modelData
            readonly property bool picked: root.selectedMood === modelData.key
            Layout.fillWidth: true
            implicitHeight: 60
            radius: 12
            color: picked ? Theme.primarySoft : Theme.chip
            border.color: picked ? Theme.primary : Theme.border
            border.width: picked ? 2 : 1
            Column {
                anchors.centerIn: parent
                spacing: 1
                Text {
                    text: cell.modelData.emoji; font.pixelSize: 22
                    anchors.horizontalCenter: parent.horizontalCenter
                }
                Text {
                    text: cell.modelData.label; color: Theme.text; font.pixelSize: 11
                    anchors.horizontalCenter: parent.horizontalCenter
                }
            }
            MouseArea {
                anchors.fill: parent
                onClicked: {
                    root.selectedMood = cell.modelData.key;
                    root.badgeOverride = "";
                }
            }
        }
    }

    // Mood cell for the edit form grid (drives root.editMoodKey).
    Component {
        id: editMoodCellComp

        Rectangle {
            id: editCell
            required property var modelData
            readonly property bool picked: root.editMoodKey === modelData.key
            Layout.fillWidth: true
            implicitHeight: 60
            radius: 12
            color: picked ? Theme.primarySoft : Theme.chip
            border.color: picked ? Theme.primary : Theme.border
            border.width: picked ? 2 : 1
            Column {
                anchors.centerIn: parent
                spacing: 1
                Text {
                    text: editCell.modelData.emoji; font.pixelSize: 22
                    anchors.horizontalCenter: parent.horizontalCenter
                }
                Text {
                    text: editCell.modelData.label; color: Theme.text; font.pixelSize: 11
                    anchors.horizontalCenter: parent.horizontalCenter
                }
            }
            MouseArea {
                anchors.fill: parent
                onClicked: root.editMoodKey = editCell.modelData.key
            }
        }
    }

    // One scrolling page: the history list is embedded (not separately
    // scrollable) so the page keeps scrolling even when the reflection
    // card is showing above the history.
    Flickable {
        anchors.fill: parent
        contentHeight: pageCol.implicitHeight + 16
        clip: true

    ColumnLayout {
        id: pageCol
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        spacing: 0

        PageHeader {
            title: "Journal"
            Layout.fillWidth: true
        }

        Label {
            text: app.totalEntries + " check-ins · 🔥 " + app.streakDays + "-day streak"
            color: Theme.subtext
            font.pixelSize: 13
            Layout.leftMargin: 16
            Layout.bottomMargin: 6
        }

        // Mood logger (desktop logger card)
        Card {
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.bottomMargin: 10
            Layout.fillWidth: true
            spacing: 10

            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Label {
                    text: "How are you feeling right now?"
                    color: Theme.text; font.pixelSize: 16; font.bold: true
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                Rectangle {
                    implicitWidth: badgeLbl.implicitWidth + 16
                    implicitHeight: 24
                    radius: 12
                    color: root.selectedMood.length > 0 || root.badgeOverride.length > 0 ? Theme.primarySoft : Theme.chip
                    Text {
                        id: badgeLbl
                        anchors.centerIn: parent
                        text: root.badgeText()
                        color: Theme.text; font.pixelSize: 11
                    }
                }
            }

            GridLayout {
                columns: 5
                columnSpacing: 8
                rowSpacing: 8
                Layout.fillWidth: true
                visible: root.primaryMoods().length > 0
                Repeater {
                    model: root.primaryMoods()
                    delegate: moodCellComp
                }
            }

            GridLayout {
                columns: 5
                columnSpacing: 8
                rowSpacing: 8
                Layout.fillWidth: true
                visible: root.showMore && root.secondaryMoods().length > 0
                Repeater {
                    model: root.secondaryMoods()
                    delegate: moodCellComp
                }
            }

            Button {
                text: root.showMore ? "Show fewer emotions" : "Show more emotions"
                flat: true
                checkable: true
                checked: root.showMore
                Material.foreground: Theme.primary
                onClicked: root.showMore = !root.showMore
                Layout.alignment: Qt.AlignRight
            }

            TextArea {
                id: noteArea
                Layout.fillWidth: true
                Layout.preferredHeight: 84
                Material.accent: Theme.primary
                placeholderText: "Write about what's on your mind (optional)…"
                wrapMode: TextArea.Wrap
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Button {
                    text: app.moodReflectionBusy ? "Reflecting…" : "Reflect with Local AI"
                    flat: true
                    visible: root.canReflect
                    enabled: !app.moodReflectionBusy
                    Material.foreground: Theme.primary
                    onClicked: {
                        root.reflectionSaved = false;
                        app.reflectMood(app.lastMoodEntryId, root.lastNote);
                    }
                }
                Item { Layout.fillWidth: true }
                Button {
                    text: "Save Entry"
                    enabled: root.selectedMood.length > 0
                    Material.background: Theme.primary
                    Material.foreground: "white"
                    onClicked: root.saveEntry()
                }
            }
        }

        // Optional AI reflection (desktop reflection card: preview first,
        // then Save or Dismiss; never automatic)
        Card {
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.bottomMargin: 10
            Layout.fillWidth: true
            visible: app.moodReflectionBusy || app.moodReflectionPreview.length > 0 || root.reflectionSaved
            spacing: 8

            Label {
                text: "Private Local Reflection"
                color: Theme.text; font.pixelSize: 16; font.bold: true
            }
            Label {
                text: app.moodReflectionBusy ? "Generating a gentle reflection locally…"
                                             : app.moodReflectionPreview
                color: Theme.text; font.pixelSize: 14
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            Button {
                text: "Open Support Resources"
                visible: app.moodReflectionCrisis && !app.moodReflectionBusy
                Material.background: Theme.primary
                Material.foreground: "white"
                Layout.fillWidth: true
                onClicked: root.nav.pushPage("SupportPage")
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Button {
                    text: root.reflectionSaved ? "Saved" : "Save reflection"
                    enabled: !root.reflectionSaved && !app.moodReflectionBusy
                             && app.moodReflectionPreview.trim().length > 0
                    Material.background: Theme.primary
                    Material.foreground: "white"
                    onClicked: {
                        if (app.saveMoodReflection(app.lastMoodEntryId, app.moodReflectionPreview)) {
                            root.reflectionSaved = true;
                        }
                    }
                }
                Button {
                    text: "Dismiss"
                    flat: true
                    onClicked: {
                        app.dismissMoodReflection();
                        root.reflectionSaved = false;
                    }
                }
            }
        }

        RowLayout {
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.bottomMargin: 6
            Layout.fillWidth: true
            spacing: 8
            Label {
                text: "Journal History"
                color: Theme.text; font.pixelSize: 16; font.bold: true
            }
            Item { Layout.fillWidth: true }
            Label {
                text: "Tap an entry to edit · × to delete"
                color: Theme.subtext; font.pixelSize: 12
            }
        }

        ListView {
            id: list
            Layout.fillWidth: true
            Layout.preferredHeight: Math.max(list.contentHeight, 140)
            interactive: false
            clip: true
            spacing: 10
            topMargin: 4
            bottomMargin: 16
            leftMargin: 16
            rightMargin: 16
            model: app.moodEntries

            delegate: Item {
                id: entryWrap
                required property var modelData
                width: ListView.view.width - 32
                implicitHeight: entryCard.implicitHeight

                // Tap the entry to edit it (desktop right-click Edit).
                // The delete button sits above this area.
                MouseArea {
                    anchors.fill: parent
                    onClicked: root.openEdit(entryWrap.modelData)
                }

                Card {
                    id: entryCard
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    spacing: 4

                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.rightMargin: 44
                        spacing: 2

                        // Desktop entry header: emoji beside the mood name
                        // on one line, date and time at the right.
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Text {
                                text: entryWrap.modelData.emoji; font.pixelSize: 24
                                Layout.alignment: Qt.AlignVCenter
                            }
                            Label {
                                text: entryWrap.modelData.label
                                color: Theme.text; font.pixelSize: 17; font.bold: true
                                Layout.alignment: Qt.AlignVCenter
                            }
                            Item { Layout.fillWidth: true }
                            Label {
                                text: entryWrap.modelData.dateLabel + " · " + entryWrap.modelData.timeLabel
                                color: Theme.subtext; font.pixelSize: 12
                                Layout.alignment: Qt.AlignVCenter
                            }
                        }
                        Label {
                            visible: entryWrap.modelData.note && entryWrap.modelData.note.length > 0
                            text: entryWrap.modelData.note
                            color: Theme.text; font.pixelSize: 14
                            wrapMode: Text.Wrap
                            Layout.fillWidth: true
                        }
                        Label {
                            visible: entryWrap.modelData.reflection && entryWrap.modelData.reflection.length > 0
                            text: "Reflection: " + entryWrap.modelData.reflection
                            color: Theme.primary; font.pixelSize: 13; font.italic: true
                            wrapMode: Text.Wrap
                            Layout.fillWidth: true
                        }
                    }
                }

                Item {
                    anchors.top: parent.top
                    anchors.right: parent.right
                    anchors.topMargin: 8
                    anchors.rightMargin: 6
                    width: 40
                    height: 40

                    Rectangle {
                        anchors.fill: parent
                        radius: 20
                        color: deleteArea.pressed ? Theme.chip : "transparent"
                    }
                    Text {
                        anchors.centerIn: parent
                        text: "×"
                        color: Theme.subtext
                        font.pixelSize: 22
                        font.bold: true
                    }
                    MouseArea {
                        id: deleteArea
                        anchors.fill: parent
                        onClicked: root.openDeleteConfirm(entryWrap.modelData)
                    }
                }
            }

            Label {
                anchors.centerIn: parent
                visible: app.moodEntries.length === 0
                width: parent.width - 64
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: "No check-ins yet 🌱\nPick a mood above and save your first entry. Small honest moments build a streak."
                color: Theme.subtext
                font.pixelSize: 15
            }
        }
    }
    }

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

    // Edit entry form (desktop Edit Mood Entry dialog), as an overlay page.
    Rectangle {
        id: editOverlay
        anchors.fill: parent
        visible: false
        color: "#66000000"

        MouseArea {
            anchors.fill: parent
            onClicked: editOverlay.visible = false
        }

        Rectangle {
            anchors.centerIn: parent
            width: Math.min(parent.width - 32, 420)
            height: Math.min(editCol.implicitHeight + 32, parent.height - 64)
            radius: Theme.radius
            color: Theme.card
            border.color: Theme.border
            border.width: 1

            Flickable {
                anchors.fill: parent
                anchors.margins: 16
                contentHeight: editCol.implicitHeight
                clip: true

                ColumnLayout {
                    id: editCol
                    width: parent.width
                    spacing: 8

                    Label {
                        text: "Edit Mood Entry"
                        color: Theme.text; font.pixelSize: 18; font.bold: true
                    }
                    Label {
                        text: "Mood:"
                        color: Theme.subtext; font.pixelSize: 13
                    }
                    GridLayout {
                        columns: 4
                        columnSpacing: 8
                        rowSpacing: 8
                        Layout.fillWidth: true
                        Repeater {
                            model: app.moodDefinitions
                            delegate: editMoodCellComp
                        }
                    }
                    Label {
                        text: "Note:"
                        color: Theme.subtext; font.pixelSize: 13
                    }
                    TextArea {
                        id: editNoteArea
                        Layout.fillWidth: true
                        Layout.preferredHeight: 84
                        Material.accent: Theme.primary
                        placeholderText: "Write about what's on your mind (optional)…"
                        wrapMode: TextArea.Wrap
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Item { Layout.fillWidth: true }
                        Button {
                            text: "Cancel"
                            flat: true
                            onClicked: editOverlay.visible = false
                        }
                        Button {
                            text: "Save"
                            Material.background: Theme.primary
                            Material.foreground: "white"
                            onClicked: root.saveEdit()
                        }
                    }
                }
            }
        }
    }

    Dialog {
        id: deleteDialog
        modal: true
        title: "Delete Mood Entry"
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 360)
        standardButtons: Dialog.Yes | Dialog.No
        onAccepted: app.deleteMood(root.pendingDeleteId)
        Label {
            text: "Delete this mood entry permanently from your encrypted vault?"
            wrapMode: Text.Wrap
            width: parent.width
        }
    }
}
