# Approved architecture and milestones

Wavora will be a standalone application hosted by the existing ESP32/CC1101 controller. The standalone web and API features are approved direction, not implemented code. Keep the existing Arduino toolchain; PlatformIO may be adopted only after proving compatible RadioLib 8.0.0 / Arduino ESP32 4.0.0 builds and RF parity.

## Standalone runtime
- Build the frontend with React, Vite, strict TypeScript, and Tailwind. The ESP32 serves the compiled static assets and an embedded C++ REST API from the same origin. The browser uses relative API URLs; no reverse proxy, separate server, or cross-origin setup is required.
- Use LittleFS as the proposed web asset storage and ESP32 NVS (via Preferences) for small persistent configuration. USB is the initial firmware update path; OTA is not part of this phase.
- Use `wavora.local` on the local network via mDNS, with the ESP32's LAN IP as a fallback where mDNS is unavailable. A phone or computer can open the web UI in a browser, but no laptop, Node.js or Next.js server, cloud, database, or additional hardware is required at runtime. Development machines are for building and USB updates only.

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
    wavora/            # modular Arduino firmware
    tests/             # host-side firmware checks
  tools/
    frequency-scanner/ # actual working .ino + matching parent directory
    pulse-capture/     # actual working .ino + matching parent directory
  web/                 # React/Vite frontend source (later)
  .github/workflows/   # CI as commands become real
```

## Boundaries
- Firmware: radio driver, protocol encoder, device/command registry, serialized TX service, and Serial adapter. Separate pure frame logic from GPIO timing and hardware functions so native tests can inspect frame construction. Retain the proven five repetitions, frequencies, output power, pins, and gaps.
- Device configuration (stable IDs, mutable names, groups, preferences): NVS is the authoritative persistent source for small settings. No per-slider-move flash writes. Separate desired configuration from estimated runtime state; start unknown after restart rather than trusting old physical state.
- State/sync: use 7/11 level counts; endpoints need saturation testing. A successful send means the requested waveform was emitted, not that a lamp changed state. Keep states estimated or unknown unless there is actual feedback. Resync must be user initiated, preserve power state when possible, and announce if a baseline alters other values.
- API contract later: GET health/devices, PATCH display name, POST explicit device actions and level targets, group/scene operations and deliberate resync. No arbitrary RF input from the UI. Stable IDs, validated requests, structured errors, distinguish pending/sent/estimated/unknown. Mock shares same contract.
- UI: retain the [design system](design-system.md), including the Living Room layout, warm amber tokens, responsive and accessible controls, fixed scenes, grouping/detach, renaming, exclusions, and global/individual controls. Use the same typed API contract for a clearly labeled mock transport and the on-device UI. Preserve power-only scenes and distinguish pending, offline, estimated, mixed, and unknown states without fabricating confirmation.

## Estimated lighting state

Milestone 3A adds typed device capabilities and a fixed-size, RAM-only estimate for each stable `DeviceId`. `CommandService` owns the model and exposes `estimatedState(id)` as a read-only view (`nullptr` for an invalid ID). Query it under the same synchronous, non-reentrant contract as dispatch. The display name, registry order, and strip's next software cycle preset are not physical state.

All fields start unknown. Known native indices are zero-based: dimmest to brightest and warmest to coolest, `0–6` for the floor lamps and `0–10` for the strip. Index zero is not off. Indices are ordinal, not calibrated light output or Kelvin. The strip's verified preset commands are listed separately from its native levels.

- **Sent ON/OFF:** estimate the requested power and clear brightness, temperature, and mode; retention across power commands is not assumed.
- **Sent relative adjustment:** step a known in-range index only when estimated on and in normal mode. Model arithmetic clamps at the endpoints; it does not establish physical saturation. Temperature changes discard brightness because the resulting level is not established. A temperature adjustment on an estimated-on strip marks normal mode based on the observed exit from night mode, but does not infer a temperature index.
- **Sent cycle or night:** discard both levels. Cycle leaves mode unknown; night marks an estimated-on lamp as night without choosing a color. Non-power commands do not infer a power change.
- **Pre-emission failure or unavailable:** preserve the estimate. **Uncertain:** invalidate the entire attempted lamp's estimate. Groups apply outcomes per attempted lamp; unattempted lamps keep their prior state.

No commands establish an absolute native level in this milestone; non-unknown level inputs are explicit host test fixtures. No calibration or resynchronization is sent. The original handheld remotes, missed packets, or lamp restarts can make estimates stale. None of these states represent lamp acknowledgment.

## Normalized targets and relative plans

Milestone 3B adds a pure C++11 `LightingPlanner`, not an execution path. For a capability with `N` levels, let `span = N - 1`. An integer percentage `p` maps to `(p * span + 50) / 100`; a native index `i` maps back to `(100 * i + span / 2) / span`. All divisions are integer divisions. Both mappings round to the nearest integer, with exact halves rounded toward the higher value. They reject percentages outside `0–100`, indices outside `0–(N - 1)`, and counts outside `2–255`, without changing the output. The installed devices have 7 or 11 levels, and every native index for those counts round-trips through its canonical percentage. Arbitrary percentages are quantized, and larger hypothetical counts need not round-trip through integer percentages.

Brightness 0% means minimum brightness, not power off; 100% means maximum. Temperature 0% means warmest; 100% means coolest. Neither percentage represents measured lumens, calibrated Kelvin, or uniform physical increments.

`planLightingTarget(capabilities, estimate, dimension, percent)` returns a status, mapped target, relative action, and invocation count. It rejects invalid dimensions, percentages, or counts first, then unsupported relative control. Valid supported requests require estimated power on, estimated normal mode, and a known in-range index, in that order. Out-of-range estimates are treated as unknown. Only a ready plan carries an action and a nonzero count. An already-at-target result carries zero commands; invalid and unsupported requests have no mapped target in the result.

Increasing brightness selects `Brighter`, decreasing selects `Dimmer`; increasing the temperature index selects `Cooler`, decreasing selects `Warmer`. The count is the absolute index difference, at most six or ten invocations for the installed lamps. It is not the five RF frame repetitions within each existing send. This module never executes a plan or mutates its input state, and it does not power on, exit night mode, calibrate, or retry.

A plan describes one dimension from one snapshot. Do not combine precomputed temperature and brightness plans: under 3A, a temperature change invalidates brightness, consistent with the owner-observed Spiral behavior. Future execution must use the current estimates after each outcome. The current firmware has no path to establish an absolute native level from an unknown one, so host fixtures demonstrate ready plans without claiming physical calibration.

## Constraints to verify before integration
- **Flash and memory:** budget the application, LittleFS assets, and NVS within the actual partition table. The current sketch's reported application limit is not total flash. Measure free heap, largest free block, and task stacks with Wi-Fi, concurrent HTTP requests, and RF activity; static compilation figures do not establish runtime headroom. Set budgets from those measurements before expanding the frontend.
- **RF ownership:** one execution path owns the radio and command state. Serial and HTTP submit bounded requests; group commands are serialized, and queue saturation must be reported. Bound retries and never blindly repeat a relative adjustment.
- **Wi-Fi and pulse timing:** Wi-Fi activity and scheduling can introduce timing jitter. Compare physical pulse timing and lamp response with Wi-Fi off, idle, and under load before treating the networked build as RF-equivalent. Host mock traces do not prove on-air timing.
- **Local access:** do not expose the ESP32 API to the internet. Define LAN binding, authentication, and CSRF/origin protections before enabling real controls; same-origin hosting is not access control. Validate requests and reject arbitrary RF input. Never commit credentials or tokens to Git, including in firmware, frontend assets, or example configs.

## Milestones
1. Repository bootstrap/import: inspect files, preserve verified local sketches byte-for-byte, documentation, .gitignore, README, no application scaffolding yet, choose license with owner. No changing or flashing code.
2. **Modular firmware — complete:** preserved the legacy snapshots, added modular RF and Serial handling, and passed host regression tests, Arduino IDE Verify, and [owner-reported physical command checks](handoff.md#milestone-2-physical-verification). This does not establish instrument-measured pulse timing, long-duration reliability, or lamp acknowledgment.
3. **Local API and persistence:** 3A adds device capabilities and estimated state; 3B adds normalized targets and bounded relative planning. Plan execution, local API, queues, persistence, mock contract tests, and LAN verification have not started.
4. UI mock: follow design system, implement fixed scenes, grouping/detach, rename, global/individual controls; owner reviews desktop and mobile screenshots.
5. Real integration and synchronization: endpoint baseline, mapping, mixed/unknown states, night-mode behavior, tests and owner acceptance.
6. CI and public GitHub polish: clean build from clone, documentation, license chosen by owner, check credentials/privacy, confirm before pushing or publishing.

No custom scenes, automatic device learning, schedules, physical remote or PCB design for initial release. Do not create advanced features just because they appear in a roadmap.
