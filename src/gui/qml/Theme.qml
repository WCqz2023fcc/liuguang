import QtQuick

QtObject {
  id: theme

  // Light glass theme. Accent colours are reserved for primary actions,
  // selection and status values; the background photo is visible through the
  // high-opacity white surfaces.
  readonly property color primary: "#2563EB"
  readonly property color primaryPressed: "#1D4ED8"
  readonly property color primarySoft: "#EAF2FF"
  readonly property color primarySoftHover: "#DDEAFF"
  readonly property color primaryLine: "#BFD6FF"
  readonly property color primaryTint: "#B7D2FF"

  readonly property color success: "#0F9D58"
  readonly property color warning: "#D97706"
  readonly property color error: "#DC2626"

  readonly property color text: "#12213A"
  readonly property color textSecondary: "#5C6B82"
  readonly property color textMuted: "#93A0B3"
  readonly property color textOnPrimary: "#FFFFFF"

  readonly property color backgroundFallback: "#DDE9FC"
  readonly property color scrim: "#59FFFFFF"
  readonly property color titlebar: "#F0FFFFFF"
  readonly property color sidebar: "#EEFFFFFF"
  readonly property color statusbar: "#F1FFFFFF"
  readonly property color card: "#E8FFFFFF"
  readonly property color cardStrong: "#F5FFFFFF"
  readonly property color dialog: "#FCFFFFFF"
  readonly property color field: "#F7FAFE"
  readonly property color fieldBorder: "#D9E3EF"
  readonly property color border: "#D8E2EE"
  readonly property color divider: "#E8EDF4"
  readonly property color hover: "#F1F6FC"
  readonly property color overlay: "#5C11223A"
  readonly property color shadow: "#260B254D"

  readonly property int radius: 8
  readonly property int controlRadius: 6
  readonly property int titleBarHeight: 44
  readonly property int statusBarHeight: 30
  readonly property int sidebarWidth: 212
  readonly property int pagePadding: 18
  readonly property int cardSpacing: 12

  readonly property int fontTitle: 20
  readonly property int fontSection: 15
  readonly property int fontBody: 12
  readonly property int fontSmall: 11
  readonly property int fontTiny: 10

  function toneColor(tone) {
    if (tone === "normal")
      return theme.success
    if (tone === "warning")
      return theme.warning
    if (tone === "error")
      return theme.error
    if (tone === "muted")
      return theme.textMuted
    if (tone === "primary")
      return theme.primary
    return theme.text
  }
}
