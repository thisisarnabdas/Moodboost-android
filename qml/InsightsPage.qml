import MoodboostAndroid
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: root
    property var nav
    property int trendSelected: -1

    function colorForMood(key) {
        switch ("" + key) {
        case "happy": return "#10B981";
        case "calm": return "#14B8A6";
        case "grateful": return "#F59E0B";
        case "excited": return "#EC4899";
        case "neutral": return "#64748B";
        case "tired": return "#8B5CF6";
        case "bored": return "#94A3B8";
        case "sad": return "#3B82F6";
        case "lonely": return "#6366F1";
        case "anxious": return "#F97316";
        case "stressed": return "#E11D48";
        case "angry": return "#EF4444";
        default: return "#06B6D4";
        }
    }

    function luma(hex) {
        var r = parseInt(hex.substr(1, 2), 16) / 255;
        var g = parseInt(hex.substr(3, 2), 16) / 255;
        var b = parseInt(hex.substr(5, 2), 16) / 255;
        return 0.299 * r + 0.587 * g + 0.114 * b;
    }

    function monthDay(iso) {
        var parts = ("" + iso).split("-");
        if (parts.length < 3) return "";
        var months = ["Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"];
        var m = parseInt(parts[1], 10) - 1;
        var d = parseInt(parts[2], 10);
        return (m >= 0 && m < 12) ? (months[m] + " " + d) : "";
    }

    function weekdayMonthDay(iso) {
        var parts = ("" + iso).split("-");
        if (parts.length < 3) return "";
        var days = ["Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"];
        var dt = new Date(parseInt(parts[0], 10), parseInt(parts[1], 10) - 1, parseInt(parts[2], 10));
        var dow = days[dt.getDay()];
        return dow ? (dow + ", " + monthDay(iso)) : monthDay(iso);
    }

    function trendTipText() {
        if (root.trendSelected < 0 || root.trendSelected >= app.trend7.length) {
            return "";
        }
        var pt = app.trend7[root.trendSelected];
        if (!pt.has) {
            return "";
        }
        return weekdayMonthDay(pt.isoDate) + "\nAvg valence: " + Number(pt.avg).toFixed(2) + "\nEntries: " + pt.count;
    }

    Connections {
        target: app
        function onDataChanged() {
            if (root.trendSelected >= app.trend7.length) {
                root.trendSelected = -1;
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        PageHeader {
            title: "Analytics"
            showBack: !root.nav || root.nav.currentTab !== 2
            Layout.fillWidth: true
            onBack: root.nav.popPage()
        }

        Flickable {
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentHeight: col.implicitHeight + 24
            clip: true

            ColumnLayout {
                id: col
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.margins: 16
                spacing: 14

                Label {
                    text: "Visual summary of your mood distribution, 7-day valence trend, and streak consistency."
                    color: Theme.subtext; font.pixelSize: 13; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }

                // 5 streak metrics (desktop parity), 3 + 2 rows on mobile
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 10
                    Repeater {
                        model: [
                            { "v": app.streakDays + " d", "l": "Current Streak" },
                            { "v": app.longestStreak + " d", "l": "Longest Streak" },
                            { "v": "" + app.totalEntries, "l": "Total Entries" }
                        ]
                        delegate: Card {
                            id: metricCard1
                            required property var modelData
                            Layout.fillWidth: true
                            spacing: 2
                            Label {
                                Layout.alignment: Qt.AlignHCenter
                                text: metricCard1.modelData.v
                                color: Theme.text; font.pixelSize: 20; font.bold: true
                            }
                            Label {
                                Layout.alignment: Qt.AlignHCenter
                                text: metricCard1.modelData.l
                                color: Theme.subtext; font.pixelSize: 11
                                horizontalAlignment: Text.AlignHCenter
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 10
                    Repeater {
                        model: [
                            { "v": "" + app.daysSinceFirstEntry, "l": "Days Since First Entry" },
                            { "v": Number(app.averageEntriesPerDay).toFixed(2), "l": "Average Entries / Day" }
                        ]
                        delegate: Card {
                            id: metricCard2
                            required property var modelData
                            Layout.fillWidth: true
                            spacing: 2
                            Label {
                                Layout.alignment: Qt.AlignHCenter
                                text: metricCard2.modelData.v
                                color: Theme.text; font.pixelSize: 20; font.bold: true
                            }
                            Label {
                                Layout.alignment: Qt.AlignHCenter
                                text: metricCard2.modelData.l
                                color: Theme.subtext; font.pixelSize: 11
                                horizontalAlignment: Text.AlignHCenter
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }
                        }
                    }
                }

                // Mood distribution donut (desktop MoodPieChartWidget parity)
                Card {
                    Layout.fillWidth: true
                    spacing: 8
                    Label { text: "Mood Distribution"; color: Theme.text; font.pixelSize: 17; font.bold: true }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8

                        Canvas {
                            id: pieChart
                            Layout.preferredWidth: 170
                            implicitHeight: 210

                            Connections {
                                target: app
                                function onDataChanged() { pieChart.requestPaint(); }
                            }
                            Component.onCompleted: requestPaint()

                            onPaint: {
                                var ctx = getContext("2d");
                                var w = width, h = height;
                                ctx.reset();
                                ctx.clearRect(0, 0, w, h);
                                var total = app.totalEntries;
                                var data = app.moodCounts;
                                var cx = w / 2, cy = h / 2;
                                var diameter = Math.max(40, Math.min(w - 16, h - 16));
                                var outerR = diameter / 2;
                                var innerR = outerR * 0.54;

                                if (total <= 0 || !data || data.length === 0) {
                                    ctx.strokeStyle = Theme.dark ? "#39424E" : "#E4DDD0";
                                    ctx.globalAlpha = 0.6;
                                    ctx.lineWidth = 10;
                                    ctx.beginPath();
                                    ctx.arc(cx, cy, outerR * 0.78, 0, Math.PI * 2);
                                    ctx.stroke();
                                    ctx.globalAlpha = 1.0;
                                    ctx.fillStyle = "" + Theme.subtext;
                                    ctx.font = "12px sans-serif";
                                    ctx.textAlign = "center";
                                    ctx.textBaseline = "middle";
                                    ctx.fillText("No mood entries yet", cx, cy);
                                    return;
                                }

                                var start = -Math.PI / 2;
                                for (var i = 0; i < data.length; ++i) {
                                    var slice = data[i];
                                    var frac = slice.count / total;
                                    var span = frac * Math.PI * 2;
                                    var end = start + span;
                                    var col = root.colorForMood(slice.key);
                                    ctx.beginPath();
                                    ctx.arc(cx, cy, outerR, start, end, false);
                                    ctx.arc(cx, cy, innerR, end, start, true);
                                    ctx.closePath();
                                    ctx.fillStyle = col;
                                    ctx.fill();
                                    ctx.strokeStyle = "" + Theme.card;
                                    ctx.lineWidth = 1.5;
                                    ctx.stroke();

                                    if (frac >= 0.08) {
                                        var mid = start + span / 2;
                                        var midR = (outerR + innerR) / 2;
                                        var lx = cx + midR * Math.cos(mid);
                                        var ly = cy + midR * Math.sin(mid);
                                        ctx.fillStyle = root.luma(col) > 0.62 ? "#0F172A" : "#FFFFFF";
                                        ctx.font = "bold 11px sans-serif";
                                        ctx.textAlign = "center";
                                        ctx.textBaseline = "middle";
                                        ctx.fillText(Math.round(frac * 100) + "%", lx, ly);
                                    }
                                    start = end;
                                }

                                ctx.fillStyle = "" + Theme.text;
                                ctx.font = "bold 20px sans-serif";
                                ctx.textAlign = "center";
                                ctx.textBaseline = "alphabetic";
                                ctx.fillText("" + total, cx, cy + 2);
                                ctx.fillStyle = "" + Theme.subtext;
                                ctx.font = "11px sans-serif";
                                ctx.fillText(total === 1 ? "entry" : "entries", cx, cy + 20);
                            }
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            Repeater {
                                model: app.moodCounts
                                delegate: RowLayout {
                                    id: legendRow
                                    required property var modelData
                                    Layout.fillWidth: true
                                    spacing: 8
                                    Rectangle {
                                        Layout.preferredWidth: 10
                                        Layout.preferredHeight: 10
                                        radius: 3
                                        color: root.colorForMood(legendRow.modelData.key)
                                    }
                                    Label {
                                        text: legendRow.modelData.label + " (" + (app.totalEntries > 0 ? Math.round(100 * legendRow.modelData.count / app.totalEntries) : 0) + "%, " + legendRow.modelData.count + ")"
                                        color: Theme.text; font.pixelSize: 13
                                        elide: Text.ElideRight
                                        Layout.fillWidth: true
                                    }
                                }
                            }
                            Label {
                                visible: app.moodCounts.length === 0
                                text: "No mood entries yet"
                                color: Theme.subtext; font.pixelSize: 12
                            }
                        }
                    }
                }

                // 7-day valence trend (desktop MoodTrendChartWidget parity)
                Card {
                    Layout.fillWidth: true
                    spacing: 8
                    Label { text: "7-Day Mood Trend"; color: Theme.text; font.pixelSize: 17; font.bold: true }
                    Label {
                        visible: root.trendTipText().length > 0
                        text: root.trendTipText()
                        color: Theme.text; font.pixelSize: 13; wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                    Label {
                        visible: root.trendTipText().length === 0
                        text: "Tap a point for details. The gold ring marks your best day this week."
                        color: Theme.subtext; font.pixelSize: 12; wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }

                    Canvas {
                        id: trendChart
                        property var nodes: []
                        Layout.fillWidth: true
                        implicitHeight: 210

                        Connections {
                            target: app
                            function onDataChanged() { trendChart.requestPaint(); }
                        }
                        Component.onCompleted: requestPaint()

                        MouseArea {
                            anchors.fill: parent
                            onClicked: function (mouse) {
                                var best = -1, bestDist = 48;
                                for (var i = 0; i < trendChart.nodes.length; ++i) {
                                    var nd = trendChart.nodes[i];
                                    var dx = mouse.x - nd.x, dy = mouse.y - nd.y;
                                    var dist = Math.sqrt(dx * dx + dy * dy);
                                    if (dist <= bestDist) {
                                        bestDist = dist;
                                        best = nd.index;
                                    }
                                }
                                root.trendSelected = best;
                                trendChart.requestPaint();
                            }
                        }

                        onPaint: {
                            var ctx = getContext("2d");
                            var w = width, h = height;
                            ctx.reset();
                            ctx.clearRect(0, 0, w, h);
                            trendChart.nodes = [];

                            var data = app.trend7;
                            var any = false;
                            var bestIdx = -1, bestVal = -Infinity;
                            if (data) {
                                for (var k = 0; k < data.length; ++k) {
                                    if (data[k].has) {
                                        any = true;
                                        if (data[k].avg > bestVal) { bestVal = data[k].avg; bestIdx = k; }
                                    }
                                }
                            }
                            if (!data || data.length === 0 || !any) {
                                ctx.fillStyle = "" + Theme.subtext;
                                ctx.font = "12px sans-serif";
                                ctx.textAlign = "center";
                                ctx.textBaseline = "middle";
                                ctx.fillText("No mood entries in this period", w / 2, h / 2);
                                return;
                            }

                            var leftM = 42, rightM = 20, topM = 18, bottomM = 34;
                            var plotW = w - leftM - rightM;
                            var plotH = h - topM - bottomM;
                            var n = data.length;
                            function xFor(i) { return n === 1 ? leftM + plotW / 2 : leftM + (i / (n - 1)) * plotW; }
                            function yFor(v) {
                                var cl = Math.max(-2, Math.min(2, v));
                                return topM + plotH - ((cl + 2) / 4) * plotH;
                            }

                            ctx.font = "10px sans-serif";
                            for (var v = -2; v <= 2; ++v) {
                                var y = yFor(v);
                                ctx.globalAlpha = v === 0 ? 0.5 : 0.22;
                                ctx.strokeStyle = "" + Theme.text;
                                ctx.lineWidth = v === 0 ? 1.2 : 1;
                                ctx.setLineDash(v === 0 ? [] : [4, 4]);
                                ctx.beginPath();
                                ctx.moveTo(leftM, y);
                                ctx.lineTo(leftM + plotW, y);
                                ctx.stroke();
                                ctx.setLineDash([]);
                                ctx.globalAlpha = 1.0;
                                ctx.fillStyle = "" + Theme.subtext;
                                ctx.textAlign = "right";
                                ctx.textBaseline = "middle";
                                ctx.fillText(v > 0 ? ("+" + v) : ("" + v), leftM - 8, y);
                            }

                            ctx.textAlign = "center";
                            ctx.textBaseline = "alphabetic";
                            for (var i2 = 0; i2 < n; ++i2) {
                                ctx.fillStyle = "" + Theme.subtext;
                                ctx.fillText(root.monthDay(data[i2].isoDate), xFor(i2), topM + plotH + 20);
                                if (data[i2].has) {
                                    trendChart.nodes.push({ "x": xFor(i2), "y": yFor(data[i2].avg), "index": i2 });
                                }
                            }

                            var lineCol = "#0F766E";
                            var runStart = 0;
                            while (runStart < n) {
                                while (runStart < n && !data[runStart].has) runStart++;
                                if (runStart >= n) break;
                                var runEnd = runStart;
                                while (runEnd + 1 < n && data[runEnd + 1].has) runEnd++;
                                var runLen = runEnd - runStart + 1;
                                if (runLen >= 2) {
                                    var pts = [];
                                    for (var j = runStart; j <= runEnd; ++j) {
                                        pts.push({ "x": xFor(j), "y": yFor(data[j].avg) });
                                    }
                                    ctx.beginPath();
                                    ctx.moveTo(pts[0].x, pts[0].y);
                                    for (var s2 = 0; s2 < runLen - 1; ++s2) {
                                        var p0 = s2 === 0 ? pts[0] : pts[s2 - 1];
                                        var p1 = pts[s2];
                                        var p2 = pts[s2 + 1];
                                        var p3 = s2 + 2 < runLen ? pts[s2 + 2] : pts[runLen - 1];
                                        var c1x = p1.x + (p2.x - p0.x) / 6;
                                        var c1y = Math.max(topM, Math.min(topM + plotH, p1.y + (p2.y - p0.y) / 6));
                                        var c2x = p2.x - (p3.x - p1.x) / 6;
                                        var c2y = Math.max(topM, Math.min(topM + plotH, p2.y - (p3.y - p1.y) / 6));
                                        ctx.bezierCurveTo(c1x, c1y, c2x, c2y, p2.x, p2.y);
                                    }
                                    ctx.strokeStyle = lineCol;
                                    ctx.lineWidth = 2.5;
                                    ctx.lineCap = "round";
                                    ctx.lineJoin = "round";
                                    ctx.stroke();
                                }
                                runStart = runEnd + 1;
                            }

                            for (var m = 0; m < trendChart.nodes.length; ++m) {
                                var nd = trendChart.nodes[m];
                                if (nd.index === root.trendSelected) {
                                    ctx.fillStyle = lineCol;
                                    ctx.globalAlpha = 0.25;
                                    ctx.beginPath();
                                    ctx.arc(nd.x, nd.y, 10.5, 0, Math.PI * 2);
                                    ctx.fill();
                                    ctx.globalAlpha = 1.0;
                                }
                                if (nd.index === bestIdx) {
                                    ctx.strokeStyle = "#E6A23C";
                                    ctx.lineWidth = 2.5;
                                    ctx.beginPath();
                                    ctx.arc(nd.x, nd.y, 8, 0, Math.PI * 2);
                                    ctx.stroke();
                                }
                                ctx.fillStyle = nd.index === bestIdx ? "#E6A23C" : lineCol;
                                ctx.beginPath();
                                ctx.arc(nd.x, nd.y, 4.5, 0, Math.PI * 2);
                                ctx.fill();
                                ctx.strokeStyle = "" + Theme.card;
                                ctx.lineWidth = 1.5;
                                ctx.stroke();
                            }
                        }
                    }
                }

                // Recent entries (desktop parity)
                Card {
                    Layout.fillWidth: true
                    spacing: 8
                    visible: app.moodEntries.length > 0
                    Label { text: "Recent Entries"; color: Theme.text; font.pixelSize: 17; font.bold: true }
                    Repeater {
                        model: app.moodEntries.slice(0, 8)
                        delegate: ItemDelegate {
                            id: recentRow
                            required property var modelData
                            Layout.fillWidth: true
                            contentItem: RowLayout {
                                spacing: 10
                                Text { text: recentRow.modelData.emoji; font.pixelSize: 22 }
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 0
                                    Label {
                                        text: recentRow.modelData.label + " · " + recentRow.modelData.dateLabel + " " + recentRow.modelData.timeLabel
                                        color: Theme.text; font.pixelSize: 14; font.bold: true
                                        elide: Text.ElideRight; Layout.fillWidth: true
                                    }
                                    Label {
                                        visible: recentRow.modelData.note && recentRow.modelData.note.length > 0
                                        text: recentRow.modelData.note
                                        color: Theme.subtext; font.pixelSize: 12
                                        wrapMode: Text.Wrap; maximumLineCount: 2; elide: Text.ElideRight
                                        Layout.fillWidth: true
                                    }
                                }
                            }
                            onClicked: root.nav.goTab(1)
                        }
                    }
                }

                Card {
                    Layout.fillWidth: true
                    spacing: 8
                    Label { text: "Streak milestones"; color: Theme.text; font.pixelSize: 17; font.bold: true }
                    Flow {
                        Layout.fillWidth: true
                        spacing: 8
                        Repeater {
                            model: [3, 7, 14, 30, 60, 100, 365]
                            delegate: Rectangle {
                                id: badge
                                required property int modelData
                                readonly property bool earned: app.longestStreak >= badge.modelData
                                width: badgeText.implicitWidth + 20
                                height: 34
                                radius: 17
                                color: badge.earned ? Theme.primarySoft : Theme.chip
                                border.color: badge.earned ? Theme.primary : Theme.border
                                Text {
                                    id: badgeText
                                    anchors.centerIn: parent
                                    text: (badge.earned ? "🏅 " : "🔒 ") + badge.modelData + "d"
                                    color: Theme.text; font.pixelSize: 13
                                }
                            }
                        }
                    }
                    Label {
                        text: "Check in daily to grow your streak. Missing a day does not erase your progress. Your longest streak is kept."
                        color: Theme.subtext; font.pixelSize: 12; wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                }
            }
        }
    }
}
