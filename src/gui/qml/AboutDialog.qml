import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Popup {
  id: root

  required property var theme
  required property var backend

  parent: Overlay.overlay
  width: Math.min(520, parent ? parent.width - 80 : 520)
  x: Math.round((parent.width - width) / 2)
  y: Math.round((parent.height - height) / 2)
  padding: 22
  modal: true
  focus: true
  closePolicy: Popup.CloseOnEscape
  implicitHeight: contentItem.implicitHeight + topPadding + bottomPadding

  Overlay.modal: Rectangle { color: root.theme.overlay }

  background: Rectangle {
    radius: 12
    color: root.theme.dialog
    border.width: 1
    border.color: root.theme.border
  }

  contentItem: ColumnLayout {
    spacing: 13

    RowLayout {
      Layout.fillWidth: true
      spacing: 12

      BrandMark {
        theme: root.theme
        markSize: 50
        large: true
        Layout.alignment: Qt.AlignVCenter
      }
      ColumnLayout {
        spacing: 2
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignVCenter
        Text {
          text: "ft 工具箱"
          color: root.theme.text
          font.pixelSize: 19
          font.weight: Font.DemiBold
        }
        Text {
          text: "Android Flashing Tool · v" + root.backend.version
          color: root.theme.textMuted
          font.pixelSize: root.theme.fontSmall
        }
      }
      Item { Layout.fillWidth: true }
      WindowButton {
        theme: root.theme
        iconName: "close"
        Layout.alignment: Qt.AlignTop
        onClicked: root.close()
      }
    }

    Text {
      text: "Qt Quick / QML 设备刷写前端，复用 ft_core / services 的设备选择、预检、确认令牌、错误与退出码语义。"
      color: root.theme.textSecondary
      font.pixelSize: root.theme.fontBody
      wrapMode: Text.WordWrap
      lineHeight: 1.22
      Layout.fillWidth: true
    }

    Rectangle {
      Layout.fillWidth: true
      implicitHeight: infoColumn.implicitHeight + 24
      radius: 8
      color: root.theme.field
      border.width: 1
      border.color: root.theme.border

      ColumnLayout {
        id: infoColumn
        anchors.fill: parent
        anchors.margins: 12
        spacing: 7

        RowLayout {
          Layout.fillWidth: true
          spacing: 10
          Text {
            text: "界面技术"
            color: root.theme.textMuted
            font.pixelSize: root.theme.fontSmall
            Layout.preferredWidth: 76
          }
          Text {
            text: "Qt Quick / QML"
            color: root.theme.text
            font.pixelSize: root.theme.fontSmall
            Layout.fillWidth: true
          }
        }
        RowLayout {
          Layout.fillWidth: true
          spacing: 10
          Text {
            text: "Qt 版本"
            color: root.theme.textMuted
            font.pixelSize: root.theme.fontSmall
            Layout.preferredWidth: 76
          }
          Text {
            text: root.backend.qtVersion + "（LGPLv3，动态链接）"
            color: root.theme.text
            font.pixelSize: root.theme.fontSmall
            Layout.fillWidth: true
            elide: Text.ElideRight
          }
        }
        RowLayout {
          Layout.fillWidth: true
          spacing: 10
          Text {
            text: "核心"
            color: root.theme.textMuted
            font.pixelSize: root.theme.fontSmall
            Layout.preferredWidth: 76
          }
          Text {
            text: "ft_core / services（CLI 与 GUI 共用）"
            color: root.theme.text
            font.pixelSize: root.theme.fontSmall
            Layout.fillWidth: true
            elide: Text.ElideRight
          }
        }
        RowLayout {
          Layout.fillWidth: true
          spacing: 10
          Text {
            text: "许可证"
            color: root.theme.textMuted
            font.pixelSize: root.theme.fontSmall
            Layout.preferredWidth: 76
          }
          Text {
            text: "third_party/qt/LGPL-3.0.txt"
            color: root.theme.text
            font.pixelSize: root.theme.fontSmall
            Layout.fillWidth: true
            elide: Text.ElideRight
          }
        }
      }
    }

    Text {
      text: "刷入、擦除与恢复必须经过预检、风险说明和显式勾选确认；确认令牌绑定目标设备、分区与镜像指纹。界面不直接启动 adb/fastboot，不包含 WebView / WebEngine。"
      color: root.theme.textMuted
      font.pixelSize: root.theme.fontTiny
      wrapMode: Text.WordWrap
      lineHeight: 1.22
      Layout.fillWidth: true
    }

    RowLayout {
      Layout.fillWidth: true
      Item { Layout.fillWidth: true }
      FtButton {
        theme: root.theme
        text: "关闭"
        onClicked: root.close()
      }
    }
  }
}
