import QtQuick
import QtQuick.Layouts

Card {
  id: root

  required property var backend

  Row {
    anchors.fill: parent
    anchors.leftMargin: 16
    anchors.rightMargin: 16
    anchors.topMargin: 13
    anchors.bottomMargin: 12
    spacing: 18

    ColumnLayout {
      id: actionColumn
      width: parent.width - selectorColumn.width - verticalDivider.width - 2 * parent.spacing
      height: parent.height
      spacing: 6

      RowLayout {
        Layout.fillWidth: true
        spacing: 8
        Text {
          text: "快捷操作"
          color: root.theme.text
          font.pixelSize: root.theme.fontSection
          font.weight: Font.DemiBold
        }
        Text {
          text: "切换启动模式"
          color: root.theme.textMuted
          font.pixelSize: root.theme.fontTiny
        }
        Item { Layout.fillWidth: true }
        Text {
          visible: !root.backend.demo
          text: "切换直接执行 · EDL 不支持"
          color: root.theme.textMuted
          font.pixelSize: root.theme.fontTiny
        }
      }

      RowLayout {
        Layout.fillWidth: true
        spacing: 8

        FtButton {
          theme: root.theme
          Layout.fillWidth: true
          Layout.preferredHeight: 34
          variant: "soft"
          text: "重启到系统"
          iconName: "power"
          iconSize: 15
          enabled: !root.backend.busy
          onClicked: root.backend.quickAction("system")
        }
        FtButton {
          theme: root.theme
          Layout.fillWidth: true
          Layout.preferredHeight: 34
          variant: "soft"
          text: "Fastboot"
          iconName: "bolt"
          iconSize: 15
          enabled: !root.backend.busy
          onClicked: root.backend.quickAction("fastboot")
        }
        FtButton {
          theme: root.theme
          Layout.fillWidth: true
          Layout.preferredHeight: 34
          variant: "soft"
          text: "FastbootD"
          iconName: "layers"
          iconSize: 15
          enabled: !root.backend.busy
          onClicked: root.backend.quickAction("fastbootd")
        }
        FtButton {
          theme: root.theme
          Layout.fillWidth: true
          Layout.preferredHeight: 34
          variant: "soft"
          text: "Recovery"
          iconName: "recovery"
          iconSize: 15
          enabled: !root.backend.busy
          onClicked: root.backend.quickAction("recovery")
        }
        FtButton {
          theme: root.theme
          Layout.fillWidth: true
          Layout.preferredHeight: 34
          variant: "soft"
          text: "EDL"
          iconName: "edl"
          iconSize: 15
          enabled: !root.backend.busy
          onClicked: root.backend.quickAction("edl")
        }
      }

      Text {
        text: "刷入、擦除、恢复、备份与重启都会先预检，通过后直接执行，不再弹出确认框；EDL 不支持"
        color: root.theme.textMuted
        font.pixelSize: root.theme.fontTiny
        elide: Text.ElideRight
        Layout.fillWidth: true
      }
    }

    Rectangle {
      id: verticalDivider
      width: 1
      height: parent.height
      color: root.theme.divider
    }

    ColumnLayout {
      id: selectorColumn
      width: 232
      height: parent.height
      spacing: 6

      Text {
        text: "设备选择"
        color: root.theme.textMuted
        font.pixelSize: root.theme.fontSmall
        font.weight: Font.Medium
      }

      FtComboBox {
        id: deviceCombo
        theme: root.theme
        Layout.fillWidth: true
        Layout.preferredHeight: 34
        model: root.backend.devices
        textRole: "label"
        valueRole: "serial"
        placeholderText: root.backend.deviceCount > 0 ? "请选择设备" : "未发现设备"
        enabled: root.backend.deviceCount > 0 && !root.backend.busy

        Component.onCompleted: currentIndex = root.backend.selectedIndex
        onActivated: function(index) {
          var serial = deviceCombo.valueAt(index)
          if (serial)
            root.backend.selectDevice(serial)
        }
      }

      AnimatedText {
        text: root.backend.hasDevice
              ? root.backend.selectedModel + " · " + root.backend.selectedStateLabel
              : "未选择目标设备"
        color: root.backend.hasDevice ? root.theme.textMuted : root.theme.warning
        pixelSize: root.theme.fontTiny
        elide: Text.ElideRight
        maximumLineCount: 1
        Layout.fillWidth: true
      }

      Connections {
        target: root.backend
        function onSelectionChanged() {
          if (deviceCombo.currentIndex !== root.backend.selectedIndex)
            deviceCombo.currentIndex = root.backend.selectedIndex
        }
      }
    }
  }
}
