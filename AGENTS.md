# Wavora — repository instructions

Wavora is a local-first ESP32/CC1101 RF lighting controller with Arduino C++ firmware, embedded vanilla HTML/CSS/JavaScript, and Python-driven host tests.

## Work within the existing project

- Inspect the relevant implementation and existing changes before editing. Make small, focused, reviewable changes; do not redesign, refactor or expand scope without an explicit request.
- Read [system architecture](docs/architecture.md) and [RF reference](docs/rf-reference.md) before firmware, device or protocol changes. Read [web architecture](docs/web-architecture.md) before HTTP, authentication or REST changes.
- For frontend visual or interaction changes, read [design system](docs/design-system.md) and invoke the [wavora-ui skill](.cursor/skills/wavora-ui/SKILL.md), or read it directly if skill discovery is unavailable.
- Preserve existing working sketches, local modifications, dependency versions, board settings and partition layout. Ask before replacing the toolchain, changing RF waveforms, flashing hardware, publishing, or adding dependencies or external services.
- Use straightforward C++ modules compatible with the existing Arduino toolchain, vanilla JavaScript and Python. Validate external inputs at boundaries. No unnecessary frameworks, package managers, build systems, databases or cloud services.

## Lighting and security invariants

- Keep a single serialized RF worker. Preserve bounded transmissions and the experimental RF values; do not invent codes or control devices outside the intended household.
- Use stable device IDs for commands, selections and scenes independently of display names. Keep light controls independent. Excluded or disabled lights must remain untouched.
- Treat lighting states as estimated or unknown. A completed job is not physical lamp acknowledgment. Never silently power on a lamp, change mode, calibrate, or replay an uncertain mutation.
- Preserve the trusted-LAN-only, same-origin HTTP model, server-side authorization and CSRF protections. Do not expose the API publicly.
- Never read or distribute private credentials unnecessarily. Keep credentials, tokens, private network details and private images out of tracked source, logs, screenshots and shared build artifacts.

## Git policy

The maintainer exclusively performs Git write operations. Agents may use read-only Git commands only.

- Use `git --no-optional-locks status` and `git --no-optional-locks diff` for inspection.
- Never execute `git add`, `commit`, `push`, `pull`, `fetch`, `merge`, `rebase`, `reset`, `stash`, `checkout` or `switch`. Never create/delete branches or tags, modify remotes, change Git configuration or otherwise write Git state.
- Do not bypass this policy through elevated permissions or another tool. Provide the exact manual commands when a Git write is required.

## Naming conventions

- Directories and documentation filenames: kebab-case, except established names such as README.md, AGENTS.md and SKILL.md.
- Production Arduino sketch: lowercase, with the primary `.ino` basename matching its parent folder.
- C++ module filenames and classes: PascalCase. Functions: camelCase. Constants: kPascalCase.
- Python filenames: snake_case.
- Archived sketches and their matching folders retain their existing names.

## Verification and resource use

Use [testing](docs/testing.md) to select the smallest relevant set of checks for the actual change.

- Documentation-only changes: check Markdown links, anchors and content consistency; run `git --no-optional-locks diff --check`. Do not compile firmware, stage builds, launch browsers or run implementation regression suites.
- Small copy or cosmetic changes: limit checks to the affected markup, styles and behavior. If the maintainer requests a text-only edit with no tests, respect that scope and report the checks not run.
- Behavioral firmware, REST or UI changes: run focused regression suites covering affected logic and relevant failure paths. Use applicable syntax checks; do not invent a lint command or introduce a linter solely to satisfy a checklist.
- Run a full regression or production Verify when the scope warrants it, not for every edit. Do not rebuild identical baselines without a stated need. Report stub and production figures separately.
- Never upload to or otherwise operate physical hardware without explicit authorization. Do not claim a hardware check unless it was actually performed and reported.
- Reuse existing fixtures, keep scratch files outside tracked sources, stop previews and test processes started for the task, and remove only temporary artifacts created by that task when they are no longer needed. Preserve intentionally retained outputs.

## Review and documentation

- Inspect the final diff, identify changed files, and report actual checks and results, failures, skipped verification and consequential limitations. Keep reports concise.
- Maintain documentation as a description of the current system, not a running change log. Update the appropriate document only when behavior, configuration, API contracts or verified procedures change.
- Do not create milestone journals, handoff files or repeated historical reports. Git preserves project history.
- Do not fabricate results, promise physical acknowledgment, or describe incomplete checks as passing.
