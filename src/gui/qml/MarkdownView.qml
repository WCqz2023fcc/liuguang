import QtQuick
import QtQuick.Layouts

// Renders assistant Markdown as stable line blocks. Code fences are separate
// blocks so they can be copied as a whole, and an unclosed fence (partial
// streamed markup) still renders as code instead of dropping text.
Item {
  id: root

  property var theme
  property var ai
  property string markdownText: ""

  readonly property var blocks: root.ai
      ? root.ai.markdownBlocks(root.markdownText) : []
  implicitHeight: bodyColumn.implicitHeight

  function openLink(link) {
    if (root.ai)
      root.ai.openExternalLink(link)
  }

  Column {
    id: bodyColumn
    width: root.width
    spacing: 4

    Repeater {
      model: root.blocks

      Item {
        id: blockItem
        required property var modelData
        property bool copied: false
        width: bodyColumn.width
        height: {
          if (modelData.kind === "code")
            return codeBox.height
          if (modelData.kind === "blank")
            return 4
          if (modelData.kind === "list")
            return listRow.implicitHeight
          if (modelData.kind === "heading")
            return textLine.implicitHeight + 2
          return textLine.implicitHeight
        }

        Text {
          id: textLine
          visible: blockItem.modelData.kind !== "code"
                   && blockItem.modelData.kind !== "blank"
                   && blockItem.modelData.kind !== "list"
          width: parent.width
          topPadding: blockItem.modelData.kind === "heading" ? 2 : 0
          text: blockItem.modelData.kind === "blank" || !root.ai ? ""
                : root.ai.renderInlineMarkdown(blockItem.modelData.text,
                                               root.theme.accent,
                                               root.theme.primarySoft,
                                               root.theme.text)
          textFormat: Text.RichText
          color: root.theme.text
          font.pixelSize: blockItem.modelData.kind === "heading"
              ? (blockItem.modelData.level <= 1 ? 19
                 : blockItem.modelData.level === 2 ? 17
                 : blockItem.modelData.level === 3 ? 15 : 14)
              : root.theme.fontBody
          font.weight: blockItem.modelData.kind === "heading"
              ? Font.DemiBold : Font.Normal
          wrapMode: Text.Wrap
          lineHeight: 1.25
          onLinkActivated: function(link) { root.openLink(link) }
        }

        RowLayout {
          id: listRow
          visible: blockItem.modelData.kind === "list"
          width: parent.width
          spacing: 6

          Text {
            Layout.preferredWidth: 22 + Math.min(3, blockItem.modelData.level) * 14
            text: blockItem.modelData.marker
            color: root.theme.accent
            font.pixelSize: root.theme.fontBody
            font.weight: Font.Medium
            horizontalAlignment: Text.AlignRight
            topPadding: 0
          }
          Text {
            Layout.fillWidth: true
            text: root.ai
                  ? root.ai.renderInlineMarkdown(blockItem.modelData.text,
                                                 root.theme.accent,
                                                 root.theme.primarySoft,
                                                 root.theme.text)
                  : blockItem.modelData.text
            textFormat: Text.RichText
            color: root.theme.text
            font.pixelSize: root.theme.fontBody
            wrapMode: Text.Wrap
            lineHeight: 1.25
            onLinkActivated: function(link) { root.openLink(link) }
          }
        }

        Rectangle {
          id: codeBox
          visible: blockItem.modelData.kind === "code"
          width: parent.width
          height: codeColumn.implicitHeight + 16
          radius: 7
          color: root.theme.field
          border.width: 1
          border.color: root.theme.border

          ColumnLayout {
            id: codeColumn
            x: 10
            y: 8
            width: parent.width - 20
            spacing: 5

            RowLayout {
              Layout.fillWidth: true
              spacing: 8

              Text {
                Layout.fillWidth: true
                text: blockItem.modelData.language.length > 0
                      ? blockItem.modelData.language : "代码"
                color: root.theme.textSecondary
                font.pixelSize: root.theme.fontTiny
                font.weight: Font.Medium
                elide: Text.ElideRight
              }
              Text {
                visible: !blockItem.modelData.closed
                text: "生成中…"
                color: root.theme.warning
                font.pixelSize: root.theme.fontTiny
              }
              FtButton {
                theme: root.theme
                text: blockItem.copied ? "已复制" : "复制"
                variant: "ghost"
                iconName: "copy"
                iconSize: 12
                Layout.preferredHeight: 24
                onClicked: {
                  if (root.ai && root.ai.copyToClipboard(blockItem.modelData.text)) {
                    blockItem.copied = true
                    copyTimer.restart()
                  }
                }
              }
            }

            Rectangle {
              Layout.fillWidth: true
              Layout.preferredHeight: 1
              color: root.theme.divider
            }

            Text {
              Layout.fillWidth: true
              text: blockItem.modelData.text
              textFormat: Text.PlainText
              color: root.theme.text
              font.pixelSize: root.theme.fontSmall
              font.family: "monospace"
              wrapMode: Text.WrapAnywhere
              lineHeight: 1.2
            }
          }
        }

        Timer {
          id: copyTimer
          interval: 1500
          onTriggered: blockItem.copied = false
        }
      }
    }
  }
}
