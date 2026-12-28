# Design system

**Wavora — Atmosphere, engineered.**

Warm, quiet and practical. Wavora is a lighting control surface, not a marketing page. Use consistent components, restrained amber accents and concise language. Authentication styles live in [`BrowserPages.h`](../firmware/wavora/BrowserPages.h). Dashboard and Settings styles live in [`DashboardPage.h`](../firmware/wavora/DashboardPage.h), with behavior in [`DashboardScript.h`](../firmware/wavora/DashboardScript.h).

## Visual foundations

Authentication pages and the dashboard use separate palettes. Use the semantic CSS custom properties defined in each stylesheet rather than repeating raw color values.

### Authentication palette

| Token | Value | Purpose |
| --- | --- | --- |
| background | `#171715` | Page |
| surface | `#252522` | Card |
| input-surface | `#1E1E1C` | Inputs and autofill |
| border | `#3A3A35` | Subtle outlines |
| text | `#F2EDE5` | Primary text |
| muted | `#BDB8AD` | Supporting and footer text |
| accent | `#E9B779` | Brand and submit button |
| on-accent | `#21180E` | Text on amber |
| focus | `#F4CF99` | Visible keyboard focus |
| danger | `#F0A3A3` | Error |
| radius-card | `16px` | Sign-in and locked cards |
| radius-control | `8px` | Inputs and buttons |

### Dashboard palette

| Token | Value | Purpose |
| --- | --- | --- |
| canvas | `#111110` | Page |
| bg | `#171716` | App shell |
| surface | `#242423` | Cards, master groups and panels |
| field | `#1d1d1c` | Buttons, inputs and disabled cards |
| stroke | `#3b3b37` | Outlines and separators |
| fg | `#f3f0e9` | Primary text |
| muted | `#b0afa7` | Bylines and secondary text |
| amber | `#e5b575` | Accent, selection, focus and status |
| ambertext | `#251b10` | Text on amber |
| amberwash | `#363026` | Lit bulb background |
| track | `#494742` | Slider track and unknown range |
| open-stroke | `#62513a` | Open light-card outline |
| disabled-stroke | `#333330` | Disabled light-card outline |
| switch-off | `#55534e` | Disabled availability switch |
| control | `44px` | Standard control size |

Dashboard radii are 12 px on the app shell, master groups, scene tiles, overlays and Settings rows; 13 px on light cards; 11 px on lamp glyphs; 9 px on buttons and notices; and 7 px on the accordion header. Keyboard focus uses a 2 px `--amber` outline.

- Use the system sans-serif stack, 14–16 px body text, 12–14 px supporting text and 24–32 px page titles.
- Use a 4/8/12/16/24/32 px spacing scale. Preserve compact, consistent spacing between headings and bylines.
- Use consistent Lucide-style line icons. All device cards use the same lightbulb icon, regardless of fixture type.
- Target 44 × 44 CSS px controls wherever practical. Details, Resync and individual power share a 100 × 44 px standard size, with responsive adjustments where needed. Details retains its label on mobile.
- Neutral buttons use a subtle border and an amber hover border. Selected actions use amber fill and dark text; open disclosures use an amber outline.
- Enabled interactive controls use a pointer cursor; unavailable controls use a not-allowed cursor. Do not rely on color alone.

## Authentication

Sign-in and locked pages use one responsive card, centered vertically and horizontally, with 24–32 px inner padding and sufficient scrolling space on small screens.

Center the brand, **Sign in to your lighting hub** subtitle and supporting text. Keep form labels start-aligned. Label the generated access key field **Password** and retain `autocomplete="current-password"` and password-manager compatibility.

Place the trusted-LAN and unencrypted-HTTP notice in a muted, centered footer. Show a circular progress indicator with **Signing in…** while submitting, disable duplicate submissions and announce progress. Reserve space for feedback while allowing long errors to wrap. Use the same progress treatment for sign-out; the dashboard logout button replaces its icon with a spinner.

## Dashboard layout

The dashboard and Settings share the same header and brand byline. Settings replaces the Settings icon with a Back arrow. The logout action remains in the header.

The dashboard heading is **Lighting**, with a compact summary of enabled lights and estimated power. Do not treat unknown power as Off. The main content is ordered as follows:

1. Master power, temperature preference and brightness.
2. Scenes.
3. Individual light cards.

The footer contains hub connectivity, available queue slots and the estimate/trusted-LAN/HTTP warning. Keep the separator and footer at the bottom on short pages; let long content scroll naturally. Center footer text on narrow screens. During initial loading, center the loader and **Loading dashboard…** status both vertically and horizontally; provide Retry on failure.

## Master controls

Use **Power**, **Temperature preference** and **Brightness** as group headings. Power and temperature share the upper row on wide screens; brightness spans the full width below. Stack groups on narrow screens.

- Power uses text-only **All on** and **All off** controls. Do not select either for mixed or unknown power.
- Temperature preference offers **Warm**, **Neutral** and **Cool**. The selected preference is a requested global target, not a claim that all lights match it.
- Brightness uses a minus button, horizontal slider and plus button. Match individual control geometry and center plus/minus symbols.
- When eligible lights have equal estimated brightness, show the common value. When they differ, label the heading **Average** and position the slider at the average of known included values. This is not a shared measured brightness.
- A slider commits one normalized target on release; +/- adjusts each eligible light by one native step. Never display unknown levels as 0%.
- Disable level controls when prerequisites are unknown or non-normal, or when no eligible devices exist. Place **Resync required** below all master groups, aligned left, when recovery is required.

Master power addresses all enabled lights. Master level adjustments apply only to eligible lights and never implicitly power on disabled, off or unknown-power lights. See [system architecture](architecture.md#selected-device-global-targets).

## Scenes

Use the section heading **Scenes** and the byline **Set the atmosphere.** Display the six preset tiles in a six-column grid on wide screens and a three-column grid on mobile. Use consistent icon sizing, generous vertical padding and readable names.

A tile activates its scene directly with one tap. Amber fill and dark text identify the last successfully applied scene whose targets still match authoritative estimates. Do not claim a physical active scene. Clear selection when estimates no longer support it.

Show a single **Details** button beside the section heading only while a scene is selected. Retain its info icon and text on mobile. Open a compact anchored popover without shifting surrounding content or sending a command. Use an amber outline while open. Dismiss by the close button, outside interaction or Escape; restore focus appropriately.

The scene name is the popover heading. List device names and right-aligned target percentages or Off, without redundant device icons. Show percentages in amber, Off in muted text and disabled labels inline as **(Disabled)**. Omitted targets do not appear. Disabled targets are muted and excluded from execution.

## Individual light cards

Each light is represented by an accordion card with a square 44 × 44 px bulb container, display name, concise status byline, expansion chevron and power action.

- Estimated on: show known brightness percentage and temperature label when available; highlight the power button and bulb treatment.
- Estimated off: byline **Powered off**.
- Unknown power: byline **Power unknown**, with a neutral **Turn on** action.
- Disabled: muted card and **Disabled** byline, without power or expansion controls.
- Unknown levels: convey unavailability without inventing percentages or mode values.

Expanded cards contain **Brightness** (minus, slider, plus), **Temperature** (Warm, Neutral, Cool) and a labeled Resync row where eligible. Use two columns on wide screens and stack on narrow screens. Keep level headings free of redundant inline values. Use the byline for compact state summaries.

Normal level controls require established eligible estimates. Unknown or externally established night-mode estimates block normal level adjustment. Night light is not a dashboard control.

## Settings

Use the same shell, heading/byline hierarchy and device icon container sizing as the dashboard. The Settings page contains availability switches for the device list.

Amber/right means enabled and gray/left means disabled. Unknown availability must not be announced as checked. Disabling a light leaves physical power unchanged, excludes it from lighting operations and prevents expansion of its main card. Re-enabling does not establish its physical power or levels.

During an availability job, replace the bulb icon with a spinner and retain the previous authoritative switch position until the hub refreshes.

## Resync dialog

Use the same neutral refresh-icon **Resync** button beside Lighting and on the individual card's labeled Resync row. The row byline is **Recalibrate lighting levels.** or **Resync required** when applicable.

Both entry points open a shared native confirmation dialog with a responsive width consistent with the dashboard. The title identifies the scope. Match the description to other section bylines; append the global included/excluded count in parentheses within the description.

Offer two compact radio choices:

- Brightness only
- Brightness and temperature (default)

Use 18 px radio circles, 15 px option text and compact 32 px option rows with no extra gap. Give Cancel and Resync equal widths. The selected initiating control has an amber outline while the dialog is open. Initial focus goes to the heading without a decorative heading outline; keyboard-operated controls retain visible focus. Dismissal sends no command. Confirming executes only the eligible confirmed scope.

Resync visibly resets brightness to minimum and, for full calibration, temperature to warmest. It does not turn lights on or restore their previous levels.

## Loading, feedback and accessibility

- Keep scroll position, keyboard focus and open accordions stable during polling and operations.
- Lock conflicting mutations while a deliberate operation is outstanding. Only the initiating control shows loading feedback; do not shift surrounding layout.
- Use a thin circular amber spinner. Match button spinners to text size and scene spinners to icon size. Replace the scene icon, not its name. Replace the full Resync icon/label slot with one spinner. Slider commits show directional loading feedback on +/- where applicable.
- Update displayed estimates and switches from the hub, not submitted intent. Do not optimistically declare a completed physical change.
- Successful deliberate non-noop lighting operations show a concise notice for about three seconds; replace the previous success notice. All scene activations follow the same notice policy. Polling, cancelled dialogs, Details and no-op results do not announce success.
- Keep failures and uncertain/partial outcomes dismissible and distinguish them from successful job completion. Never automatically replay an uncertain mutation.
- Preserve keyboard navigation, visible focus, accessible names, screen-reader status announcements and reduced-motion behavior. Target WCAG AA contrast without claiming formal conformance.
- Test at desktop and narrow mobile widths, including 390 px and 320 px. Label synthetic preview data clearly.

Use reusable controls and a shared authoritative state model. Consult [web architecture](web-architecture.md#dashboard-delivery) for transport and [testing](testing.md) for verification procedures.
