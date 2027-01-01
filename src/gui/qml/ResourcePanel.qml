import QtQuick
import QtQuick.Layouts

Card {
  id: root

  required property var backend

  ColumnLayout {
    anchors.fill: parent
    anchors.leftMargin: 14
    anchors.rightMargin: 14
    anchors.topMargin: 13
    anchors.bottomMargin: 13
    spacing: 6

    RowLayout {
      Layout.fillWidth: true
      Text {
        text: "资源监控"
        color: root.theme.text
        font.pixelSize: root.theme.fontSection
        font.weight: Font.DemiBold
      }
      Item { Layout.fillWidth: true }
      AnimatedText {
        text: root.backend.resourceCaption
        color: root.theme.textMuted
        pixelSize: root.theme.fontTiny
        elide: Text.ElideRight
        maximumLineCount: 1
      }
    }

    RowLayout {
      id: ringsRow
      Layout.fillWidth: true
      Layout.preferredHeight: 110
      spacing: 2
      opacity: root.backend.hasDevice ? 1 : 0.72
      Behavior on opacity {
        NumberAnimation { duration: 240; easing.type: Easing.OutCubic }
      }
      transform: Translate {
        y: root.backend.hasDevice ? 0 : 4
        Behavior on y {
          NumberAnimation { duration: 240; easing.type: Easing.OutCubic }
        }
      }

      RingMetric {
        theme: root.theme
        Layout.fillWidth: true
        Layout.preferredHeight: 110
        label: "内部存储"
        percent: root.backend.storagePercent
        detail: root.backend.storageDetail
        available: root.backend.storageAvailable
      }
      RingMetric {
        theme: root.theme
        Layout.fillWidth: true
        Layout.preferredHeight: 110
        label: "运行内存"
        percent: root.backend.memoryPercent
        detail: root.backend.memoryDetail
        available: root.backend.memoryAvailable
      }
      RingMetric {
        theme: root.theme
        Layout.fillWidth: true
        Layout.preferredHeight: 110
        label: "电池电量"
        percent: root.backend.batteryPercent
        detail: root.backend.batteryDetail
        available: root.backend.batteryAvailable
      }
    }

    Item { Layout.fillHeight: true; Layout.minimumHeight: 0 }

    Rectangle {
      Layout.fillWidth: true
      Layout.preferredHeight: 1
      color: root.theme.divider
    }

    RowLayout {
      Layout.fillWidth: true
      Text {
        text: "CPU 频率"
        color: root.theme.textSecondary
        font.pixelSize: 12
        font.weight: Font.Medium
      }
      Item { Layout.fillWidth: true }
      Text {
        visible: root.backend.cpuAvailable
        text: "MHz"
        color: root.theme.textMuted
        font.pixelSize: 10
      }
    }

    GridLayout {
      Layout.fillWidth: true
      columns: root.backend.cpuFrequencies.length > 8 ? 3 : 2
      columnSpacing: root.backend.cpuFrequencies.length > 8 ? 10 : 16
      rowSpacing: 2
      visible: root.backend.cpuAvailable

      Repeater {
        model: root.backend.cpuFrequencies
        RowLayout {
          Layout.fillWidth: true
          Layout.preferredHeight: 18
          spacing: 5

          Text {
            text: modelData.core
            color: root.theme.textSecondary
            font.pixelSize: 10
            Layout.preferredWidth: 18
          }
          Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 4
            radius: 2
            color: root.theme.track
            Layout.alignment: Qt.AlignVCenter

            Rectangle {
              width: Math.max(4, parent.width * Math.min(100, modelData.percent) / 100)
              height: parent.height
              radius: 2
              color: root.theme.accent
            }
          }
          Text {
            text: modelData.text
            color: root.theme.textMuted
            font.pixelSize: 10
            horizontalAlignment: Text.AlignRight
            Layout.preferredWidth: 53
          }
        }
      }
    }

    Text {
      visible: !root.backend.cpuAvailable
      text: root.backend.resourceHint
      color: root.theme.textMuted
      font.pixelSize: 11
      wrapMode: Text.WordWrap
      Layout.fillWidth: true
      Layout.preferredHeight: 74
    }
  }
}
