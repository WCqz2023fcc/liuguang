import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Item {
  id: root

  required property var theme
  required property var backend
  property Item backdropItem: null

  function scrollToEnd() {
    Qt.callLater(function() {
      if (logScroll.contentItem && logScroll.contentItem.contentHeight !== undefined) {
        logScroll.contentItem.contentY =
            Math.max(0, logScroll.contentItem.contentHeight - logScroll.contentItem.height)
      }
    })
  }

  Component.onCompleted: {
    logArea.cursorPosition = logArea.length
    root.scrollToEnd()
  }

  Connections {
    target: root.backend
    function onLogChanged() {
      logArea.cursorPosition = logArea.length
      if (root.visible)
        root.scrollToEnd()
    }
  }

  ColumnLayout {
    anchors.fill: parent
    anchors.leftMargin: root.theme.pagePadding
    anchors.rightMargin: root.theme.pagePadding
    anchors.topMargin: 14
    anchors.bottomMargin: 14
    spacing: root.theme.cardSpacing

    Rectangle {
      Layout.fillWidth: true
      Layout.preferredHeight: 44
      radius: root.theme.radius
      color: root.theme.headerSurface
      border.width: 1
      border.color: root.theme.border

      RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 12
        anchors.rightMargin: 12
        anchors.topMargin: 6
        anchors.bottomMargin: 6
        spacing: 10

        Rectangle {
          Layout.preferredWidth: 32
          Layout.preferredHeight: 32
          radius: 9
          color: root.theme.primarySoft
          Layout.alignment: Qt.AlignVCenter

          AppIcon {
            anchors.centerIn: parent
            width: 17
            height: 17
            name: "list"
            color: root.theme.accent
          }
        }
        Text {
          text: "运行日志"
          color: root.theme.text
          font.pixelSize: root.theme.fontTitle
          font.weight: Font.DemiBold
        }
        Text {
          text: "服务调用的结果、错误与诊断上下文"
          color: root.theme.textSecondary
          font.pixelSize: root.theme.fontSmall
          elide: Text.ElideRight
          Layout.fillWidth: true
          Layout.leftMargin: 2
          Layout.alignment: Qt.AlignVCenter
        }
      }
    }

    Card {
      theme: root.theme
      backdropItem: root.backdropItem
      Layout.fillWidth: true
      Layout.fillHeight: true

      ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: 18
        anchors.rightMargin: 18
        anchors.topMargin: 18
        anchors.bottomMargin: 14
        spacing: 10

        Rectangle {
          Layout.fillWidth: true
          Layout.fillHeight: true
          Layout.minimumHeight: 280
          radius: 8
          color: root.theme.field
          border.width: 1
          border.color: root.theme.border
          clip: true

          ScrollView {
            id: logScroll
            anchors.fill: parent
            anchors.margins: 1
            clip: true

            TextArea {
              id: logArea
              width: logScroll.availableWidth
              text: root.backend.logText
              readOnly: true
              selectByMouse: true
              color: root.theme.textSecondary
              selectionColor: root.theme.primary
              selectedTextColor: root.theme.textOnPrimary
              font.family: "monospace"
              font.pixelSize: 11
              wrapMode: TextEdit.WrapAnywhere
              leftPadding: 12
              rightPadding: 12
              topPadding: 10
              bottomPadding: 10
              background: null
            }
          }
        }

        RowLayout {
          Layout.fillWidth: true
          Text {
            text: "最多保留最近 1000 行"
            color: root.theme.textMuted
            font.pixelSize: root.theme.fontTiny
            Layout.fillWidth: true
          }
        }
      }
    }
  }
}
