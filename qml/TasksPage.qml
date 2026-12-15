import MoodboostAndroid
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Desktop TasksWidget parity: Pomodoro focus timer, quick add, filter
// chips (All / Today / Upcoming / Done), search over title/notes/tags,
// four sort modes, manual reorder, full edit dialog, delete confirm.
// Manual reorder works only in All + Manual sort + empty search, like
// desktop drag-and-drop; here it uses up/down arrows on each task.
Item {
    id: root
    property var nav
    property int filter: 0 // 0 all, 1 today, 2 upcoming, 3 done
    property int sortMode: 0 // 0 manual, 1 due date, 2 priority, 3 created
    property string searchText: ""
    property int newPriority: 1
    property var doneCount: 0
    property var totalCount: 0
    property int focusTaskId: -1
    readonly property bool reorderAllowed: root.filter === 0 && root.sortMode === 0
                                           && root.searchText.trim().length === 0

    // Pomodoro (desktop TasksWidget: 25 focus / 5 short / 15 long break)
    property int pomodoroPhase: 0 // 0 focus, 1 short break, 2 long break
    property int pomodoroRemainingSec: 25 * 60
    property int pomodoroCycles: 0
    property bool pomodoroRunning: false
    property string pomodoroMessage: ""

    // Edit overlay state
    property int editTaskId: 0
    property int editPriority: 1
    property string editError: ""
    property int pendingDeleteId: 0

    function isoToday() {
        var d = new Date();
        var mm = ("0" + (d.getMonth() + 1)).slice(-2);
        var dd = ("0" + d.getDate()).slice(-2);
        return d.getFullYear() + "-" + mm + "-" + dd;
    }

    function isValidIsoDate(s) {
        if (!/^\d{4}-\d{2}-\d{2}$/.test(s)) {
            return false;
        }
        var p = s.split("-");
        var d = new Date(Date.UTC(parseInt(p[0], 10), parseInt(p[1], 10) - 1, parseInt(p[2], 10)));
        return d.getUTCFullYear() === parseInt(p[0], 10)
            && d.getUTCMonth() === parseInt(p[1], 10) - 1
            && d.getUTCDate() === parseInt(p[2], 10);
    }

    function hasValidDue(task) {
        return task.dueDate && root.isValidIsoDate(task.dueDate);
    }

    // Desktop TaskFilterProxyModel::lessThan, ported 1:1.
    function manualCompare(a, b) {
        if (a.sortOrder !== b.sortOrder) {
            return a.sortOrder - b.sortOrder;
        }
        return a.id - b.id;
    }

    function taskCompare(a, b) {
        if (root.sortMode === 1) { // Due Date
            var av = root.hasValidDue(a), bv = root.hasValidDue(b);
            if (av !== bv) {
                return av ? -1 : 1;
            }
            if (av && a.dueDate !== b.dueDate) {
                return a.dueDate < b.dueDate ? -1 : 1;
            }
            if (a.priority !== b.priority) {
                return b.priority - a.priority;
            }
            return root.manualCompare(a, b);
        }
        if (root.sortMode === 2) { // Priority
            if (a.priority !== b.priority) {
                return b.priority - a.priority;
            }
            var av2 = root.hasValidDue(a), bv2 = root.hasValidDue(b);
            if (av2 !== bv2) {
                return av2 ? -1 : 1;
            }
            if (av2 && a.dueDate !== b.dueDate) {
                return a.dueDate < b.dueDate ? -1 : 1;
            }
            return root.manualCompare(a, b);
        }
        if (root.sortMode === 3) { // Created (newest first)
            if (a.createdAt !== b.createdAt) {
                return b.createdAt - a.createdAt;
            }
            return b.id - a.id;
        }
        return root.manualCompare(a, b); // Manual
    }

    // Desktop TaskFilterProxyModel::filterAcceptsRow, ported 1:1.
    function visibleTasks() {
        var t = root.isoToday();
        var q = root.searchText.trim().toLowerCase();
        var out = [];
        for (var i = 0; i < app.tasks.length; ++i) {
            var task = app.tasks[i];
            if (root.filter === 1) { // Today: open, has due date due today or earlier
                if (task.isCompleted || !root.hasValidDue(task) || task.dueDate > t) {
                    continue;
                }
            } else if (root.filter === 2) { // Upcoming: open, due after today
                if (task.isCompleted || !root.hasValidDue(task) || task.dueDate <= t) {
                    continue;
                }
            } else if (root.filter === 3) { // Done
                if (!task.isCompleted) {
                    continue;
                }
            }
            if (q.length > 0) {
                var hay = ((task.title || "") + "\n" + (task.notes || "") + "\n" + (task.tags || "")).toLowerCase();
                if (hay.indexOf(q) < 0) {
                    continue;
                }
            }
            out.push(task);
        }
        out.sort(root.taskCompare);
        return out;
    }

    function taskIndexInVisible(id) {
        var vis = root.visibleTasks();
        for (var i = 0; i < vis.length; ++i) {
            if (vis[i].id === id) {
                return i;
            }
        }
        return -1;
    }

    function titleOfTask(id) {
        for (var i = 0; i < app.tasks.length; ++i) {
            if (app.tasks[i].id === id) {
                return app.tasks[i].title;
            }
        }
        return "";
    }

    function moveTask(id, delta) {
        var vis = root.visibleTasks();
        var ids = [];
        var idx = -1;
        for (var i = 0; i < vis.length; ++i) {
            ids.push(vis[i].id);
            if (vis[i].id === id) {
                idx = i;
            }
        }
        if (idx < 0) {
            return;
        }
        var j = idx + delta;
        if (j < 0 || j >= ids.length) {
            return;
        }
        var tmp = ids[idx];
        ids[idx] = ids[j];
        ids[j] = tmp;
        app.reorderTasks(ids);
    }

    function refreshCounts() {
        totalCount = app.tasks.length;
        doneCount = 0;
        for (var i = 0; i < app.tasks.length; ++i) {
            if (app.tasks[i].isCompleted) {
                doneCount++;
            }
        }
    }

    // ---- Pomodoro --------------------------------------------------------

    function phaseName() {
        return root.pomodoroPhase === 0 ? "Focus" : root.pomodoroPhase === 1 ? "Short Break" : "Long Break";
    }

    function clockText() {
        var mins = Math.floor(root.pomodoroRemainingSec / 60);
        var secs = root.pomodoroRemainingSec % 60;
        var mm = ("0" + mins).slice(-2), ss = ("0" + secs).slice(-2);
        return root.phaseName() + "  •  " + mm + ":" + ss + "   (Cycles: " + root.pomodoroCycles + ")";
    }

    function resetPomodoro() {
        root.pomodoroRunning = false;
        root.pomodoroPhase = 0;
        root.pomodoroRemainingSec = 25 * 60;
        root.pomodoroCycles = 0;
        root.pomodoroMessage = "";
    }

    function onPomodoroTick() {
        if (root.pomodoroRemainingSec > 0) {
            root.pomodoroRemainingSec--;
        }
        if (root.pomodoroRemainingSec <= 0) {
            root.pomodoroRunning = false;
            if (root.pomodoroPhase === 0) {
                root.pomodoroCycles++;
                if (root.pomodoroCycles % 4 === 0) {
                    root.pomodoroPhase = 2;
                    root.pomodoroRemainingSec = 15 * 60;
                    root.pomodoroMessage = "4 focus cycles complete! Time for a 15-minute break.";
                } else {
                    root.pomodoroPhase = 1;
                    root.pomodoroRemainingSec = 5 * 60;
                    root.pomodoroMessage = "Focus session complete! Time for a 5-minute break.";
                }
            } else {
                root.pomodoroPhase = 0;
                root.pomodoroRemainingSec = 25 * 60;
                root.pomodoroMessage = "Break finished! Ready for your next focus session.";
            }
        }
    }

    Timer {
        interval: 1000
        running: root.pomodoroRunning
        repeat: true
        onTriggered: root.onPomodoroTick()
    }

    // ---- Edit overlay ----------------------------------------------------

    function openEdit(task) {
        root.editTaskId = task.id;
        root.editError = "";
        editTitleField.text = task.title || "";
        editNotesArea.text = task.notes || "";
        editDueCheck.checked = !!(task.dueDate && task.dueDate.length > 0);
        editDueField.text = (task.dueDate && task.dueDate.length > 0) ? task.dueDate : root.isoToday();
        root.editPriority = task.priority;
        editTagsField.text = task.tags || "";
        editDoneCheck.checked = !!task.isCompleted;
        editOverlay.visible = true;
    }

    function saveEdit() {
        var title = editTitleField.text.trim();
        if (title.length === 0) {
            root.editError = "Please enter a task title.";
            return;
        }
        var due = "";
        if (editDueCheck.checked) {
            due = editDueField.text.trim();
            if (!root.isValidIsoDate(due)) {
                root.editError = "Please enter the due date as YYYY-MM-DD, or turn off Has due date.";
                return;
            }
        }
        if (app.updateTask(root.editTaskId, title, editNotesArea.text, due,
                           root.editPriority, editTagsField.text, editDoneCheck.checked)) {
            editOverlay.visible = false;
        }
    }

    function openDeleteConfirm(task) {
        root.pendingDeleteId = task.id;
        deleteText.text = "Delete \"" + task.title + "\"?";
        deleteDialog.open();
    }

    Component.onCompleted: refreshCounts()
    Connections {
        target: app
        function onDataChanged() {
            root.refreshCounts();
            if (!app.vaultUnlocked) {
                // Desktop clearForLock: timer stopped and reset.
                root.resetPomodoro();
                root.focusTaskId = -1;
                searchField.text = "";
                editOverlay.visible = false;
            }
        }
    }

    // One scrolling page: the task list is embedded (not separately
    // scrollable) so every card stays reachable on a phone screen.
    Flickable {
        anchors.fill: parent
        contentHeight: pageCol.implicitHeight + 16
        clip: true

    ColumnLayout {
        id: pageCol
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: 0
        spacing: 10

        PageHeader {
            title: "Tasks"
            Layout.fillWidth: true
        }

        // Pomodoro focus timer (desktop card above the task list)
        Card {
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.fillWidth: true
            spacing: 4

            Label {
                text: root.focusTaskId >= 0 && root.titleOfTask(root.focusTaskId).length > 0
                      ? "Focus on: " + root.titleOfTask(root.focusTaskId)
                      : "Focus Timer: Select a task below or focus freely"
                color: Theme.primary; font.pixelSize: 13; font.bold: true
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            Label {
                text: root.clockText()
                color: Theme.text; font.pixelSize: 22; font.bold: true
            }
            Label {
                visible: root.pomodoroMessage.length > 0
                text: root.pomodoroMessage
                color: Theme.subtext; font.pixelSize: 13
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Button {
                    text: root.pomodoroRunning ? "Pause"
                                               : (root.pomodoroPhase === 0 ? "Start Focus" : "Start Break")
                    Material.background: Theme.primary
                    Material.foreground: "white"
                    onClicked: root.pomodoroRunning = !root.pomodoroRunning
                }
                Button {
                    text: "Reset"
                    flat: true
                    onClicked: root.resetPomodoro()
                }
            }
        }

        // Progress
        ColumnLayout {
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.fillWidth: true
            spacing: 4
            Label {
                text: root.doneCount + " of " + root.totalCount + " done"
                color: Theme.subtext; font.pixelSize: 13
            }
            ProgressBar {
                Layout.fillWidth: true
                from: 0
                to: Math.max(1, root.totalCount)
                value: root.doneCount
                Material.accent: Theme.primary
            }
        }

        // Quick add
        Card {
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.fillWidth: true
            spacing: 8

            TextField {
                id: titleField
                Layout.fillWidth: true
                Material.accent: Theme.primary
                placeholderText: "Quick-add a task, one small next step…"
                onAccepted: addBtn.clicked()
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Repeater {
                    model: ["Low", "Medium", "High"]
                    delegate: Button {
                        id: prioBtn
                        required property int index
                        required property string modelData
                        text: prioBtn.modelData
                        flat: root.newPriority !== index
                        Material.background: root.newPriority === index ? Theme.primary : Theme.chip
                        Material.foreground: root.newPriority === index ? "white" : Theme.text
                        onClicked: root.newPriority = index
                        Layout.fillWidth: true
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                TextField {
                    id: dueField
                    Layout.fillWidth: true
                    Material.accent: Theme.primary
                    placeholderText: "Due date YYYY-MM-DD (optional)"
                    inputMethodHints: Qt.ImhDigitsOnly
                }
                Button {
                    text: "Today"
                    flat: true
                    onClicked: dueField.text = root.isoToday()
                }
            }

            Button {
                id: addBtn
                text: "Add task"
                Layout.fillWidth: true
                enabled: titleField.text.trim().length > 0
                Material.background: Theme.primary
                Material.foreground: "white"
                onClicked: {
                    var due = dueField.text.trim();
                    if (due.length > 0 && !root.isValidIsoDate(due)) {
                        due = "";
                    }
                    if (app.addTaskFull(titleField.text, "", due, root.newPriority, "", false)) {
                        titleField.text = "";
                        dueField.text = "";
                    }
                }
            }
        }

        // Filter segments (desktop: Inbox/All, Today, Upcoming, Completed)
        RowLayout {
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.fillWidth: true
            spacing: 8
            Repeater {
                model: ["All", "Today", "Upcoming", "Done"]
                delegate: Button {
                    id: segBtn
                    required property int index
                    required property string modelData
                    text: segBtn.modelData
                    flat: root.filter !== index
                    Material.background: root.filter === index ? Theme.primary : Theme.chip
                    Material.foreground: root.filter === index ? "white" : Theme.text
                    onClicked: root.filter = index
                    Layout.fillWidth: true
                }
            }
        }

        // Search + sort (desktop controls row)
        RowLayout {
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.fillWidth: true
            spacing: 8
            TextField {
                id: searchField
                Layout.fillWidth: true
                Material.accent: Theme.primary
                placeholderText: "Search tasks or #tags…"
                onTextChanged: root.searchText = text
            }
            ComboBox {
                id: sortCombo
                model: ["Manual", "Due Date", "Priority", "Created"]
                Material.accent: Theme.primary
                onActivated: root.sortMode = currentIndex
            }
        }

        Label {
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.fillWidth: true
            visible: root.totalCount > 0 && !root.reorderAllowed
            text: "Tip: Reordering is available with All, Manual sort and an empty search. Use the arrows on a task to move it."
            color: Theme.subtext; font.pixelSize: 12
            wrapMode: Text.Wrap
        }

        ListView {
            id: taskList
            Layout.fillWidth: true
            Layout.preferredHeight: Math.max(taskList.contentHeight, 120)
            interactive: false
            clip: true
            spacing: 10
            leftMargin: 16
            rightMargin: 16
            bottomMargin: 16
            model: root.visibleTasks()

            delegate: Item {
                id: taskWrap
                required property var modelData
                width: ListView.view.width - 32
                implicitHeight: taskCard.implicitHeight
                readonly property bool isFocus: root.focusTaskId === taskWrap.modelData.id

                // Tap anywhere on the card selects it as the focus task
                // (desktop selection drives the Pomodoro focus label).
                // The checkbox, Edit and delete controls sit above this
                // area and keep their own taps.
                MouseArea {
                    anchors.fill: parent
                    onClicked: root.focusTaskId = taskWrap.modelData.id
                }

                Card {
                    id: taskCard
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    spacing: 2
                    border.color: taskWrap.isFocus ? Theme.primary : Theme.border
                    border.width: taskWrap.isFocus ? 2 : 1

                    RowLayout {
                        Layout.fillWidth: true
                        Layout.rightMargin: 40
                        spacing: 10

                        Rectangle {
                            Layout.preferredWidth: 30
                            Layout.preferredHeight: 30
                            Layout.alignment: Qt.AlignVCenter
                            radius: 15
                            color: taskWrap.modelData.isCompleted ? Theme.primary : "transparent"
                            border.color: Theme.primary
                            border.width: 2
                            Text {
                                anchors.centerIn: parent
                                visible: taskWrap.modelData.isCompleted
                                text: "✓"
                                color: "white"
                                font.pixelSize: 16
                                font.bold: true
                            }
                            MouseArea {
                                anchors.fill: parent
                                onClicked: app.toggleTask(taskWrap.modelData.id, !taskWrap.modelData.isCompleted)
                            }
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Label {
                                text: taskWrap.modelData.title
                                color: Theme.text
                                font.pixelSize: 15
                                font.strikeout: taskWrap.modelData.isCompleted
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }
                            RowLayout {
                                spacing: 8
                                Label {
                                    visible: taskWrap.modelData.dueDate && taskWrap.modelData.dueDate.length > 0
                                    text: taskWrap.modelData.dueDate === root.isoToday() ? "Due today" : taskWrap.modelData.dueDate
                                    color: Theme.subtext; font.pixelSize: 12
                                }
                                Label {
                                    text: ["● Low", "● Medium", "● High"][taskWrap.modelData.priority]
                                    color: taskWrap.modelData.priority === 2 ? Theme.danger
                                         : taskWrap.modelData.priority === 1 ? Theme.accent : Theme.subtext
                                    font.pixelSize: 12
                                }
                                Item { Layout.fillWidth: true }
                                // Arrows always reserve their space (fade
                                // instead of collapsing) so the Edit button
                                // stays anchored at the right in every view:
                                // All+Manual shows them, other views hide them.
                                Button {
                                    text: "↑"
                                    flat: true
                                    opacity: root.reorderAllowed ? 1 : 0
                                    enabled: root.reorderAllowed
                                             && root.taskIndexInVisible(taskWrap.modelData.id) > 0
                                    Layout.preferredWidth: 40
                                    Material.foreground: Theme.subtext
                                    onClicked: root.moveTask(taskWrap.modelData.id, -1)
                                }
                                Button {
                                    text: "↓"
                                    flat: true
                                    opacity: root.reorderAllowed ? 1 : 0
                                    enabled: root.reorderAllowed
                                             && root.taskIndexInVisible(taskWrap.modelData.id) >= 0
                                             && root.taskIndexInVisible(taskWrap.modelData.id) < root.visibleTasks().length - 1
                                    Layout.preferredWidth: 40
                                    Material.foreground: Theme.subtext
                                    onClicked: root.moveTask(taskWrap.modelData.id, 1)
                                }
                                Button {
                                    text: "Edit"
                                    flat: true
                                    Material.foreground: Theme.primary
                                    onClicked: root.openEdit(taskWrap.modelData)
                                }
                            }
                            Label {
                                visible: taskWrap.modelData.notes && taskWrap.modelData.notes.length > 0
                                text: taskWrap.modelData.notes
                                color: Theme.subtext; font.pixelSize: 13
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }
                            Flow {
                                Layout.fillWidth: true
                                spacing: 6
                                visible: taskWrap.modelData.tags && taskWrap.modelData.tags.length > 0
                                Repeater {
                                    model: (taskWrap.modelData.tags || "").split(",").filter(function (t) { return t.length > 0; })
                                    delegate: Rectangle {
                                        required property string modelData
                                        implicitWidth: tagText.implicitWidth + 16
                                        implicitHeight: 22
                                        radius: 11
                                        color: Theme.chip
                                        Text {
                                            id: tagText
                                            anchors.centerIn: parent
                                            text: parent.modelData
                                            color: Theme.subtext; font.pixelSize: 11
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                Item {
                    anchors.top: parent.top
                    anchors.right: parent.right
                    anchors.topMargin: 8
                    anchors.rightMargin: 6
                    width: 36
                    height: 36

                    Rectangle {
                        anchors.fill: parent
                        radius: 18
                        color: deleteArea.pressed ? Theme.chip : "transparent"
                    }
                    Text {
                        anchors.centerIn: parent
                        text: "×"
                        color: Theme.subtext
                        font.pixelSize: 20
                        font.bold: true
                    }
                    MouseArea {
                        id: deleteArea
                        anchors.fill: parent
                        onClicked: root.openDeleteConfirm(taskWrap.modelData)
                    }
                }
            }

            Label {
                anchors.centerIn: parent
                visible: root.visibleTasks().length === 0
                width: parent.width - 64
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: root.searchText.trim().length > 0 ? "No tasks match your search."
                     : root.filter === 3 ? "Nothing completed yet. Every small step counts."
                     : root.filter === 1 ? "Nothing due today. Enjoy the breathing room."
                     : root.filter === 2 ? "Nothing coming up soon. Enjoy the breathing room."
                     : "No tasks here 🌿\nAdd one small next step above."
                color: Theme.subtext
                font.pixelSize: 15
            }
        }
    }
    }

    // Full task edit form (desktop TaskDialog fields), shown as an overlay
    // page so every field stays comfortable on a phone screen.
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
                        text: "Edit Task"
                        color: Theme.text; font.pixelSize: 18; font.bold: true
                    }
                    Label {
                        text: "Title:"
                        color: Theme.subtext; font.pixelSize: 13
                    }
                    TextField {
                        id: editTitleField
                        Layout.fillWidth: true
                        Material.accent: Theme.primary
                        placeholderText: "Task title"
                    }
                    Label {
                        text: "Notes:"
                        color: Theme.subtext; font.pixelSize: 13
                    }
                    TextArea {
                        id: editNotesArea
                        Layout.fillWidth: true
                        Layout.preferredHeight: 84
                        Material.accent: Theme.primary
                        placeholderText: "Add a few gentle details (optional)"
                        wrapMode: TextArea.Wrap
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        CheckBox {
                            id: editDueCheck
                            text: "Has due date"
                            Material.accent: Theme.primary
                        }
                        TextField {
                            id: editDueField
                            Layout.fillWidth: true
                            enabled: editDueCheck.checked
                            Material.accent: Theme.primary
                            placeholderText: "YYYY-MM-DD"
                            inputMethodHints: Qt.ImhDigitsOnly
                        }
                        Button {
                            text: "Today"
                            flat: true
                            enabled: editDueCheck.checked
                            onClicked: editDueField.text = root.isoToday()
                        }
                    }
                    Label {
                        text: "Priority:"
                        color: Theme.subtext; font.pixelSize: 13
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Repeater {
                            model: ["Low", "Medium", "High"]
                            delegate: Button {
                                id: editPrioBtn
                                required property int index
                                required property string modelData
                                text: editPrioBtn.modelData
                                flat: root.editPriority !== index
                                Material.background: root.editPriority === index ? Theme.primary : Theme.chip
                                Material.foreground: root.editPriority === index ? "white" : Theme.text
                                onClicked: root.editPriority = index
                                Layout.fillWidth: true
                            }
                        }
                    }
                    Label {
                        text: "Tags (comma-separated, e.g. #work, #wellness):"
                        color: Theme.subtext; font.pixelSize: 13
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                    TextField {
                        id: editTagsField
                        Layout.fillWidth: true
                        Material.accent: Theme.primary
                        placeholderText: "#work, #wellness"
                    }
                    CheckBox {
                        id: editDoneCheck
                        text: "Completed"
                        Material.accent: Theme.primary
                    }
                    Label {
                        visible: root.editError.length > 0
                        text: root.editError
                        color: Theme.danger; font.pixelSize: 13
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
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
        title: "Delete Task"
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 360)
        standardButtons: Dialog.Yes | Dialog.No
        onAccepted: {
            if (root.focusTaskId === root.pendingDeleteId) {
                root.focusTaskId = -1;
            }
            app.deleteTask(root.pendingDeleteId);
        }
        Label {
            id: deleteText
            wrapMode: Text.Wrap
            width: parent.width
        }
    }
}
