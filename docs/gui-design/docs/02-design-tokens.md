# 02 Design tokens and Qt implementation

Authoritative values: `tokens/tokens.json`. This page explains how to use them in Qt.

## Colour roles (light / dark)
`10-design-language.md` says how the roles are used; this table lists them.

| Token | Role | Light | Dark |
|---|---|---|---|
| ground | Window background behind the panes | #ECEEF1 | #14161A |
| panel | Panes, dialogs, cards, fields | #FFFFFF | #22252B |
| sunken | Grouped sections, canvas, read-only fields | #F4F5F7 | #1A1D22 |
| fill / fillHover | Secondary buttons, segment tracks, neutral chips, menu rows under the pointer | #EEF0F3 / #E4E7EB | #2D3139 / #363B44 |
| hover / pressed | Row and ghost button under the pointer, and while pressed | #F3F4F6 / #E4E7EB | #2A2E35 / #3A3F49 |
| line | Pane borders and dividers (decorative) | #E2E5E9 | #343944 |
| line2 | Field and card borders, scrollbar thumbs | #CDD2D9 | #454A55 |
| control | Check box and radio edges, field hover (3:1 rule) | #808996 | #8A909B |
| ink / ink2 / ink3 | Text: primary, secondary, caption | #14171C / #4A515C / #646C79 | #E6E8EC / #B4B9C2 / #979DA8 |
| accent / accentHover | Primary fill, checked controls, selection edge; primary hover | #2160E0 / #1A52C4 | #2F6AE6 / #2558C9 |
| accentStrong / accentText | Accent text, links and accent icons | #1A52C4 / #1D56C9 | #9BBCF7 / #9BBCF7 |
| accentSoft / accentLine | Selection fill and its edge, RX tag | #E8EFFD / #B9CDF6 | #232F4A / #3D5A9C |
| violet / violetSoft | TX tag, fixture tiles and chips | #6941C6 / #EDE9FB | #B7A8F0 / #2B2644 |
| plot1 to plot8 | Lines of a chart, in this order. Never for text: four of the light ones are under 3:1, so a chart also has a table | #257DE0 #F47230 #00B894 #F2A600 #EE7FAC #008A17 #6A4CE2 #EC4647 | #338CED #E76624 #00A888 #D28E05 #E24D8B #0AAC23 #9887EF #EB6263 |
| ok, okSoft, okLine | Healthy | #17744B ... | #5BC694 ... |
| amber, amberSoft, amberLine | Attention | #9A5806 ... | #E8B260 ... |
| bad, badSoft, badLine | Failure | #C4321F ... | #F28B7E ... |
| focus | Focus ring | #2160E0 | #9BBCF7 |
| onAccent, onDanger | Label on accent and danger fills | #FFFFFF | #FFFFFF, #2A0905 |

Run `python3 tools/check_contrast.py` after any colour change. It must report `FAILURES: 0`.

## Typography
- Never set a font family outside `Theme`. Text uses `QFontDatabase::systemFont(QFontDatabase::GeneralFont)`. Data, paths, addresses and payloads use the bundled IBM Plex Mono (`assets/fonts`, registered by `Theme`), so byte columns line up on every platform. Noto Sans Hebrew and Noto Sans Arabic are bundled too and are tried after the system font for glyphs it lacks. No other font is bundled. See design-deviations.
- Windows: keep Segoe UI for text. Qt 6 draws Segoe UI Variable at the wrong weight through DirectWrite (every regular label comes out semi-bold), so do not select it. The fixed font is the bundled IBM Plex Mono, not Consolas or the Qt default (Courier New). See design-deviations.
- Request vertical hinting (`QFont::PreferVerticalHinting`, the one constant `kTextHinting` in `theme.hpp`) and `QFont::PreferAntialias`, and set `Qt::HighDpiScaleFactorRoundingPolicy::PassThrough` before the `QApplication` is built, so 125 and 150 percent displays are not rounded and resampled. With no hinting, Segoe UI 13 px on Windows at 96 DPI is grainy: on the `windows` platform a sentence had 64 fully inked pixels, against 263 with vertical hinting, which keeps the same letter widths. Default hinting also gives 263 but makes the text about 2 percent wider. Judge text rendering on a real window of the target platform (a screen grab), never from an offscreen `grab()` picture: the offscreen platform does not use the platform's font engine, and all hinting settings look the same on it.
- Every style lands on a whole number of logical pixels (body 13, caption, label and group 12, large and heading 14, subtitle 16, title 20, display 28, port name 44). A fractional size such as 11.08 px is the cause of soft, uneven text. Convert to points with the screen's logical DPI so Qt gets the same whole pixel size back.
- Implement the scale as ratios of the system font's size (never below the 13px design body) so OS text size is honoured: caption and label 0.923, body 1.0, body large 1.077, subtitle 1.231, title 1.538, display 2.0, port name 3.385 (fixed font, weight 500), data 0.923 (fixed font). Weights: labels, headings, group labels, titles and display 600, button 500. Group labels are upper case with 6 percent extra tracking, set in `Theme::font(text_style::group)`.
- Minimum text is 12px equivalent, except key caps and uppercase badges at 11px.

## Size, spacing, shape
Use the `size`, `space`, `radius` and `layout` blocks in tokens.json. Radii: control 8, inner 8, group 10 (grouped sections, menus, notes), tile 9, pane 12, card 12, dialog 12, chip 11. The style sheet template reads them as `%radius.control%` and `%space.2%`, so change the token, not a widget. Spacing unit is 4px (4, 8, 12, 16, 24, 32, 48). Buttons are 32px high (28 small and in pane headers), inputs 32, toolbar buttons 32, pane headers 44, the header row 48, tab bars 32, status bar 32, kind tiles 32. Dialogs are padded 24 with 16 between groups. Panes sit 8 apart on the ground. Any pointer target is at least 24 by 24. Depth comes from tone: panes are `panel` on `ground` with a 1px `line` hairline. Only dialogs, menus and toasts cast shadows, and those come from the platform.

## Required Qt architecture
```
Theme (singleton, QObject)
  - tokens(): current colour set (light or dark)
  - colour(Role), font(TextStyle), metric(Size), spacing(Space)
  - styleSheet(): QString   // renders tokens/style.qss.in for the current theme
  - palette(): QPalette     // maps tokens to QPalette roles
  - signal themeChanged()
IconProvider
  - icon(name, ColourRole, logicalSize) -> QIcon   // loads :/icons/<name>.svg, replaces currentColor, caches by (name, size, dpr, colour)
  - clears its cache on Theme::themeChanged
FocusRingStyle : QProxyStyle    // paints the 2px ring just inside the control's edge while the keyboard is in use
```
1. Base style: `Fusion`, so the palette and QSS render the same on every platform. Keep native menu bar, native file dialogs and native message-box behaviour.
2. QPalette mapping: Window=ground, Base=panel, AlternateBase=sunken, WindowText and Text=ink, PlaceholderText=ink3, Highlight=accent (selected text uses onAccent), HighlightedText=onAccent, Link=accentStrong, ToolTipBase=toastBg, ToolTipText=toastText, Button=panel, ButtonText=ink, Disabled group text=disabledText.
3. Follow the OS colour scheme with `QGuiApplication::styleHints()->colorScheme()` and its change signal. Settings offers Follow the system, Light and Dark. When forced, apply your own palette (the colour scheme override API only exists in newer Qt, so do not depend on it).
4. Re-polish on theme change: `qApp->setPalette(...)`, `qApp->setStyleSheet(...)`, then rebuild icons and repaint custom widgets.
5. Focus ring: QSS cannot do it. `FocusRingStyle` draws a 2px `focus` rounded ring, and only while the keyboard is in use: a key press (not a modifier on its own) turns it on, a mouse press or touch turns it off, and window activation, popups, menus and a dialog taking focus leave it as it was. Never show the ring for mouse clicks on buttons.
   - **Where it goes.** The ring follows the outer shape of the control: the widget's own rectangle, with the 2px stroke inside it so a layout never clips it, and the control's corner radius (`radius.control`). The earlier wording, a ring expanded by 2px outside the control, cannot be drawn inside a layout, which clips a widget's painting to its rectangle. The style sheet hands the style the rectangle of a button's contents (the text, inside the padding), so the style takes the rectangle from the widget, not from the style option.
   - **Room for the ring.** Content never runs to the edge of a control that takes a ring: the label, indicator or handle keeps the ring's 2px and a 2px gap (`focusRing.offset`) from every edge, 4px in all, which is the smallest spacing step (`space.0`). Check boxes, radio buttons and sliders get it as padding in the style sheet, the switch in its size hint and painting, and a label with keyboard links as its margin. The 24px target counts the padding.
   - **One ring per control.** A push button, check box, radio button, switch, segmented control segment, tile, slider and tool button get it around the whole control, label included. A tab bar marks its current tab with a 2px `focus` border from the style sheet (`QTabBar::tab:focus`), as the tool bar's tool buttons do. A primary or danger button gets a 2px line in the surface colour just inside the ring, because its fill can be the ring's own colour. An item view marks the current item. A label with keyboard links gets the ring round the whole label, since Qt draws no mark for the focused link. Fields (line edit, combo box, spin box, text area) keep the `accent` border on focus from `10-design-language.md`, rule 4, and show it for the mouse as well, since it also says where text goes.
6. Custom painted widgets (StatusChip, Switch, Stepper, Topology nodes) read colours from `Theme`, never from literals. Add a unit test that fails if a hex literal appears in `apps/vss_gui` outside `Theme`.
7. Dynamic properties drive QSS: `role` (primary, quiet, danger), `size` (small, icon), `invalid`, `note` (info, ok, warn, danger), `card`, `pick`, `selected`, `code`, `muted`.
8. High DPI: Qt 6 scales automatically. Use logical pixels, `devicePixelRatioF()` for icon pixmaps, and never round positions yourself.
9. Reduced motion: if the OS requests it use 0 ms durations. Otherwise 100 ms hover, 150 ms disclosure, 200 ms dialogs, ease-out. Live counters never animate.

## Icons
`icons/*.svg` are 16px, 1.5 stroke, round caps, `currentColor`. Always paired with a text label, or a tooltip and accessible name when alone. Use Qt SVG (`Qt6::Svg`, approved) or hand-parse. `IconProvider` returns a `QIcon` backed by an icon engine that renders on demand at any size and device pixel ratio, so the icon stays sharp on every screen and at 200 percent text. An icon asked for by colour role follows the theme without being rebuilt, and its disabled mode is drawn in `disabledText`. Every action, button and field the specs give an icon shows one (mock-ups under `reference/mockups`).
