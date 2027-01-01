import QtQuick
import QtQuick.Layouts

Item {
  id: root

  required property var theme
  required property var backend
  property Item backdropItem: null

  ColumnLayout {
    anchors.fill: parent
    anchors.leftMargin: theme.pagePadding
    anchors.rightMargin: theme.pagePadding
    anchors.topMargin: 14
    anchors.bottomMargin: 14
    spacing: theme.cardSpacing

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
        anchors.rightMargin: 8
        anchors.topMargin: 5
        anchors.bottomMargin: 5
        spacing: 10

        Text {
          text: "设备总览"
          color: root.theme.text
          font.pixelSize: root.theme.fontTitle
          font.weight: Font.DemiBold
        }
        AnimatedText {
          text: root.backend.hasDevice
                ? root.backend.selectedModel + " · " + root.backend.selectedStateLabel
                : (root.backend.deviceCount > 0 ? "请选择目标设备"
                                                : "连接设备并刷新以读取信息")
          color: root.theme.textSecondary
          pixelSize: root.theme.fontSmall
          elide: Text.ElideRight
          maximumLineCount: 1
          Layout.fillWidth: true
          Layout.leftMargin: 2
          Layout.alignment: Qt.AlignVCenter
        }

        Rectangle {
          visible: root.backend.demo
          implicitWidth: demoText.implicitWidth + 18
          implicitHeight: 24
          radius: 12
          color: root.theme.primarySoft
          border.width: 1
          border.color: root.theme.primaryLine
          Layout.alignment: Qt.AlignVCenter
          Text {
            id: demoText
            anchors.centerIn: parent
            text: "演示数据"
            color: root.theme.accent
            font.pixelSize: root.theme.fontTiny
            font.weight: Font.Medium
          }
        }

        FtButton {
          theme: root.theme
          Layout.preferredHeight: 34
          variant: "outline"
          text: "刷新设备"
          iconName: "refresh"
          iconSize: 15
          enabled: !root.backend.busy
          onClicked: root.backend.refreshDevices()
        }
      }
    }

    RowLayout {
      Layout.fillWidth: true
      Layout.preferredHeight: 76
      spacing: 10

      DeviceInfoCard {
        theme: root.theme
        backdropItem: root.backdropItem
        Layout.fillWidth: true
        Layout.preferredHeight: 76
        iconName: "phone"
        label: "设备名称"
        value: root.backend.hasDevice ? root.backend.selectedModel : "—"
      }
      DeviceInfoCard {
        theme: root.theme
        backdropItem: root.backdropItem
        Layout.fillWidth: true
        Layout.preferredHeight: 76
        iconName: "code"
        label: "设备代号"
        value: root.backend.selectedCodename
      }
      DeviceInfoCard {
        theme: root.theme
        backdropItem: root.backdropItem
        Layout.fillWidth: true
        Layout.preferredHeight: 76
        iconName: "barcode"
        label: "序列号"
        value: root.backend.hasDevice ? root.backend.selectedSerial : "—"
      }
      DeviceInfoCard {
        theme: root.theme
        backdropItem: root.backdropItem
        Layout.fillWidth: true
        Layout.preferredHeight: 76
        iconName: "signal"
        label: "连接状态"
        value: root.backend.hasDevice ? root.backend.selectedStateLabel : "未连接"
        valueColor: root.theme.toneColor(root.backend.connectionTone)
      }
    }

    RowLayout {
      Layout.fillWidth: true
      Layout.fillHeight: true
      Layout.minimumHeight: 300
      spacing: theme.cardSpacing

      DetailsCard {
        theme: root.theme
        backend: root.backend
        backdropItem: root.backdropItem
        Layout.fillWidth: true
        Layout.fillHeight: true
      }
      ResourcePanel {
        theme: root.theme
        backend: root.backend
        backdropItem: root.backdropItem
        Layout.preferredWidth: 326
        Layout.minimumWidth: 300
        Layout.fillHeight: true
      }
    }

    QuickActions {
      theme: root.theme
      backend: root.backend
      backdropItem: root.backdropItem
      Layout.fillWidth: true
      Layout.preferredHeight: 122
    }
  }
}
