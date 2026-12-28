# Serial commands, diagnostics and recovery

Wavora reports the RadioLib error number and, if its one cleanup attempt also fails, that error number separately. Serial input does not wait for missing bytes; the menu still works when transmission is unavailable. RF sends and group execution run synchronously inside one background worker. Serial result text is printed after the job finishes, below its request ID.

- **Sent:** the firmware completed the RMT pulse sequence and RadioLib reported standby. This is not a lamp acknowledgment.
- **Failed before emission:** initial standby, frequency selection, or direct-TX setup failed before the firmware generated command pulses. No command was replayed. A successful cleanup leaves the radio available for a new explicit command.
- **Uncertain:** Direct TX started, but encoding, RMT setup, the 400 ms write wait, deinitialization, or the first final standby did not complete cleanly. A lamp may already have responded. Even if cleanup succeeds, the original outcome stays uncertain. Do not automatically retry, especially for relative controls.
- **Unavailable:** initialization was incomplete, standby could not be established during cleanup, or GPIO4 ownership could not be established after `rmtInit()` or `rmtDeinit()`. The fault is latched. New sends are blocked without further RadioLib calls; power-cycle the controller and CC1101. Startup only initializes the radio; it does not replay a command.

On a recoverable TX failure, cleanup requests standby once. If Direct TX started and RMT was released, the firmware holds GDO0 low and restores input mode after successful cleanup, or leaves the pin driven low if standby is still unconfirmed. Before Direct TX, the MCU has not driven the pin for that command, so cleanup does not force it into output mode. If `rmtInit()` fails, or `rmtDeinit()` fails after RMT owned the pin, GPIO4 ownership is treated as unknown: the firmware attempts CC1101 standby, latches the fault, and does not call `pinMode` or `digitalWrite`. Arduino ESP32 4.0.0 `rmtInit()` returns only success or failure and ignores the internal detach result, so a failed init cannot prove that Arduino still owns the pin. On a failed `begin()`, the MCU releases GDO0 and does not issue further RadioLib operations against a radio that may not be initialized. A later initialization step failing gets one standby attempt, but initialization still latches unavailable. This is a bounded software response, not proof of RF silence if SPI or the radio itself fails.

## LED strip cycle recovery

Preparing a command does not change the preset index. A successful send commits the next preset or the existing reset to 2700 K; a pre-emission failure leaves the index alone. An uncertain cycle or reset makes the index unknown. While unknown, `4t` and `at` are rejected before any transmission. Invalid or unsupported commands likewise send nothing.

If the radio is available, explicitly send `4w`, `4c`, or `4n` to re-establish the software cycle. These are the existing warmer, cooler, or night commands and **do change the lamp if it responds**. If the requested command succeeds at the transmitter, the next cycle starts at 2700 K, followed by 4000 K and 6500 K. A failed reset does not clear an unknown index, and there is no hidden synchronization command. A power cycle also resets the volatile index to its startup value, not the physical lamp state.

Group sends report each attempted command in order. A radio error stops the group without undoing completed sends or attempting the remaining lamps.

## Serial input

Use 115200 baud and select **Newline** or **Both NL & CR**. Input is case-insensitive, trims leading and trailing ASCII whitespace, and uses LF to finish each line. A CR before LF is accepted; a bare CR is not a delimiter. `m` shows the menu.

Compact commands use a device digit `1`–`4` or `a` first; the second character is an action (`1`, `0`, `+`, `-`, `w`, `c`, `t`, or `n`). For example, `11` turns Light01 on, `4t` cycles Light04, and `a0` turns all enabled lights off. The letter `t` means cycle as a compact action and temperature as a `set` dimension. Extended commands use separate tokens: `set a b 12` targets 12% for all eligible lamps, while `set a b 12 34` targets that percentage only for Light03 and Light04. A list is one token of distinct digits.

The sketch reads at most 16 available bytes and handles at most one complete line per loop. A line can have up to 32 bytes before LF, including spaces and any CR. If a line exceeds that limit, all remaining bytes up to LF are discarded and one `Command line too long.` rejection is printed. Embedded non-printable or non-ASCII bytes are rejected; empty lines and malformed commands do not send RF.

Every accepted mutation prints `Request <id> accepted.` It then runs in FIFO order and returns `Request <id> completed.` or `Request <id> failed.` followed by details. Full queues explicitly reject new submissions without assigning an ID. A request accepted behind a job can wait for that entire job; lighting prerequisites are checked when the request starts. UART input can still be lost on overflow, independently of the 32-byte line limit and the four-entry request queue. Do not treat missing output as proof a command did not run.

Use `jobs` for worker readiness, active ID, pending IDs, queue capacity, and on-demand heap and stack diagnostics. Use `net` for station status, IPv4, signal, retry count, retry countdown, mDNS and HTTP status, and free heap. Read-only `m`, `jobs`, `net`, `devices`, `state 1` (selectors `1`–`4`), and `temp` do not enqueue RF operations. State and preference queries show the last published snapshot, not estimates partway through an active operation. If task creation fails, mutations are rejected. If radio initialization fails, existing latched-radio recovery applies. After any failed request, separate accepted jobs can still run; wait until the queue is idle before issuing recovery commands based on a snapshot.

There is no partial-line timeout. Unfinished input stays buffered until LF or restart, and sitting idle never executes it. If you did not intend to complete a pending line, restart to discard it without submitting it. An already-oversized line can be cleared by sending LF, which rejects it without sending RF.

### Compact command reference

| Selector | Device |
| --- | --- |
| `1` | Corner Right |
| `2` | Corner Left |
| `3` | Spiral Lamp |
| `4` | LED Strip |
| `a` | All enabled devices |

| Action | Meaning | Example |
| --- | --- | --- |
| `1` | Power on | `11` |
| `0` | Power off | `10` |
| `+` | Brighter | `2+` |
| `-` | Dimmer | `3-` |
| `w` | Warmer | `4w` |
| `c` | Cooler | `4c` |
| `t` | Temperature cycle | `4t` |
| `n` | Native Night light | `1n` |

Night light and native cycle remain available through Serial and REST but are not dashboard controls. All-device relative commands have different eligibility rules from dashboard master brightness; see below.


### Lighting commands and calibration

Use individual lamp keys `1`, `2`, `3`, or `4`. Among the extended commands below, only `set` accepts `a` in the device position. Separate tokens with spaces. Percentages are one to three decimal digits representing `0–100`; signs, decimal points, and extra tokens are rejected.

- `state 1` — show estimated power, mode, native levels and their normalized percentages, or `unknown`. Sends nothing.
- `cal 1` — explicitly calibrate the warmest temperature, then minimum brightness. It may first exit night mode. Requires estimated power on; it never powers on implicitly.
- `cal 1 b` — calibrate minimum brightness without sending a temperature command. Requires estimated power on and estimated normal mode.
- `set 1 b 50` or `set 1 t 80` — set one normalized brightness or temperature target using relative commands. A known estimate in normal mode is required; calibrate explicitly if the level is unknown. An ordinary successful temperature target in established normal mode keeps a known brightness estimate, so brightness can be set again without `cal 1 b` solely because temperature changed. Cycle, Night light, unknown mode and uncertain RF still leave brightness unknown. Brightness 0% is minimum, not off.
- `set a b 50` or `set a t 80` — request a target for all eligible lamps.
- `set a b 50 12` or `set a t 80 124` — request a target only for the listed lamps. The optional selector is one token of distinct individual digits; order does not matter. Duplicate keys, `a` within the selector, and selectors on individual `set` commands are rejected.

Commands report completion or refusal. Completion is an estimate based on successful RF sends, not lamp acknowledgment. On the first failure the sequence stops; if emission was uncertain, the relevant lamp's estimates become unknown and the command is never automatically replayed. The synchronous [sequence limits and pacing](architecture.md#individual-calibration-and-target-execution) still apply inside the worker.

[Selected targets](architecture.md#selected-device-global-targets) report off and unknown-power skips separately. They send nothing if any estimated-on selection fails preflight. Already-at-target lamps do not send; after an execution failure later ready lamps are reported as not attempted. Excluded lamps remain untouched. Master `a1` and `a0` ignore selection and estimates, but they skip persistently disabled lamps and report those exclusions. A radio error still stops the remaining enabled lamps.

Serial master brightness includes `set a b 50`, `a+` and `a-`. `set a b 50` uses selected targets: off, unknown-power and disabled lamps are skipped, already-at-target lamps send nothing, and 0% is minimum brightness. `a+` and `a-` use the all-enabled relative path: every enabled lamp is preflighted, and estimated-off or unknown-power lamps are not skipped the way selected targets skip them. The dashboard master Brightness controls do not send `a+` or `a-`. Absolute dashboard targets reuse selected `/targets` with explicit eligible IDs. Relative dashboard +/- steps each included lamp from its own native estimate through per-device actions.

### Device enable flags

`enable 1` and `disable 1` queue a persistent availability change for that lamp. Disable is not Off and sends no RF. Both transitions invalidate that lamp’s estimates. `devices` prints the last published flags, a configuration fault, or `unavailable` until the worker has loaded settings. Accepted/pending is not effective; an earlier queued lighting job can still finish before a later disable commits. After the disable is effective, later execution sends no RF to that lamp. Serial enable/disable remain available when radio initialization fails.

If settings storage cannot establish a durable policy, lighting mutations fail with a configuration fault and send no RF. A failed `nvs_set_blob`, including `ESP_ERR_NVS_REMOVE_FAILED`, is treated as ambiguous. The RAM fault latch does not itself survive reboot; reboot reloads and validates the persisted record. Intentional all-disabled groups and scenes complete with exclusions. Recover only over USB with `devices recover confirm`. Recovery stores all lamps disabled, invalidates every estimate, and sends no RF. Re-enable desired lamps explicitly.

### Fixed scenes

Send `scene cozy`, `scene movie`, `scene gaming`, `scene hangout`, `scene late-night`, or `scene ambient`. Names are case-insensitive; temperature arguments, extra tokens, and unknown names are rejected. Scene activation uses the current temperature preference without changing it. Default targets live in [`HouseholdConfig.h`](../firmware/wavora/HouseholdConfig.h).

The [scene table and execution bounds](architecture.md#fixed-lighting-scenes) define what activation authorizes: power changes and visible calibration where needed, then target setting one included lamp at a time. Omitted lamps are left unchanged and are not reported. Already-matching included lamps are reported as skipped. On failure check the reported results: the firmware neither retries nor rolls back, and later included lamps in that scene stay unattempted. Completion describes estimated state, not measured output or lamp acknowledgment.

### Temperature preferences

- `temp` — show the selected preference without sending RF. This is not a lamp state.
- `temp warm`, `temp neutral`, `temp cool` — set the preference and adjust eligible lamps to 0%, 50%, or 100% temperature. Warm is the startup default; nothing is sent at startup.
- `temp neutral 12` — adjust only the corners for this request. The optional selector is one token of distinct `1`, `2`, `3`, `4` keys; order does not matter. The preference still applies globally to future scenes.

Off and unknown-power lamps are skipped without changing power. Lamps already at the target need no sends or brightness estimate. Every other selected lamp estimated on must have normal mode and known temperature and brightness; if any does not, the entire request is refused before RF. A valid no-op can update the preference. A failed operation retains the previous preference without retrying or rolling back, so lamps may no longer match it. Individual `set` and relative commands do not change the stored preference.

Use `state 1` (or the matching lamp key) to inspect estimates after a refusal or interruption. If only brightness is unknown and the lamp is estimated on in normal mode, `cal 1 b` establishes minimum brightness; then set the brightness you want preserved. If temperature or normal mode is unknown, `cal 1` establishes both baselines for a lamp estimated on; it may visibly change both settings. A lamp with unknown power must be deliberately controlled or excluded. Do not retry an uncertain send blindly. When known brightness is preserved, preference changes send only the temperature steps. [Restoration and pacing](architecture.md#independent-temperature-preferences) still apply if brightness is unknown or uncertain, and can visibly dim lamps while Serial remains available.

## Troubleshooting

| Symptom | Diagnostic or recovery |
| --- | --- |
| Dashboard cannot connect | Run `net`; check station IPv4, discovery and HTTP status. Confirm the client is on the same trusted LAN and can resolve `wavora.local`. Numeric IPv4 is for diagnostics, not an authenticated browser origin. |
| Dashboard asks for Resync | Inspect `state <device>`. An enabled, estimated-on device may lack known levels or established normal mode. Choose the appropriate explicit calibration. |
| Physical light differs from the estimate | Wait for an idle queue, inspect state and deliberately calibrate or control the lamp as needed. Do not automatically repeat a relative command. |
| Queue is full | Run `jobs` and allow admitted work to finish before submitting another deliberate operation. |
| Light is disabled | Check `devices`. Enable it intentionally if it should be controlled; enabling does not power it on. |
| Configuration fault | Inspect `devices`; if recovery is necessary, use direct USB and the confirmed all-disabled recovery command above. |
| Forgotten administrator access key | Follow the [administrator USB guide](../tools/admin/README.md). |
| Malformed or unresponsive Serial output | Confirm 115200 baud and LF, inspect USB connection, and restart the controller if necessary. Intermittent startup corruption has not been assigned a confirmed cause. |

See [RF reference](rf-reference.md) for wiring and waveform details, [system architecture](architecture.md) for request and estimate behavior, and [testing](testing.md) for verification.
