# Proposed architecture and milestones

This is a proposal, not implemented code. Keep the first phase small. Prefer the existing Arduino toolchain first; PlatformIO may be adopted only after proving compatible RadioLib 8.0.0 / Arduino ESP32 4.0.0 builds and RF parity. No NestJS, database, message broker, cloud or Docker dependency needed for initial local use.

## Target repository
```text
wavora/
  AGENTS.md
  .cursor/skills/wavora-ui/SKILL.md
  README.md
  .gitignore
  docs/
    rf-reference.md
    architecture.md
    design-system.md
    handoff.md
  firmware/
    legacy/            # actual verified controller snapshot
    ...                # modular firmware, layout depends on selected toolchain
  tools/
    frequency-scanner/ # actual working .ino + matching parent directory
    pulse-capture/     # actual working .ino + matching parent directory
  web/                 # Next.js, TypeScript, shared component tokens (later)
  .github/workflows/   # CI as commands become real
```

## Boundaries
- Firmware: radio driver, protocol encoder, device/command registry, serialized TX service, serial adapter initially. Separate pure frame generation from GPIO timing and hardware functions so native unit tests can inspect frame construction. Retain proven 5 repetitions, frequency, output power, pins, gaps.
- Next phase: hub HTTP API on trusted LAN; local Next.js server on user's computer proxies requests to hub address from server-only configuration. No browser-to-ESP CORS dependency. Use a typed mock transport for UI work. Do not expose either service publicly; validate commands and add local access control before wider LAN deployment. Decide host/binding, authentication and CSRF/origin protections explicitly before enabling real controls.
- Device configuration (stable IDs, mutable names, groups, preferences): one authoritative persistent source, proposed ESP32 Preferences/NVS for small configuration; evaluate with actual firmware implementation. No per-slider-move flash writes. Separate user desired configuration from estimated runtime state. Start unknown after restart rather than trusting old physical state.
- State/sync: use 7/11 level counts; endpoints need saturation testing. Serialize all radio operations including groups. A send means requested waveform emitted, not device state confirmed. Bound retries; avoid blindly repeating relative commands. Resync must be user initiated, preserve power state when possible and announce if a baseline alters other values.
- API contract later: GET health/devices, PATCH display name, POST explicit device actions and level targets, group/scene operations and deliberate resync. No arbitrary RF input from the UI. Stable IDs, validated requests, structured errors, distinguish pending/sent/estimated/unknown. Mock shares same contract.
- UI: Next.js App Router, strict TypeScript, Tailwind/CSS tokens and small reusable components. Keep Next server hosting separate from ESP32. No cloud hosting requirement.

## Milestones
1. Repository bootstrap/import: inspect files, preserve verified local sketches byte-for-byte, documentation, .gitignore, README, no application scaffolding yet, choose license with owner. No changing or flashing code.
2. Modular firmware: maintain legacy snapshot, choose toolchain, add registry/encoding/TX parity tests and serial compatibility; compile; owner verifies physical lamp behavior.
3. Local API and persistence: validate requests, queue, state tracking, mock contract tests; owner verifies LAN use.
4. UI mock: follow design system, implement fixed scenes, grouping/detach, rename, global/individual controls; owner reviews desktop and mobile screenshots.
5. Real integration and synchronization: endpoint baseline, mapping, mixed/unknown states, night-mode behavior, tests and owner acceptance.
6. CI and public GitHub polish: clean build from clone, documentation, license chosen by owner, check credentials/privacy, confirm before pushing or publishing.

No custom scenes, automatic device learning, schedules, physical remote or PCB design for initial release. Do not create advanced features just because they appear in a roadmap.
