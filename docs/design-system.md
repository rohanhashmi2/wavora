# Wavora design system — initial proposal

Brand: **wavora.** / **Atmosphere, engineered.** Warm, quiet, practical; a lighting control surface, not a marketing landing page. Tokens below are proposed and can be refined against the owner's approved preview.

## Tokens
Define semantic CSS custom properties, consumed by Tailwind or shared styles. Avoid raw hex in individual components.

| Token | Value | Purpose |
|---|---|---|
| background | #171715 | page |
| surface | #252522 | card |
| surface-raised | #30302C | hover / nested surface |
| input-surface | #1E1E1C | text inputs, including autofill where supported |
| border | #3A3A35 | subtle card and control outlines |
| text | #F2EDE5 | primary |
| muted | #BDB8AD | secondary |
| accent | #E9B779 | warm amber accent |
| accent-subtle | #443323 | selected/on background |
| on-accent | #21180E | text on amber |
| success | #8FC8A1 | positive state |
| warning | #F2CA82 | uncertain/mixed |
| danger | #F0A3A3 | error |
| focus | #F4CF99 | visible focus |

Use 4/8/12/16/24/32 px spacing; `radius-card` is 16 px and `radius-control` is 8 px. Reserve full pills for suitable toggle controls. Use the system sans-serif stack for authentication; use 14–16 px body text, 12–14 px supporting text and 24–32 px page titles. Use Lucide icons consistently where needed in the dashboard. Target WCAG AA contrast; test text, focus, disabled and selected states. Minimum target 44x44px wherever practical.

## Authentication cards
Use one responsive card for sign-in, signed-in, and locked states, with 24–32 px inner padding. Center it on both axes with page padding and room to scroll on short screens. Center the **Wavora** heading, subtitle, and descriptions; keep field labels start-aligned. The sign-in subtitle is **Sign in to your lighting hub**. The browser field is labeled **Password** and has `autocomplete="current-password"`; it still accepts the generated access key. Preserve the username and password field identities and browser/Apple Passwords affordances when styling dark autofill.

Place the trusted-LAN and unencrypted HTTP notice in a smaller, centered, muted footer below the action and feedback. While submitting, disable the action and show the CSS-only circular indicator with **Signing in…** or **Signing out…** inside the button. Under reduced motion keep the indicator still; the text always conveys progress. Announce loading as status and present errors separately as alerts. Reserve one line for errors and let longer messages wrap and expand naturally. Keep the focus outline independent of subtle input borders.

## Dashboard hierarchy
One Living Room page: compact brand + hub connection, active count, All On/Off; scene grid; global brightness and temperature; four device cards with advanced controls collapsed. Mobile single column; wide displays balanced two-column controls. Avoid redundant copy, ornamental badges, fake metrics, and gratuitous gradients; optional simple room illustration only if it helps.
- All four lamps have independent controls, including each corner's power. Display names are editable in device management; stable IDs remain unchanged.
- Global brightness and temperature can exclude individual lamps. Explicit master All On/Off still addresses every enabled lamp regardless of those exclusions; label this distinction. Persistently disabled lamps remain visible, are not treated as Off, and receive no RF.
- [Fixed scenes](architecture.md#fixed-lighting-scenes) assign independent power and brightness targets. When both corners are on in a scene, their targets match without linking the controls. The comparatively strong Spiral Lamp gets lower targets in shared scenes; equal percentages do not imply equal light output. A scene badge must not claim active when device state is unknown or differs. Sparse scenes leave omitted lamps unchanged; the dashboard must not treat omission as Off. No custom scene editor in the initial release.
- **Resync lights** is a dashboard requirement. It must use the existing explicitly confirmed calibration capabilities, remain user-initiated, skip persistently disabled lamps, and never treat a successful scene send as lamp acknowledgment. It is not implemented. Persistent device enable/disable is complete for the owner-tested scope of milestone 4C.3D.4. Frontend work has not started.
- Temperature preference is separate from the scene: Warm (default after restart), Neutral, or Cool. Scene switching keeps the preference; preference switching preserves individual power and restores estimated brightness, including manual adjustments. Exclusions affect the current operation only. Show the selected preference separately from per-lamp estimates: skipped, excluded, or partially updated lamps may differ. The [developer Serial interface](radio-recovery.md#temperature-preferences) implements this behavior; no UI exists yet.
- Global brightness: relative 0–100% maps minimum-to-maximum (0% is not power off). Temperature: warm-to-cool normalized slider (avoid fictitious exact Kelvin). Show mixed/unknown value until synchronized. Individual advanced controls use the same components and scale. Apply on commit/debounce rather than blasting RF while dragging.
- Status labels distinguish requested/sent/estimated/unknown, pending and offline. On failure retain prior known estimate or mark uncertain; expose retry. No fabricated confirmation.
- Mock mode explicitly labeled. The UI must be keyboard accessible, focus-visible, screen-reader labeled; don't rely on color alone. Respect reduced motion.

## Component contract
Build reusable Button, Toggle, Slider, Card, Status, SceneTile, and DeviceCard (or equivalent). Keep device state in one store/service, not duplicated per widget. Test mobile and desktop layouts and long renamed device labels before approval.
