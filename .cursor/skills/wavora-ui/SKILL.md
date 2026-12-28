---
name: wavora-ui
description: Build or review Wavora's embedded dashboard, authentication pages, lighting controls, device cards, Settings, design tokens, accessibility, responsive layouts and interaction feedback. Use for frontend appearance or behavior changes.
---

# Wavora UI workflow

## Establish scope

1. Read root `AGENTS.md` and `docs/design-system.md`. Inspect the actual UI in `firmware/wavora/DashboardPage.h`, `DashboardScript.h` and `BrowserPages.h` as applicable.
2. For network or command behavior, consult `docs/web-architecture.md` and the existing typed endpoints. For state, scenes and calibration rules, consult `docs/architecture.md`.
3. Preserve the current visual design and interaction contract. Change only the requested component or behavior; do not restyle unrelated areas.

## Implement consistently

- Use existing semantic tokens, shared controls, the warm amber palette and consistent icons. Avoid decorative filler and arbitrary spacing or color overrides.
- Preserve the common Dashboard/Settings shell, responsive scene grid, independent accordion light cards, shared action styles, compact bylines, centered loading and bottom-aligned footer.
- Use stable device IDs rather than display names. Master power addresses enabled devices; master level operations include only eligible devices. Disabled devices are excluded and do not implicitly change physical power.
- Keep the authoritative estimates in the shared state model. Preserve unknown and estimated states; never fabricate measurements, optimistically claim a physical change or treat RF success as acknowledgment.
- Use the existing serialized mutation and polling workflow. Keep scroll, focus and open accordions stable. Limit loading feedback to the initiating control. Never replay an uncertain request.
- Scene tiles activate directly. Details is a read-only disclosure of a selected scene and does not submit commands. Resync requires explicit confirmation; no command is sent by dismissal. Night light is not a dashboard control.
- Label synthetic data clearly and keep mock interactions functional. Do not put mock assets or private data into production firmware.

## Verify efficiently

- Choose applicable checks using `docs/testing.md`. Do not launch a browser, compile firmware or run unrelated tests for a documentation-only or explicitly text-only edit.
- For meaningful visual or interactive changes, check affected states at desktop and narrow mobile widths (including 390 px and 320 px where applicable). Reuse the existing synthetic dashboard fixture.
- Check keyboard focus, accessible names, status announcements, target sizing, contrast, reduced motion and long device labels. Do not rely on color alone.
- For script behavior changes, check the actual extracted JavaScript syntax and relevant dashboard assertions; run HTTP regressions when the served routes or transport contracts change.
- Inspect the final diff and relevant visual results. If a required browser or hardware check is unavailable, disclose it rather than claiming success.
- Stop temporary preview servers and clean only transient artifacts created for the current task. Preserve intended screenshots or deliverables.

Report changed files, actual verification and any consequential deviations concisely. Update the relevant current-state documentation if behavior changes. Do not create a handoff or milestone log. Follow the root Git policy.
