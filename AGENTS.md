# Wavora — repository instructions

Wavora is a local-first, ESP32/CC1101 RF home lighting controller. Read docs/rf-reference.md and docs/architecture.md before changing hardware/protocol/device behavior, and docs/design-system.md before UI work. Invoke the wavora-ui project skill for visual changes (or read it explicitly if discovery is unavailable).

## Scope and safety
- Work in small, reviewable milestones. Inspect existing code first; preserve working sketches and local modifications. Ask before overwriting, replacing the toolchain, flashing physical hardware, publishing or adding paid services.
- Treat RF reference values as verified experimental inputs; do not invent command codes or modify waveforms without tests and approval. Single radio queue; bounded transmissions; no continuous RF or control outside the owner's devices.
- Store stable device IDs separately from mutable display names; request selections and future scenes reference IDs. Keep all device controls independent. Treat sent commands as estimates, not confirmed hardware status. Don't silently power on, activate modes, or overwrite excluded devices.
- No cloud service, database, authentication framework or UI library proliferation unless justified. Do not expose the ESP32 API to the Internet. Keep credentials, user IPs, tokens and private photographs out of tracked files, logs, screenshots and example configs.
- Use strict TypeScript, explicit interfaces, validation at boundaries, consistent naming, and focused reusable modules. Prefer straightforward code over abstractions for hypothetical needs.
- Use the existing package manager and lockfile, pin firmware dependency versions, and document exact build prerequisites. Never fabricate test results.

## Git policy
- The repository owner exclusively performs all Git write operations. Agents may only use read-only Git commands; use `git --no-optional-locks status` to avoid incidental index writes.
- Never execute `git add`, `commit`, `push`, `pull`, `fetch`, `merge`, `rebase`, `reset`, `stash`, `checkout`, or `switch`. Never create or delete branches or tags, modify remotes, change Git configuration, or otherwise write Git state.
- Do not request elevated permissions or use another tool to bypass this restriction. When a Git write operation is needed, provide the recommended commands for the owner to run manually.

## Naming conventions
- Directories and documentation filenames: kebab-case.
- Arduino sketches: lowercase; the primary `.ino` basename must match its parent folder exactly (for example, `firmware/wavora/wavora.ino`).
- C++ module filenames and classes: PascalCase. Functions: camelCase. Constants: kPascalCase.
- Python filenames: snake_case.
- Existing archived sketches and their matching folders are exempt; preserve their original names.

## UI
- Use shared tokens and components; no one-off color/spacing values or redesign without approval. Dark warm amber, accessible contrast and keyboard navigation, responsive layout. Label and disable unavailable actions, present stale/unknown/estimated state honestly.
- For UI work, use docs/design-system.md and .cursor/skills/wavora-ui/SKILL.md. Mock data must be explicitly identified, and mock controls must actually change mock state.

## Verification
- Before finishing: run applicable formatter/lint/typecheck/build/tests; inspect diffs and capture real command results. Never claim hardware tests without owner confirmation.
- Include changed paths, architecture decisions, actual tests and outputs, known risks, and exact next steps in the handoff (docs/handoff.md).
- Keep docs aligned with code; avoid unrelated changes.
