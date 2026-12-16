import QtQuick 2.12
import QtQuick.Controls 2.5
import QtQuick.Controls.Material 2.3
import QtQuick.Layouts 1.3
import ComputerManager 1.0
import SdlGamepadKeyNavigation 1.0
import MultiView 1.0

Rectangle {
    id: page
    objectName: "2×2 분할 보기"
    color: "#101C19"
    property var computers
    property var hosts: ["", "", "", ""]
    property int expanded: -1
    property int choosing: 0
    property bool multiView: true

    function assign(slot, uuid, name) {
        if (uuid && hosts.indexOf(uuid) !== -1) return
        var next = hosts.slice()
        next[slot] = uuid
        hosts = next
        var cell = tiles.itemAt(slot)
        cell.hostName = name
        if (uuid) cell.video.start(ComputerManager, uuid)
        else {
            cell.video.stop()
            expanded = -1
        }
    }

    StackView.onActivated: SdlGamepadKeyNavigation.disable()
    StackView.onDeactivating: {
        for (var i = 0; i < tiles.count; ++i) tiles.itemAt(i).video.stop()
        SdlGamepadKeyNavigation.enable()
    }

    Label {
        id: tip
        anchors { top: parent.top; left: parent.left; right: parent.right; margins: 10 }
        text: "화면을 한 번 클릭해 조작할 PC를 선택하세요.  ·  Esc로 조작 해제  ·  소리는 원격 PC에서 재생됩니다."
        color: "#C1D6CA"
        wrapMode: Text.Wrap
        horizontalAlignment: Text.AlignHCenter
    }

    Item {
        anchors { top: tip.bottom; bottom: parent.bottom; left: parent.left; right: parent.right; margins: 10 }
        Repeater {
            id: tiles
            model: 4

            Rectangle {
                id: cell
                property string hostName
                property string uuid: page.hosts[index]
                property alias video: stream
                property bool controlling: stream.live && stream.activeFocus
                visible: page.expanded < 0 || page.expanded === index
                width: page.expanded < 0 ? (parent.width - 8) / 2 : parent.width
                height: page.expanded < 0 ? (parent.height - 8) / 2 : parent.height
                x: page.expanded < 0 ? index % 2 * (width + 8) : 0
                y: page.expanded < 0 ? Math.floor(index / 2) * (height + 8) : 0
                color: "#182824"
                radius: 9
                clip: true
                border.width: controlling ? 3 : 1
                border.color: controlling ? "#85E6B3" : "#38534B"
                Material.theme: Material.Dark
                Material.foreground: "#E9F2E7"

                RowLayout {
                    id: head
                    anchors { left: parent.left; right: parent.right; top: parent.top; margins: 5; leftMargin: 14 }
                    height: 32
                    spacing: 6
                    Label {
                        text: (index + 1) + "   " + (cell.hostName || "빈 화면")
                        textFormat: Text.PlainText
                        color: cell.uuid ? "#EDF5E9" : "#99B6AB"
                        font.bold: true
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                    }
                    Label {
                        visible: stream.live
                        text: cell.controlling ? "● 조작 중" : "모니터링"
                        color: cell.controlling ? "#85E6B3" : "#B1C9BF"
                    }
                    ToolButton {
                        visible: stream.live
                        text: page.expanded < 0 ? "확대" : "분할"
                        onClicked: {
                            page.forceActiveFocus()
                            page.expanded = page.expanded < 0 ? index : -1
                        }
                    }
                    ToolButton {
                        visible: !!cell.uuid
                        text: "연결 해제"
                        onClicked: page.assign(index, "", "")
                    }
                }
                Item {
                    anchors { top: head.bottom; bottom: parent.bottom; left: parent.left; right: parent.right; margins: 5 }
                    GridTile {
                        id: stream
                        anchors.fill: parent
                        visible: live
                    }
                    Column {
                        visible: !stream.live
                        anchors.centerIn: parent
                        width: parent.width - 16
                        spacing: 8
                        BusyIndicator {
                            anchors.horizontalCenter: parent.horizontalCenter
                            width: 34; height: 34
                            running: !!cell.uuid && !stream.error && !stream.live
                            visible: running
                        }
                        Label {
                            visible: !!cell.uuid
                            width: parent.width
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.Wrap
                            color: stream.error ? "#FFD1AC" : "#C1D6CA"
                            text: stream.error || "연결 중…"
                        }
                        Button {
                            anchors.horizontalCenter: parent.horizontalCenter
                            visible: !cell.uuid || !!stream.error
                            text: cell.uuid ? "다시 연결" : "＋  PC 선택"
                            onClicked: {
                                if (cell.uuid) stream.start(ComputerManager, cell.uuid)
                                else {
                                    page.forceActiveFocus()
                                    page.choosing = index
                                    picker.open()
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    Dialog {
        id: picker
        title: (page.choosing + 1) + "번 화면에 연결할 PC"
        modal: true
        focus: true
        width: Math.min(440, page.width - 24)
        height: Math.min(440, page.height - 24)
        x: (page.width - width) / 2
        y: (page.height - height) / 2
        standardButtons: Dialog.Cancel
        contentItem: ListView {
            id: list
            clip: true
            model: page.computers
            ScrollBar.vertical: ScrollBar {}
            Label {
                anchors.centerIn: parent
                visible: list.count === 0
                text: "PC 목록에서 호스트를 추가하고 페어링하세요."
            }
            delegate: ItemDelegate {
                width: list.width
                property bool inUse: page.hosts.indexOf(model.hostUuid) !== -1
                enabled: model.online && model.paired && model.serverSupported && model.sunshine && !inUse
                contentItem: Label {
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    text: model.name + "   ·   " + (inUse ? "선택됨" : !model.online ? "오프라인" :
                          !model.paired ? "페어링 필요" : !enabled ? "지원되지 않음" :
                          model.busy ? "실행 중인 앱 이어보기" : "Desktop")
                }
                onClicked: {
                    page.assign(page.choosing, model.hostUuid, model.name)
                    picker.close()
                }
            }
        }
    }
}
