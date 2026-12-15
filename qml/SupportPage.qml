import MoodboostAndroid
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    id: root
    property var nav
    property string filterText: ""

    function visibleHelplines() {
        // Bangladesh resources only (matches the desktop main version:
        // no country setting; crisis resources are hardcoded for BD).
        var bd = app.helplines.filter(function (h) { return h.country === "Bangladesh"; });
        var f = filterText.trim().toLowerCase();
        if (f.length === 0) {
            return bd;
        }
        return bd.filter(function (h) {
            return h.serviceName.toLowerCase().indexOf(f) >= 0
                || h.phone.toLowerCase().indexOf(f) >= 0;
        });
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        PageHeader {
            title: "Support and helplines"
            showBack: true
            Layout.fillWidth: true
            onBack: root.nav.popPage()
        }

        ColumnLayout {
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.fillWidth: true
            spacing: 8

            Label {
                text: "Bangladesh crisis and support resources"
                color: Theme.text; font.pixelSize: 16; font.bold: true
                wrapMode: Text.Wrap; Layout.fillWidth: true
            }
            Label {
                text: "If you are in immediate danger, call 999 now. These lines are free and confidential. You can also just listen."
                color: Theme.text; font.pixelSize: 14; wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            TextField {
                Layout.fillWidth: true
                placeholderText: "Filter services…"
                onTextChanged: root.filterText = text
            }
        }

        ListView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: 16
            Layout.topMargin: 8
            spacing: 10
            clip: true
            model: root.visibleHelplines()

            delegate: Card {
                id: helpCard
                required property var modelData
                width: ListView.view.width - 32
                spacing: 4

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Label {
                        text: helpCard.modelData.country
                        color: Theme.text; font.pixelSize: 16; font.bold: true
                        Layout.fillWidth: true
                    }
                    Rectangle {
                        visible: helpCard.modelData.emergency.length > 0
                        implicitWidth: emergLabel.implicitWidth + 16
                        implicitHeight: 26
                        radius: 13
                        color: Theme.danger
                        Text {
                            id: emergLabel
                            anchors.centerIn: parent
                            text: "Emergency " + helpCard.modelData.emergency
                            color: "white"; font.pixelSize: 12; font.bold: true
                        }
                    }
                }
                Label {
                    text: helpCard.modelData.serviceName
                    color: Theme.text; font.pixelSize: 14
                    wrapMode: Text.Wrap; Layout.fillWidth: true
                }
                Label {
                    visible: helpCard.modelData.phone.length > 0
                    text: "☎ " + helpCard.modelData.phone + (helpCard.modelData.hours.length > 0 ? " · " + helpCard.modelData.hours : "")
                    color: Theme.subtext; font.pixelSize: 13
                }
                Label {
                    visible: helpCard.modelData.sms.length > 0
                    text: "SMS: " + helpCard.modelData.sms
                    color: Theme.subtext; font.pixelSize: 13
                }
                RowLayout {
                    spacing: 8
                    Button {
                        visible: helpCard.modelData.phone.length > 0
                        text: "Call"
                        Material.background: Theme.primary
                        Material.foreground: "white"
                        onClicked: app.openUrl("tel:" + helpCard.modelData.phone.replace(/[^0-9+]/g, ""))
                    }
                    Button {
                        visible: helpCard.modelData.url.length > 0
                        text: "Website ›"
                        flat: true
                        onClicked: app.openUrl(helpCard.modelData.url)
                    }
                }
            }
        }
    }
}
