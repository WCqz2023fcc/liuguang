import QtQuick
import QtQuick.Layouts

Rectangle {
  id: root

  required property var theme
  required property var backend
  property Item backdropItem: null
  property string activeKey: "overview"
  signal actionTriggered(string key)

  width: theme.sidebarWidth
  color: "transparent"

  readonly property var flashItems: [
    { key: "flash", label: "刷入镜像", icon: "flash" },
    { key: "erase", label: "擦除分区", icon: "trash" },
    { key: "backup", label: "备份分区", icon: "download" },
    { key: "verify", label: "校验备份", icon: "verify" },
    { key: "restore", label: "恢复备份", icon: "restore" }
  ]
  readonly property var utilityItems: [
    { key: "getvar", label: "Fastboot 变量", icon: "terminal" },
    { key: "wait", label: "等待设备", icon: "clock" },
    { key: "device-archive", label: "设备档案", icon: "list" },
    { key: "recipes", label: "刷机配方", icon: "flash" },
    { key: "logs", label: "运行日志", icon: "list" },
    { key: "about", label: "关于", icon: "info" }
  ]
  readonly property var aiItems: [
    { key: "ai", label: "AI 助手", icon: "ai" }
  ]

  GlassBackdrop {
    anchors.fill: parent
    backdropItem: root.backdropItem
    radius: 0
  }
  Rectangle {
    anchors.fill: parent
    color: root.theme.sidebar
  }

  Rectangle {
    anchors.right: parent.right
    width: 1
    height: parent.height
    color: root.theme.border
  }

  ColumnLayout {
    anchors.fill: parent
    anchors.leftMargin: 10
    anchors.rightMargin: 10
    anchors.topMargin: 12
    anchors.bottomMargin: 9
    spacing: 0

    RowLayout {
      Layout.fillWidth: true
      Layout.preferredHeight: 58
      spacing: 11

      BrandMark {
        theme: root.theme
        markSize: 44
        large: true
        Layout.alignment: Qt.AlignVCenter
      }
      ColumnLayout {
        spacing: 1
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignVCenter
        Text {
          text: "流光"
          color: root.theme.text
          font.pixelSize: 17
          font.weight: Font.DemiBold
        }
        Text {
          text: "Liuguang · Flashtool"
          color: root.theme.textMuted
          font.pixelSize: 10
          elide: Text.ElideRight
          Layout.fillWidth: true
        }
      }
    }

    Rectangle {
      Layout.fillWidth: true
      Layout.topMargin: 2
      Layout.bottomMargin: 10
      Layout.preferredHeight: 1
      color: root.theme.divider
    }

    Flickable {
      id: flick
      Layout.fillWidth: true
      Layout.fillHeight: true
      contentWidth: width
      contentHeight: navColumn.implicitHeight
      clip: true
      boundsBehavior: Flickable.StopAtBounds

      Column {
        id: navColumn
        width: flick.width
        spacing: 4

        NavItem {
          theme: root.theme
          width: navColumn.width
          label: "设备总览"
          iconName: "overview"
          actionKey: "overview"
          active: root.activeKey === "overview"
          onClicked: function(key) { root.actionTriggered(key) }
        }

        Item { width: 1; height: 2 }

        NavGroup {
          theme: root.theme
          title: "AI"
          items: root.aiItems
          activeKey: root.activeKey
          onActionTriggered: function(key) { root.actionTriggered(key) }
        }

        Item { width: 1; height: 2 }

        NavGroup {
          theme: root.theme
          title: "刷写功能"
          items: root.flashItems
          activeKey: root.activeKey
          onActionTriggered: function(key) { root.actionTriggered(key) }
        }

        Item { width: 1; height: 2 }

        NavGroup {
          theme: root.theme
          title: "实用工具"
          items: root.utilityItems
          activeKey: root.activeKey
          onActionTriggered: function(key) { root.actionTriggered(key) }
        }
      }
    }

    Rectangle {
      Layout.fillWidth: true
      Layout.topMargin: 6
      Layout.bottomMargin: 7
      Layout.preferredHeight: 1
      color: root.theme.divider
    }
    RowLayout {
      Layout.fillWidth: true
      spacing: 7
      Rectangle {
        Layout.preferredWidth: 6
        Layout.preferredHeight: 6
        radius: 3
        color: root.theme.toneColor(root.backend.connectionTone)
      }
      Text {
        text: root.backend.demo ? "演示模式 · 不调用核心服务" : "ft_core · Qt Quick"
        color: root.theme.textMuted
        font.pixelSize: root.theme.fontTiny
        elide: Text.ElideRight
        Layout.fillWidth: true
      }
    }
  }
}
