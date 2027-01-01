import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Card {
  id: root

  required property var backend

  ColumnLayout {
    anchors.fill: parent
    anchors.leftMargin: 16
    anchors.rightMargin: 16
    anchors.topMargin: 14
    anchors.bottomMargin: 14
    spacing: 8

    RowLayout {
      Layout.fillWidth: true
      spacing: 8
      Text {
        text: "系统与硬件详情"
        color: root.theme.text
        font.pixelSize: root.theme.fontSection
        font.weight: Font.DemiBold
      }
      Item { Layout.fillWidth: true }
      Text {
        visible: root.backend.hasDevice
        text: root.backend.selectedIsFastboot ? "Fastboot 变量" : "设备属性"
        color: root.theme.textMuted
        font.pixelSize: root.theme.fontTiny
      }
    }

    Rectangle {
      Layout.fillWidth: true
      Layout.preferredHeight: 1
      color: root.theme.divider
    }

    Item {
      id: tableArea
      Layout.fillWidth: true
      Layout.fillHeight: true
      // Found/lost device transitions cross-fade and slide instead of swapping
      // the table and the empty state instantly.
      opacity: root.backend.hasDevice ? 1 : 0
      visible: opacity > 0.001
      enabled: root.backend.hasDevice
      Behavior on opacity {
        NumberAnimation { duration: 240; easing.type: Easing.OutCubic }
      }
      transform: Translate {
        y: root.backend.hasDevice ? 0 : 10
        Behavior on y {
          NumberAnimation { duration: 240; easing.type: Easing.OutCubic }
        }
      }

      Row {
        id: columnsRow
        anchors.fill: parent
        spacing: 16

        Column {
          id: leftColumn
          width: (columnsRow.width - 2 * columnsRow.spacing - 1) / 2
          spacing: 0

          Repeater {
            model: root.backend.leftDetails
            Item {
              id: leftDelegate
              required property var modelData
              width: leftColumn.width
              height: 25

              RowLayout {
                anchors.fill: parent
                spacing: 6
                Text {
                  text: leftDelegate.modelData.label
                  color: root.theme.textMuted
                  font.pixelSize: 12
                  elide: Text.ElideRight
                  Layout.preferredWidth: 76
                  Layout.alignment: Qt.AlignVCenter
                }
                Text {
                  id: leftValue
                  text: leftDelegate.modelData.value
                  color: root.theme.toneColor(leftDelegate.modelData.tone)
                  font.pixelSize: root.theme.fontBody
                  elide: Text.ElideRight
                  maximumLineCount: 1
                  Layout.fillWidth: true
                  Layout.alignment: Qt.AlignVCenter

                  HoverHandler { id: leftHover }
                  ToolTip.visible: leftHover.hovered && leftValue.truncated
                  ToolTip.delay: 350
                  ToolTip.text: leftDelegate.modelData.value
                }
              }
            }
          }
        }

        Rectangle {
          width: 1
          height: columnsRow.height
          color: root.theme.divider
        }

        Column {
          id: rightColumn
          width: leftColumn.width
          spacing: 0

          Repeater {
            model: root.backend.rightDetails
            Item {
              id: rightDelegate
              required property var modelData
              width: rightColumn.width
              height: 25

              RowLayout {
                anchors.fill: parent
                spacing: 6
                Text {
                  text: rightDelegate.modelData.label
                  color: root.theme.textMuted
                  font.pixelSize: 12
                  elide: Text.ElideRight
                  Layout.preferredWidth: 76
                  Layout.alignment: Qt.AlignVCenter
                }
                Text {
                  id: rightValue
                  text: rightDelegate.modelData.value
                  color: root.theme.toneColor(rightDelegate.modelData.tone)
                  font.pixelSize: root.theme.fontBody
                  elide: Text.ElideRight
                  maximumLineCount: 1
                  Layout.fillWidth: true
                  Layout.alignment: Qt.AlignVCenter

                  HoverHandler { id: rightHover }
                  ToolTip.visible: rightHover.hovered && rightValue.truncated
                  ToolTip.delay: 350
                  ToolTip.text: rightDelegate.modelData.value
                }
              }
            }
          }
        }
      }
    }

    // Keep the header pinned to the top when the empty state is shown.
    Item {
      Layout.fillHeight: true
      visible: !root.backend.hasDevice
    }
  }

  ColumnLayout {
    id: emptyState
    anchors.centerIn: parent
    spacing: 8
    opacity: root.backend.hasDevice ? 0 : 1
    visible: opacity > 0.001
    Behavior on opacity {
      NumberAnimation { duration: 240; easing.type: Easing.OutCubic }
    }
    transform: Translate {
      y: root.backend.hasDevice ? -8 : 0
      Behavior on y {
        NumberAnimation { duration: 240; easing.type: Easing.OutCubic }
      }
    }

    AppIcon {
      name: "phone"
      color: root.theme.textMuted
      Layout.preferredWidth: 34
      Layout.preferredHeight: 34
      Layout.alignment: Qt.AlignHCenter
    }
    Text {
      text: root.backend.deviceCount > 0 ? "请选择目标设备" : "未发现已连接设备"
      color: root.theme.textSecondary
      font.pixelSize: 13
      font.weight: Font.Medium
      Layout.alignment: Qt.AlignHCenter
    }
    Text {
      text: root.backend.deviceCount > 0 ? "在右下角设备选择中切换目标"
                                      : "连接设备并开启 USB 调试后刷新"
      color: root.theme.textMuted
      font.pixelSize: 11
      Layout.alignment: Qt.AlignHCenter
    }
  }
}
