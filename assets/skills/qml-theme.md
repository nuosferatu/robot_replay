---
name: qml-ui-themes
description: >-
  Design tokens, QML implementation rules, and component styling patterns for two
  contrasting Qt6 QML UI aesthetics: Neo-Brutalism (新粗野波普) and Wabi-Sabi Zen (和风侘寂).
  Use this skill when building or styling Qt6 QML interfaces in either Neo-Brutalist
  or Wabi-Sabi Zen style, or when creating themeable QML control libraries.
---

# Qt6 QML Dual-Aesthetic UI Skill: Neo-Brutalism & Wabi-Sabi Zen

This skill defines the exact visual tokens, Qt6 QML implementation rules, and per-control styling patterns for two contrasting design systems:
1. **新粗野波普 (Neo-Brutalism)** — High-contrast ink borders, hard offset drop shadows, crisp mechanical press feedback, and saturated pop accents.
2. **和风侘寂 (Wabi-Sabi Zen)** — Warm washi-paper tones, organic rounded geometry, muted matcha/terracotta accents, and unhurried transitions.

---

## Critical Qt6 Implementation Rule

On macOS (and other platforms with native Qt Quick Controls styles), `import QtQuick.Controls` defaults to the native style, which **blocks** customizing `background`, `indicator`, `handle`, and `contentItem`.

- Always use `import QtQuick.Controls.Basic` in QML files that define custom-styled controls.
- Set `pragma ComponentBehavior: Bound` at the top of QML files when delegates access outer IDs.
- Use integer values for `font.pixelSize` (e.g., `12`, `13`, not `12.5`).

---

## Style 1: 新粗野波普 (Neo-Brutalism)

### Aesthetic Principles
- **Tactile & Mechanical**: Hard `0px`–`2px` corners, thick `2px` solid `#141414` borders, and non-blurred hard offset shadows (`4px, 4px`).
- **Physical Press**: Buttons do not softly fade—they physically translate by `(+2px, +2px)` into their hard shadow on press.
- **High-Energy Contrast**: Warm cream paper background paired with vivid acid yellow (`#FFE600`) and coral orange (`#FF5C35`).

### Design Tokens
| Token | Value | Usage |
| :--- | :--- | :--- |
| `bgWindow` | `#FFF9E6` | Warm cream canvas |
| `bgCard` | `#FFFFFF` | Card surface |
| `bgInput` | `#FFFDF7` | Input & track fill |
| `bgHover` / `bgPressed` | `#FFF0A6` / `#FFE066` | Hover & press wash |
| `accent` | `#FF5C35` | Primary action, active slider/check |
| `accentHover` / `accentPressed` | `#FF704D` / `#E6451E` | Primary interactive states |
| `accentText` | `#141414` | Text on primary accent |
| `secondary` / `secondaryText` | `#FFE600` / `#141414` | Secondary button & badges |
| `textPrimary` / `textSecondary` / `textMuted` | `#141414` / `#2B2B2B` / `#6B6B6B` | Typography hierarchy |
| `borderColor` / `borderFocus` | `#141414` / `#FF5C35` | Borders & focus ring |
| `dividerColor` | `#141414` | Crisp 1px section dividers |
| `shadowColor` | `#141414` | Hard offset shadow (`4, 4`) |
| `radiusCard` / `radiusControl` | `2` / `0` | Sharp geometric corners |
| `borderWidth` / `focusBorderWidth` | `2` / `3` | Bold ink outlines |
| `fontFamily` | `"Helvetica Neue"` | Bold labels (`boldLabels: true`), uppercase buttons |
| `animDuration` | `70` ms | Snappy mechanical response |

### Control Patterns
- **Card**: Render a `Rectangle` behind the card offset by `(4, 4)` in `#141414` (`useHardShadow: true`).
- **Button**: Render a `(3, 3)` `#141414` shadow behind `background`; on `pressed`, shift `background` and `contentItem` by `(+2, +2)`.
- **Ghost Button (无形状按钮)**: Transparent at rest (`border.width: 0`); on `hovered`, show `#FFF0A6` fill plus an animated `2px` `#FF5C35` bottom underline; on `pressed`, scale to `0.94`.
- **CheckBox / RadioButton**: Square/near-square indicators (`radius: 0`–`2`) with `2px` `#141414` border; Radio inner dot is a sharp square (`radius: 0`).
- **Slider / ScrollBar**: `8px` tall flat track with `1.5px` `#141414` border, `18x18` square handle (`radius: 0`), and sharp `0px` scrollbar thumb.

---

## Style 2: 和风侘寂 (Wabi-Sabi Zen)

### Aesthetic Principles
- **Warm & Organic**: Unbleached washi-paper surfaces, soft stone borders, generous `16px`–`20px` pill/organic radii, and zero harsh contrast.
- **Calm Motion**: Slower `240ms` color and state transitions; subtle `3px` soft ambient shadow (`#122E2A24`).
- **Natural Palette**: Matcha sage (`#4E6E58`) for primary actions and warm terracotta (`#B85D43`) for focus highlights.

### Design Tokens
| Token | Value | Usage |
| :--- | :--- | :--- |
| `bgWindow` | `#F2EDE4` | Washi-paper canvas |
| `bgCard` | `#FAF7F2` | Elevated warm linen card |
| `bgInput` | `#F5F0E6` | Input & track fill |
| `bgHover` / `bgPressed` | `#E8E1D3` / `#DCD3C1` | Gentle hover & press tint |
| `accent` | `#4E6E58` | Matcha sage primary accent |
| `accentHover` / `accentPressed` | `#3F5C48` / `#324A39` | Primary interactive states |
| `accentText` | `#FAF7F2` | Warm off-white text on accent |
| `secondary` / `secondaryText` | `#E7DFD1` / `#3D3830` | Secondary button & badges |
| `textPrimary` / `textSecondary` / `textMuted` | `#2E2A24` / `#635B4F` / `#9A9080` | Warm ink hierarchy |
| `borderColor` / `borderFocus` | `#D6CEC0` / `#B85D43` | Warm stone & terracotta focus |
| `dividerColor` | `#E5DDD0` | Soft 1px section dividers |
| `shadowColor` | `#122E2A24` | Soft ambient shadow (`0, 3`) |
| `radiusCard` / `radiusControl` | `20` / `16` | Organic rounded geometry |
| `borderWidth` / `focusBorderWidth` | `1` / `2` | Delicate hairline borders |
| `fontFamily` | `"Songti SC"` | Serif elegance (`boldLabels: false`) |
| `animDuration` | `240` ms | Unhurried calm transitions |

### Control Patterns
- **Card**: `20px` radius with `1px` `#D6CEC0` hairline border and soft `(0, 3)` `#122E2A24` shadow.
- **Button**: `16px` pill-like corners, smooth `240ms` color interpolation, subtle `0.96` scale on press.
- **Ghost Button (无形状按钮)**: Transparent at rest; on `hovered`, soft `#E8E1D3` pill wash and gentle `1.03` scale; no hard underline.
- **CheckBox / RadioButton**: Rounded `6px` checkbox with smooth checkmark; circular `10px` radius radio ring with animated circular dot (`Easing.OutBack`).
- **Slider / ScrollBar**: `6px` rounded track (`radius: 3`), `18x18` circular handle (`radius: 9`), and rounded `3px` scrollbar thumb.

---

## Verification

After generating or updating QML files using these styles:
1. Run `qmllint` on the modified `.qml` files to verify clean bindings and types.
2. Run `QT_QPA_PLATFORM=offscreen qml Main.qml` briefly to confirm zero runtime errors and zero native-style customization warnings.
