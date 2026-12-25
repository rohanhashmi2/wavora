---
name: wavora-ui
description: Build or review Wavora dashboard UI, device cards, lighting scenes, design tokens, accessible interactions, responsiveness, and visual consistency. Use whenever changing frontend appearance or behavior.
---

# Wavora UI workflow

1. Read root AGENTS.md, docs/design-system.md, and existing UI files. Inspect the existing tokens/components before introducing anything.
2. Identify which approved layout/interaction is changing. Preserve current design and scope unless the owner explicitly requests a redesign.
3. Prefer existing shared components. Add or adjust a semantic token only if genuinely reusable. Use one icon family; no decorative filler or invented device telemetry.
4. Wire real interaction to the existing typed state/transport. Explicitly label mock mode. Reflect pending, failure, offline, estimated, mixed and unknown conditions. Never claim RF acknowledgment.
5. Check stable IDs, independent lamp controls, and per-device exclusions for global level adjustments. Future scenes assign per-device targets, matching the corners when both are included without linking their controls. Verify renaming doesn't break selections or scenes. Explicit master all-on/off addresses all lamps.
6. Review keyboard focus, labels, ARIA semantics, target sizes, contrast, reduced motion; no status conveyed by color alone. Check narrow phone and desktop widths, long device names, and empty/error/offline states.
7. Run existing formatter, lint, typecheck, tests, and build where applicable. If browser screenshots are available, inspect representative desktop/mobile states; otherwise disclose the missing visual check.
8. Report changed files, real verification output, screenshots if available, any deviations from the design system, and unresolved issues. Follow docs/handoff.md.
