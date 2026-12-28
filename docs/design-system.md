# Wavora design system

Brand: **Wavora** / **Atmosphere, engineered.** Warm, quiet, practical; a lighting control surface, not a marketing landing page. The signed-in dashboard follows the owner's approved reference. Its CSS tokens live in [`DashboardPage.h`](../firmware/wavora/DashboardPage.h); the existing login uses the original palette below and was not restyled.

## Tokens
Define semantic CSS custom properties. Avoid raw hex in individual components.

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
Use one responsive card for sign-in and locked states, with 24–32 px inner padding. Center it on both axes with page padding and room to scroll on short screens. Center the **Wavora** heading, subtitle, and descriptions; keep field labels start-aligned. The sign-in subtitle is **Sign in to your lighting hub**. The browser field is labeled **Password** and has `autocomplete="current-password"`; it still accepts the generated access key. Preserve the username and password field identities and browser/Apple Passwords affordances when styling dark autofill.

Place the trusted-LAN and unencrypted HTTP notice in a smaller, centered, muted footer below the action and feedback. While submitting, disable the action and show the CSS-only circular indicator with **Signing in…** or **Signing out…** inside the button. Under reduced motion keep the indicator still; the text always conveys progress. Announce loading as status and present errors separately as alerts. Reserve one line for errors and let longer messages wrap and expand naturally. Keep the focus outline independent of subtle input borders.

## Dashboard hierarchy
The approved shell shows enabled-only estimated on/off/unknown counts, master power, temperature preference and brightness, a six-column scene grid (three on mobile), and accordion light cards. On short Dashboard or Settings views the status and security footer sits at the viewport bottom; tall content scrolls normally. Settings uses the same header and a Back button. The title is **Lighting** because the REST API does not expose a room name.
- A scene tile runs its preset in one tap. Amber means the last successfully applied scene whose targets are still supported by the current estimates, not an active physical state. The single **Details** control, with its info icon and label, opens that scene's preset targets without sending commands. Mark disabled targets inline and mute their rows. Omitted devices are unchanged.
- Use the same lightbulb in Dashboard, Settings and scene targets. Disabled lights remain muted and visible without power or expand controls. Unknown power offers a gray **Turn on** action and does not imply Off.
- Settings availability uses an amber/right or gray/left switch; unknown availability does not announce a checked value. During a save, the shared 44px bulb container shows the spinner and the switch retains the hub's value. Night light is no longer a dashboard control. External night-mode estimates still block normal-mode level adjustments.
- All four lamps have independent controls in firmware, including each corner's power. Display names currently come from compile-time configuration and render by stable device ID.
- Global brightness and temperature can exclude individual lamps. Explicit master All On/Off still addresses every enabled lamp regardless of those exclusions; label this distinction. Persistently disabled lamps remain visible, are not treated as Off, and receive no RF.
- [Fixed scenes](architecture.md#fixed-lighting-scenes) assign independent power and brightness targets. When both corners are on in a scene, their targets match without linking the controls. The comparatively strong Spiral Lamp gets lower targets in shared scenes; equal percentages do not imply equal light output. A scene badge must not claim active when device state is unknown or differs. Sparse scenes leave omitted lamps unchanged; the dashboard must not treat omission as Off. No custom scene editor in the initial release.
- Master controls are labeled **Power**, **Temperature preference** and **Brightness**. Brightness sits full width beneath the two upper groups, with a minus button, horizontal slider and plus button matching the individual brightness controls. Scenes keep the byline **Set the atmosphere.** Resync, Details and individual power buttons share a 100 × 44 px neutral control, including Details on mobile. Estimated On keeps the amber fill.
- Master brightness has no single authoritative estimate. When every included lamp shares one normalized brightness, the slider shows that value. When they differ, a compact **Mixed** label appears beside the heading and the slider starts at the average of the known included values; that average is not a measured level for every lamp. Mixed state still allows a deliberate common target. Unknown prerequisites disable the slider and relative buttons and never present unknown as 0%. No eligible lamps also disable the controls. The existing **Resync required** row stays below all master groups.
- **Resync:** Neutral refresh buttons beside Lighting and on a labeled row in eligible expanded cards open the same native dialog. The row byline is **Recalibrate lighting levels.**, or **Resync required** when recovery is needed. While the dialog is open the originating button uses an amber outline. The dialog defaults to Brightness and temperature, opens with focus on its heading, and offers Brightness only. The global included/excluded count follows the description in parentheses. Cancel and Resync stay equal width. No command is sent by dismissal. During execution the initiating button shows one centered spinner in place of its icon and label.
- Successful deliberate lighting commands show a short notice such as **Corner Right · On** or **Cozy applied**. Notices last about three seconds and replace the previous success notice. Failures stay separately dismissible. Polling, no-op results, cancelled dialogs and Details do not announce success.
- **Scene Details:** Show only with a selected scene. Use an amber-outlined info button while open and a compact popover anchored below it where space permits. Rows show names and right-aligned amber percentages or muted Off; disabled labels are inline and omitted targets never appear. The popover does not move surrounding content or submit a job.
- Temperature preference is separate from the scene: Warm (default after restart), Neutral, or Cool. Scene switching keeps the preference; preference switching preserves individual power and estimated brightness, including manual adjustments. When brightness remains known after the temperature change, the firmware does not home or restore it. Exclusions affect the current operation only. The dashboard displays the preference separately from per-lamp estimates: skipped, excluded, or partially updated lamps may differ. See the [developer Serial interface](radio-recovery.md#temperature-preferences).
- Individual brightness uses native slider steps submitted as normalized 0–100% (0% is not power off), plus relative +/- actions. A slider gesture submits only its final value. Master absolute brightness uses the same 0–100% commit and existing selected-target planner. Master +/- steps each included lamp by one native level from its own estimate; lamps already at that endpoint are skipped. Temperature uses Warm, Neutral and Cool at the planner's existing normalized targets. After an ordinary successful individual temperature change from known normal-mode state, the brightness slider and +/- controls remain available from the authoritative estimate. Resync is not required solely because temperature changed. Unknown levels are not replaced with guessed values. Dashboard and Settings bulb containers are 44 × 44 CSS pixels.
- Status labels distinguish requested/sent/estimated/unknown, pending and offline. Spinners reuse the sign-out style and reserve the initiating control's size. Keep scroll, focus and open accordions stable during requests. Warn persistently on failure or uncertainty until dismissed. Read fresh estimates before a new deliberate operation; never automatically replay or fabricate confirmation.
- Mock mode explicitly labeled. The UI must be keyboard accessible, focus-visible, screen-reader labeled; don't rely on color alone. Respect reduced motion.

## Component contract
Build reusable Button, Toggle, Slider, Card, Status, SceneTile, and DeviceCard (or equivalent). Keep device state in one store/service, not duplicated per widget. Test mobile and desktop layouts and long renamed device labels before approval.
