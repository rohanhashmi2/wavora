# Wavora design system — initial proposal

Brand: **wavora.** / **Atmosphere, engineered.** Warm, quiet, practical; a lighting control surface, not a marketing landing page. Tokens below are proposed and can be refined against the owner's approved preview.

## Tokens
Define semantic CSS custom properties, consumed by Tailwind or shared styles. Avoid raw hex in individual components.

| Token | Proposed value | Purpose |
|---|---|---|
| background | #171715 | page |
| surface | #252522 | card |
| surface-raised | #30302C | hover / nested surface |
| border | #45443E | outlines |
| text | #F2EDE5 | primary |
| muted | #BDB8AD | secondary |
| accent | #E9B779 | warm amber accent |
| accent-subtle | #443323 | selected/on background |
| on-accent | #21180E | text on amber |
| success | #8FC8A1 | positive state |
| warning | #F2CA82 | uncertain/mixed |
| danger | #F0A3A3 | error |
| focus | #F4CF99 | visible focus |

Use 4/8/12/16/24/32 px spacing; 12 px card radius, 8 px control radius, full pill for a toggle only where appropriate. Use a single sans-serif family (system stack acceptable); 14–16px body, 12–14px supporting, 24–32px page title. Use Lucide icons consistently (install only if not already available). Target WCAG AA contrast; test text, focus, disabled and selected states. Minimum target 44x44px wherever practical.

## Dashboard hierarchy
One Living Room page: compact brand + hub connection, active count, All On/Off; scene grid; global brightness and temperature; three zone cards with advanced controls collapsed. Mobile single column; wide displays balanced two-column controls. Avoid redundant copy, ornamental badges, fake metrics, and gratuitous gradients; optional simple room illustration only if it helps.
- Sofa Glow = corner-right + corner-left, linked by default. Detach a member to expose separate controls; exclude detached member from group commands until explicitly rejoined. Rejoining needs a deliberate alignment policy; never silently force it on. Global all-on/off overrides exclusions (label this).
- Spiral and TV Glow are independent. Display names editable in device management; stable IDs remain unchanged.
- Scenes only set on/off, preserve brightness/CCT. No custom scene editor in initial release.
- Default scene membership: Cozy sofa+spiral; Movie TV only; Gaming sofa+TV; Hangout all; Late Night sofa only; Ambient spiral+TV. Allow exclusion from scenes/global adjustments separate from explicit master all-on/off. Scene badge must not claim active when device state is unknown or differs.
- Global brightness: relative 0–100% maps minimum-to-maximum (0% is not power off). Temperature: warm-to-cool normalized slider (avoid fictitious exact Kelvin). Show mixed/unknown value until synchronized. Individual advanced controls use the same components and scale. Apply on commit/debounce rather than blasting RF while dragging.
- Status labels distinguish requested/sent/estimated/unknown, pending and offline. On failure retain prior known estimate or mark uncertain; expose retry. No fabricated confirmation.
- Mock mode explicitly labeled. The UI must be keyboard accessible, focus-visible, screen-reader labeled; don't rely on color alone. Respect reduced motion.

## Component contract
Build reusable Button, Toggle, Slider, Card, Status, SceneTile, DeviceCard, GroupCard (or equivalent). Keep device state in one store/service, not duplicated per widget. Test mobile and desktop layouts and long renamed device labels before approval.
