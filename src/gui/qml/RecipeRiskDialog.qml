import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Single confirmation shown right before a recipe replay starts. Unlike the old
// per-step dialog, the whole recipe is confirmed once here with one click on
// “确认”: device, model, slot, steps, files and risk are listed, and SHA-256
// mismatch warnings are shown in orange.
Popup {
  id: root
  objectName: "recipeRiskDialog"

  required property var theme
  required property var backend

  property var request: ({})
  property bool confirmed: false
  property bool refused: false
  property string localError: ""

  readonly property bool highRisk: root.request && root.request.riskLevel === "高"
  readonly property color riskColor: root.highRisk ? root.theme.error : root.theme.warning
  readonly property string confirmLabel: "确认"
  readonly property var fields:
    root.request && root.request.fields ? root.request.fields : []
  readonly property var steps:
    root.request && root.request.steps ? root.request.steps : []
  readonly property var files:
    root.request && root.request.files ? root.request.files : []
  readonly property var warnings:
    root.request && root.request.warnings ? root.request.warnings : []
  readonly property string errorText: root.localError.length > 0
    ? root.localError
    : (root.backend && root.backend.recipeMessageError
       && root.backend.recipeMessage && root.backend.recipeMessage.length > 0
       ? root.backend.recipeMessage : "")

  parent: Overlay.overlay
  width: Math.min(700, parent ? parent.width - 80 : 700)
  x: Math.round((parent.width - width) / 2)
  implicitHeight: contentItem.implicitHeight + topPadding + bottomPadding
  height: Math.min(implicitHeight, parent ? parent.height - 48 : implicitHeight)
  y: Math.round((parent.height - height) / 2)
  padding: 22
  modal: true
  focus: true
  closePolicy: Popup.CloseOnEscape

  Overlay.modal: Rectangle { color: root.theme.overlay }

  background: Rectangle {
    radius: 12
    color: root.theme.dialog
    border.width: 1
    border.color: root.theme.border
  }

  function stepRiskColor(level) {
    if (level === "高")
      return root.theme.error
    if (level === "中")
      return root.theme.warning
    if (level === "低")
      return root.theme.success
    return root.theme.textMuted
  }

  function stepRiskLabel(level) {
    if (level === "高")
      return "高风险"
    if (level === "中")
      return "中风险"
    if (level === "低")
      return "低风险"
    return level && String(level).length > 0 ? String(level) : "未知"
  }

  function fileToneColor(file) {
    if (file && file.error && String(file.error).length > 0)
      return root.theme.error
    if (file && file.matched === true)
      return root.theme.success
    if (file && (file.matched === false
                 || (file.warning && String(file.warning).length > 0)))
      return root.theme.warning
    return root.theme.textMuted
  }

  function fileShortLabel(file) {
    if (file && file.error && String(file.error).length > 0)
      return "校验失败"
    if (file && file.matched === true)
      return "SHA-256 一致"
    if (file && (file.matched === false
                 || (file.warning && String(file.warning).length > 0)))
      return "SHA-256 不一致（仅警告）"
    return "待校验"
  }

  function fileDetailText(file) {
    if (!file)
      return ""
    if (file.error && String(file.error).length > 0)
      return String(file.error)
    if (file.warning && String(file.warning).length > 0)
      return String(file.warning)
    if (file.matched === false)
      return "文件与配方记录的 SHA-256 不一致；回放仍会继续，可在预演中重新选择文件"
    return ""
  }

  onOpened: {
    root.confirmed = false
    root.refused = false
    root.localError = ""
  }

  onClosed: {
    if (root.request && root.request.id && !root.confirmed && !root.refused)
      root.backend.cancelRecipeReplayConfirmation(root.request.id)
    root.request = ({})
    root.confirmed = false
    root.refused = false
    root.localError = ""
  }

  function confirm() {
    if (!root.request || !root.request.id || root.confirmed)
      return
    root.localError = ""
    if (root.backend.confirmRecipeReplay(root.request.id)) {
      root.confirmed = true
      root.close()
      return
    }
    root.localError = root.backend.recipeMessage && root.backend.recipeMessage.length > 0
        ? root.backend.recipeMessage : "确认失败，请重试"
  }

  function refuse() {
    root.refused = true
    if (root.request && root.request.id)
      root.backend.cancelRecipeReplayConfirmation(root.request.id)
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
          text: root.request && root.request.title ? root.request.title : "确认开始配方回放"
          color: root.theme.text
          font.pixelSize: 16
          font.weight: Font.DemiBold
          wrapMode: Text.Wrap
          Layout.fillWidth: true
        }
        Text {
          text: root.highRisk
                ? "高风险配方：请确认风险后开始回放"
                : "回放开始前只需确认一次；确认后按步骤自动执行，不会逐步询问"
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

    ScrollView {
      id: detailsScroll
      Layout.fillWidth: true
      Layout.fillHeight: true
      Layout.minimumHeight: 250
      Layout.preferredHeight: Math.min(380, Math.max(250, detailsBody.implicitHeight + 14))
      implicitHeight: Math.min(380, Math.max(250, detailsBody.implicitHeight + 14))
      clip: true
      contentWidth: availableWidth
      ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
      ScrollBar.vertical.policy: ScrollBar.AsNeeded

      ColumnLayout {
        id: detailsBody
        width: Math.max(0, detailsScroll.availableWidth - 10)
        spacing: 10

        // SHA-256 mismatch and other non-blocking warnings are highlighted in
        // orange; they never block the replay once files are readable.
        Rectangle {
          Layout.fillWidth: true
          visible: root.warnings.length > 0
          implicitHeight: warningsColumn.implicitHeight + 18
          radius: 8
          color: root.theme.warningSoft
          border.width: 1
          border.color: root.theme.warning

          ColumnLayout {
            id: warningsColumn
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            anchors.leftMargin: 11
            anchors.rightMargin: 11
            spacing: 5

            RowLayout {
              spacing: 6
              AppIcon {
                name: "warning"
                color: root.theme.warning
                Layout.preferredWidth: 14
                Layout.preferredHeight: 14
              }
              Text {
                text: "提示与警告"
                color: root.theme.warning
                font.pixelSize: root.theme.fontTiny
                font.weight: Font.Medium
              }
            }
            Repeater {
              model: root.warnings
              RowLayout {
                required property var modelData
                Layout.fillWidth: true
                spacing: 6
                Text {
                  text: "•"
                  color: root.theme.warning
                  font.pixelSize: root.theme.fontSmall
                  Layout.alignment: Qt.AlignTop
                }
                Text {
                  Layout.fillWidth: true
                  text: String(modelData)
                  color: root.theme.text
                  font.pixelSize: root.theme.fontSmall
                  wrapMode: Text.Wrap
                  textFormat: Text.PlainText
                }
              }
            }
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
              model: root.fields
              RowLayout {
                required property var modelData
                Layout.fillWidth: true
                spacing: 12
                Text {
                  text: modelData.label !== undefined ? String(modelData.label) : ""
                  color: root.theme.textSecondary
                  font.pixelSize: root.theme.fontSmall
                  Layout.preferredWidth: 82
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

        ColumnLayout {
          Layout.fillWidth: true
          visible: root.steps.length > 0
          spacing: 5

          Text {
            text: "执行步骤（" + root.steps.length + " 步）"
            color: root.theme.textSecondary
            font.pixelSize: root.theme.fontSmall
            font.weight: Font.Medium
          }
          Repeater {
            model: root.steps
            Rectangle {
              required property var modelData
              Layout.fillWidth: true
              implicitHeight: stepColumn.implicitHeight + 14
              radius: 7
              color: root.theme.field
              border.width: 1
              border.color: root.stepRiskColor(modelData.riskLevel) === root.theme.error
                           ? root.theme.error : root.theme.border

              ColumnLayout {
                id: stepColumn
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.leftMargin: 10
                anchors.rightMargin: 10
                spacing: 2

                RowLayout {
                  Layout.fillWidth: true
                  spacing: 8
                  Text {
                    Layout.fillWidth: true
                    text: (modelData.index !== undefined ? modelData.index + 1 : 0)
                          + ". " + (modelData.summary ? String(modelData.summary) : "")
                    color: root.theme.text
                    font.pixelSize: root.theme.fontSmall
                    font.weight: Font.Medium
                    wrapMode: Text.Wrap
                    textFormat: Text.PlainText
                  }
                  Text {
                    text: root.stepRiskLabel(modelData.riskLevel)
                    color: root.stepRiskColor(modelData.riskLevel)
                    font.pixelSize: root.theme.fontTiny
                    font.weight: Font.Medium
                  }
                }
                Text {
                  visible: String(modelData.risk ? modelData.risk : "").length > 0
                  Layout.fillWidth: true
                  text: modelData.risk ? String(modelData.risk) : ""
                  color: root.theme.textMuted
                  font.pixelSize: root.theme.fontTiny
                  wrapMode: Text.Wrap
                  textFormat: Text.PlainText
                }
              }
            }
          }
        }

        ColumnLayout {
          Layout.fillWidth: true
          visible: root.files.length > 0
          spacing: 5

          Text {
            text: "文件校验（" + root.files.length + " 个）"
            color: root.theme.textSecondary
            font.pixelSize: root.theme.fontSmall
            font.weight: Font.Medium
          }
          Repeater {
            model: root.files
            Rectangle {
              required property var modelData
              id: fileRow
              readonly property color tone: root.fileToneColor(modelData)
              readonly property string displayPath:
                modelData.path && String(modelData.path).length > 0
                ? String(modelData.path)
                : (modelData.recipePath ? String(modelData.recipePath) : "—")
              Layout.fillWidth: true
              implicitHeight: fileColumn.implicitHeight + 14
              radius: 7
              color: root.theme.field
              border.width: 1
              border.color: tone === root.theme.textMuted ? root.theme.border : tone

              ColumnLayout {
                id: fileColumn
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.leftMargin: 10
                anchors.rightMargin: 10
                spacing: 3

                RowLayout {
                  Layout.fillWidth: true
                  spacing: 7
                  Rectangle {
                    Layout.preferredWidth: 7
                    Layout.preferredHeight: 7
                    radius: 3.5
                    color: fileRow.tone
                    Layout.alignment: Qt.AlignTop
                    Layout.topMargin: 4
                  }
                  Text {
                    Layout.fillWidth: true
                    text: fileRow.displayPath
                    color: root.theme.text
                    font.pixelSize: root.theme.fontTiny
                    font.family: "monospace"
                    wrapMode: Text.WrapAnywhere
                    textFormat: Text.PlainText
                  }
                  Text {
                    text: root.fileShortLabel(modelData)
                    color: fileRow.tone
                    font.pixelSize: root.theme.fontTiny
                    font.weight: Font.Medium
                  }
                }
                Text {
                  visible: String(modelData.recipePath
                                  ? modelData.recipePath : "").length > 0
                           && String(modelData.recipePath) !== String(modelData.path
                                                                       ? modelData.path : "")
                  Layout.fillWidth: true
                  text: "配方记录路径：" + (modelData.recipePath
                                            ? String(modelData.recipePath) : "")
                  color: root.theme.textMuted
                  font.pixelSize: root.theme.fontTiny
                  font.family: "monospace"
                  wrapMode: Text.WrapAnywhere
                  textFormat: Text.PlainText
                }
                Text {
                  visible: root.fileDetailText(modelData).length > 0
                  Layout.fillWidth: true
                  text: root.fileDetailText(modelData)
                  color: fileRow.tone
                  font.pixelSize: root.theme.fontTiny
                  wrapMode: Text.Wrap
                  textFormat: Text.PlainText
                }
                Text {
                  visible: modelData.matched === false
                           && String(modelData.expectedSha256 ? modelData.expectedSha256 : "").length > 0
                  Layout.fillWidth: true
                  text: "期望 SHA-256：" + (modelData.expectedSha256
                                            ? String(modelData.expectedSha256) : "")
                        + "\n实际 SHA-256："
                        + (modelData.actualSha256 ? String(modelData.actualSha256) : "—")
                  color: root.theme.textMuted
                  font.pixelSize: root.theme.fontTiny
                  font.family: "monospace"
                  wrapMode: Text.WrapAnywhere
                  textFormat: Text.PlainText
                }
              }
            }
          }
        }
      }
    }

    Text {
      Layout.fillWidth: true
      text: root.request && root.request.note ? String(root.request.note)
            : "确认后流光会按步骤自动执行并等待设备就绪；任意步骤失败会立即停止。回放只使用本机重新选择的文件，不会修改配方记录。"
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
        text: "取消回放"
        onClicked: root.refuse()
      }
      FtButton {
        theme: root.theme
        iconName: root.highRisk ? "warning" : "flash"
        text: root.confirmLabel
        enabled: Boolean(root.request && root.request.id) && !root.confirmed
        onClicked: root.confirm()
      }
    }
  }
}
