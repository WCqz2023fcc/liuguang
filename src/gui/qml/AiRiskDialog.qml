import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Confirmation for AI-initiated write actions. There is no risk checkbox and
// no typed phrase: every action (including high-risk flash/erase) is confirmed
// with one click on “确认”, while the risk level and warning text stay visible.
Popup {
  id: root
  objectName: "aiRiskDialog"

  required property var theme
  required property var ai

  property var request: ({})
  property bool confirmed: false
  property bool refused: false
  property string localError: ""

  readonly property bool highRisk: root.request && root.request.riskLevel === "高"
  readonly property color riskColor: (root.request && root.request.riskLevel === "高")
                                     ? root.theme.error
                                     : (root.request && root.request.riskLevel === "低")
                                       ? root.theme.success : root.theme.warning
  readonly property string errorText: root.localError.length > 0
    ? root.localError
    : (root.ai && root.ai.errorMessage && root.ai.errorMessage.length > 0
       ? root.ai.errorMessage : "")

  parent: Overlay.overlay
  width: Math.min(660, parent ? parent.width - 80 : 660)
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

  onOpened: {
    root.confirmed = false
    root.refused = false
    root.localError = ""
  }

  onClosed: {
    if (!root.confirmed && !root.refused && root.request && root.request.id)
      root.ai.cancelAction(root.request.id)
    root.request = ({})
    root.confirmed = false
    root.refused = false
    root.localError = ""
  }

  function confirm() {
    if (!root.request || !root.request.id || root.confirmed)
      return
    root.localError = ""
    const ok = root.ai.confirmAction(root.request.id)
    if (ok) {
      root.confirmed = true
      root.close()
      return
    }
    root.localError = root.ai.errorMessage && root.ai.errorMessage.length > 0
        ? root.ai.errorMessage : "确认失败，请重试或取消"
  }

  function refuse() {
    root.refused = true
    if (root.request && root.request.id)
      root.ai.cancelAction(root.request.id)
    root.close()
  }

  contentItem: ColumnLayout {
    spacing: 12

    RowLayout {
      Layout.fillWidth: true
      spacing: 10

      Rectangle {
        Layout.preferredWidth: 36
        Layout.preferredHeight: 36
        radius: 10
        color: root.highRisk ? root.theme.errorSoft : root.theme.warningSoft
        Layout.alignment: Qt.AlignTop

        AppIcon {
          anchors.centerIn: parent
          width: 19
          height: 19
          name: "warning"
          color: root.riskColor
        }
      }
      ColumnLayout {
        spacing: 1
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignVCenter
        Text {
          text: root.request && root.request.title ? root.request.title : "确认 AI 操作"
          color: root.theme.text
          font.pixelSize: 16
          font.weight: Font.DemiBold
          wrapMode: Text.Wrap
          Layout.fillWidth: true
        }
        Text {
          text: root.highRisk
                ? "高风险操作：请确认风险后继续；未确认时流光不会执行"
                : "AI 发起的写操作需要你一键确认；未确认时流光不会执行"
          color: root.theme.textMuted
          font.pixelSize: root.theme.fontTiny
          wrapMode: Text.Wrap
          Layout.fillWidth: true
        }
      }
      Item { Layout.fillWidth: true }
      WindowButton {
        theme: root.theme
        iconName: "close"
        Layout.alignment: Qt.AlignTop
        onClicked: root.refuse()
      }
    }

    Rectangle {
      Layout.fillWidth: true
      implicitHeight: fieldsColumn.implicitHeight + 24
      radius: 8
      color: root.theme.field
      border.width: 1
      border.color: root.theme.border

      ColumnLayout {
        id: fieldsColumn
        anchors.fill: parent
        anchors.margins: 12
        spacing: 7

        Text {
          text: "操作摘要"
          color: root.theme.textMuted
          font.pixelSize: root.theme.fontTiny
          font.weight: Font.Medium
        }

        Repeater {
          model: root.request && root.request.fields ? root.request.fields : []

          RowLayout {
            required property var modelData
            Layout.fillWidth: true
            spacing: 12
            Text {
              text: modelData.label !== undefined ? String(modelData.label) : ""
              color: root.theme.textSecondary
              font.pixelSize: root.theme.fontSmall
              Layout.preferredWidth: 74
              Layout.alignment: Qt.AlignTop
            }
            Text {
              text: modelData.value !== undefined && modelData.value !== null
                    && String(modelData.value).length > 0
                    ? String(modelData.value) : "—"
              color: root.theme.text
              font.pixelSize: root.theme.fontSmall
              wrapMode: Text.WrapAnywhere
              Layout.fillWidth: true
              textFormat: Text.PlainText
            }
          }
        }
      }
    }

    Rectangle {
      Layout.fillWidth: true
      implicitHeight: riskColumn.implicitHeight + 24
      radius: 8
      color: root.theme.field
      border.width: 1
      border.color: root.theme.border

      ColumnLayout {
        id: riskColumn
        anchors.fill: parent
        anchors.margins: 12
        spacing: 5

        RowLayout {
          spacing: 6
          AppIcon {
            name: "warning"
            color: root.riskColor
            Layout.preferredWidth: 14
            Layout.preferredHeight: 14
          }
          Text {
            text: "风险等级：" + (root.request && root.request.riskLevel
                                ? String(root.request.riskLevel) : "未知")
            color: root.riskColor
            font.pixelSize: root.theme.fontTiny
            font.weight: Font.Medium
          }
        }
        Text {
          visible: String(root.request && root.request.risk
                          ? root.request.risk : "").length > 0
          text: root.request && root.request.risk ? String(root.request.risk) : ""
          color: root.theme.text
          font.pixelSize: 12
          lineHeight: 1.22
          wrapMode: Text.Wrap
          Layout.fillWidth: true
          textFormat: Text.PlainText
        }
      }
    }

    Text {
      Layout.fillWidth: true
      visible: String(root.request && root.request.note
                      ? root.request.note : "").length > 0
      text: root.request && root.request.note ? String(root.request.note) : ""
      color: root.theme.textMuted
      font.pixelSize: root.theme.fontTiny
      wrapMode: Text.Wrap
      textFormat: Text.PlainText
    }

    Text {
      Layout.fillWidth: true
      visible: root.errorText.length > 0
      text: root.errorText
      color: root.theme.error
      font.pixelSize: root.theme.fontSmall
      wrapMode: Text.Wrap
      textFormat: Text.PlainText
    }

    RowLayout {
      Layout.fillWidth: true
      spacing: 8
      Item { Layout.fillWidth: true }
      FtButton {
        theme: root.theme
        variant: "ghost"
        text: "取消并拒绝"
        onClicked: root.refuse()
      }
      FtButton {
        theme: root.theme
        iconName: "check"
        text: "确认"
        enabled: Boolean(root.request && root.request.id) && !root.confirmed
        onClicked: root.confirm()
      }
    }
  }
}
