# Web architecture

Wavora hosts its dashboard and authenticated REST API directly on the ESP32 using ESP-IDF HTTP Server at `http://wavora.local`. The frontend consists of embedded HTML, CSS and vanilla JavaScript served from the same origin. All lighting mutations use the shared request scheduler and dedicated lighting worker described in [system architecture](architecture.md).

## Local network and security boundary

Wavora is intended for trusted local networks. It does not expose an access point, public ingress, cloud service or OTA update endpoint.

**Plain HTTP does not encrypt credentials, session tokens or commands, authenticate the server, or protect against on-path observation or modification.** Authentication, CSRF protection and mDNS do not remove these risks. Do not port-forward the service or expose it to the internet. Restrict untrusted or guest devices through network policy. The station interface and the local hostname are not security isolation by themselves.

The server accepts `wavora.local` or `wavora.local:80` as Host. Numeric IPv4 is for diagnostics, not an additional authenticated browser origin. mDNS provides discovery, not authorization; one Wavora per multicast domain avoids hostname collisions.

## Server and embedded assets

The ESP-IDF `esp_http_server` component runs in its own task, separate from the Arduino loop and lighting worker. Handlers admit typed requests, return job identities and never wait for lighting execution. Handlers are synchronous within the HTTP task, so slow clients can delay other clients.

- Reject oversized or unsupported request bodies before reading them; handle partial reads within a bounded deadline.
- Never hold a worker or credential lock during socket I/O.
- Serve authenticated resources with `Cache-Control: no-store`.
- Serve embedded, uncompressed HTML/CSS and JavaScript without a filesystem mount, frontend build toolchain, separate asset upload or external dependencies.
- Restrict browser scripts and connections to the same origin with Content Security Policy; forbid framing and inline scripts.

HTTPS is not implemented. Any future HTTPS deployment would need a validated certificate identity, client trust, certificate rotation and resource measurements; browsers must not be instructed to bypass certificate errors. The [isolated web resource probe](../tools/web-probe/README.md) is a separate engineering utility, not production firmware.

## Flash layout and resource constraints

The Arduino ESP32 4.0.0 board target `esp32:esp32:esp32doit-devkit-v1` uses DIO flash and the configured 4 MiB `default.csv` layout. Its build limits are 1,310,720 bytes application flash and 327,680 bytes IDE data memory. This identifies the configured layout, not a physical flash or eFuse measurement.

| Partition | Offset | Capacity (bytes) |
| --- | --- | ---: |
| NVS | `0x9000` | 20,480 |
| OTA selection metadata | `0xE000` | 8,192 |
| App 0 | `0x10000` | 1,310,720 |
| App 1 | `0x150000` | 1,310,720 |
| Filesystem | `0x290000` | 1,441,792 |
| Core dump | `0x3F0000` | 65,536 |

The bootloader and partition table are written at `0x1000` and `0x8000`. Two app slots are not a combined application budget and do not imply implemented OTA or rollback.

Keep firmware and embedded assets within the application slot. Before increasing resource use, measure linked flash and static RAM, free and largest allocatable internal heap, and task stack high-water marks with networking, authentication, asset serving and RF activity. Static RAM figures are not runtime heap measurements.

The installed core also includes alternative CSV layouts (`no_ota.csv`, `huge_app.csv`, `min_spiffs.csv`), but these are not verified alternatives for the current board configuration. A partition change requires verified physical capacity, matching compiler limits, a compatible upload and recovery procedure, and backed-up settings. Do not assume data survive an erase or partition relocation. See [testing](testing.md) for current production measurements.

## Administrator credentials and sessions

One administrator account, `admin`, authenticates with a device-generated 256-bit access key. There is no default key or human-chosen password. Provisioning, verification, rotation and recovery are deliberate USB operations; see the [administrator guide](../tools/admin/README.md). The key is displayed once upon issuance, then stored only as a verifier. There is no network credential-maintenance route.

Credential profile 2 stores a SHA-256 verifier of the 32 random key bytes, checked with a constant-time comparison. This is suitable for uniformly random high-entropy keys, not a password-hashing recommendation. Unsupported profiles cannot authenticate or be overwritten by this firmware. NVS is not assumed encrypted; flash encryption and secure boot are not assumed. A copied verifier is not itself a usable access key; a captured plaintext key remains usable until replaced.

Sessions use opaque 256-bit tokens generated from the SDK CSPRNG with an active entropy source. Up to four sessions are retained in RAM. Server deadlines are seven days idle and 30 days absolute. Restart, credential replacement and observed station changes invalidate sessions; logout revokes the corresponding session. A previously accepted lighting job is not cancelled by logout or session loss.

Bounded per-source and device-wide login rate limits and cooldowns prevent permanent network lockout. Credentials are checked outside the lighting worker. Keys, cookies, tokens and private firmware artifacts must not appear in logs or distributed files.

## Request authorization

Every protected route requires server-side authorization before private data access or job admission. Browser login and writes require the exact origin `http://wavora.local`; authenticated writes additionally require the session-bound CSRF token. Cross-origin access is not granted. No GET route changes lighting state. Host checking, authentication and CSRF are independent controls; the dashboard's visible controls are not an authorization boundary.

## Authentication and HTTP routes

- `GET /` renders a locked, sign-in or signed-in page. `GET /auth.js` serves the built-in same-origin form handler. There are no external assets, credential-bearing URLs, or client storage for authentication beyond the cookie. Authentication responses are `no-store`; the page CSP limits scripts and requests to the same origin and forbids framing.
- `POST /api/v1/session` takes an `application/json` object with exactly `username` and `password`, the latter being the generated access key. Successful login returns `200` and a host-only `wavora_session` cookie (`Path=/; HttpOnly; SameSite=Strict; Max-Age=2592000`, no `Secure` on HTTP). This lets the browser retain the cookie for up to 30 days; activity refreshes only the server idle deadline, not the cookie or absolute deadline. A valid-shaped wrong login returns a generic `401`; an unavailable credential service returns `503`, four occupied sessions return `409`, and throttling returns `429` with `Retry-After: 60`.
- `GET /api/v1/session` requires a valid session and returns `authenticated` and the session-bound `csrfToken`. `DELETE /api/v1/session` requires the same session, exact `Origin: http://wavora.local`, and `X-CSRF-Token`; it revokes only that session and clears its cookie. `GET /api/v1/health` requires a valid session and returns only hub availability and `lightingControl` (`serial-and-http`).
- Every route checks `Host` (`wavora.local` or `wavora.local:80`); login and logout require the exact origin, and no CORS access is granted. Session login accepts only canonical unescaped ASCII JSON strings, with at most 128 body bytes; unknown fields, duplicate JSON field names, unexpected body framing and encodings are rejected. The SDK parser remains responsible for headers; its per-header accessor does not enumerate repeated header lines. Wavora rejects visible ambiguous values and never reuses a connection after handling it. Raw-wire behavior on the installed SDK has not been fully verified on hardware.

## Read-only REST API

The following paths are relative to `/api/v1` and accept only `GET`. They require a valid administrator session, use the same Host and framing checks as `/session`, set `Cache-Control: no-store`, and grant no cross-origin access.

- `GET /devices` returns `{configuration, devices:[...]}`. `configuration` is `ok`, `fault`, or `unavailable` until the worker has loaded persisted settings. Each entry has `id`, `name`, `enabled` (`true`/`false`, or `null` while configuration is faulted or unavailable), `capabilities` (`power`, `relativeBrightness`, `relativeTemperature`, `nightMode`, `temperatureCycle`, `temperaturePresetsKelvin`) and `nativeRanges` (`brightness` and `temperature`, each with `min` and `max`). All four lamps remain listed. Stable IDs are `light-01`, `light-02`, `light-03`, and `light-04`. `name` comes from compile-time household configuration; room metadata is not exposed. Native ranges are 0–6 for floor lamps and 0–10 for the strip. Only the strip has nominal Kelvin presets (`software_presets` cycle instead of `native`); those labels are not measured temperature readings.
- `GET /state` returns `bootId` (16 lowercase hex digits, or `null` if unavailable), `lastFinished` (8 lowercase hex digits, or `null` before any completion), `active` (whether any lighting job is executing), `temperaturePreference` (`warm`, `neutral`, `cool`), `configuration` (`ok`, `fault`, or `unavailable` until settings are loaded), and `devices`. `lastFinished` is a snapshot revision scoped to `bootId`, not a job lookup link. Each device has `id`, `enabled` (`true`/`false`, or `null` while configuration is faulted or unavailable), `power`, `mode`, `brightness`, and `temperature`: binary power/mode estimates have `quality` (`estimated` or `unknown`) and `value` (`on`/`off`, `normal`/`night`, or `null`); levels have `quality`, `native`, and `percent` (both numbers when estimated, otherwise both `null`). Zero is an established minimum, not off. Preference is a requested target for future scenes, not an estimate of any lamp. The snapshot is published at job boundaries, not piecemeal during execution. No result or estimate implies lamp acknowledgment.
- `GET /scenes` returns `{scenes:[...]}`. Each entry has a stable `id` (`cozy`, `movie`, `gaming`, `hangout`, `late-night`, or `ambient`), `name`, and `targets` with `deviceId`, `power`, and `brightnessPercent` (`null` for power-off targets). Names and targets come from compile-time household configuration; catalog order and REST keys stay fixed. Sparse scenes list only included devices, in registry order. The six default scenes return all four targets. Omitted devices are absent from the catalog and from activation results. No stored temperature or active-scene claim.
- `GET /jobs` returns `queue` with `pendingCapacity`, `pendingAvailable` (unused slots across both origins), `workerReady`, `idsAvailable`, and `networkAdmission` (feature availability, `true`; not a guarantee of admission). `jobs` contains only HTTP-origin `{id,status}` summaries, in executing, FIFO pending, then oldest-first terminal order (at most nine entries). Serial jobs contribute only to overall queue availability and can never be looked up through HTTP.
- `GET /jobs/{id}` accepts exactly 16 lowercase hex digits, `-`, then eight lowercase hex digits, with nonzero boot and sequence. IDs are strings, never JSON numbers. It returns `{id,status}` for `pending` or `executing` and adds `result` for `completed` or `failed`. A terminal result contains the typed `kind`, a `status`, and device reports with `deviceId`, `status`, and optional execution details (status, successful-send count, refusal reason or radio outcome). `sent` means emitted, never acknowledged. Reads neither consume a result nor renew retention. Invalid syntax (including escaped IDs, suffixes and query strings on detail paths) is `400 invalid_job_id`. Unknown, previous-boot and Serial IDs are `404 job_unavailable`; tracked expired or evicted IDs are `410 job_expired`. Authentication precedes lookup and ID validation.

The listener uses three SDK handler slots: wildcard GET, wildcard `POST /api/v1/*`, and exact `DELETE /api/v1/session`. The application dispatches only approved paths and methods. The URI limit is 128 bytes, the header limit is 1,024 bytes, and the SDK task stack is 6,144 bytes. Read-side REST JSON is streamed in 384-byte chunks; a failed send or invalidated station epoch stops the stream without a success terminator. No worker or credential lock is held during serialization or socket I/O.

## Lighting mutations

The following paths are relative to `/api/v1`. Each requires `POST`, an administrator session cookie, the approved Host, exact `Origin: http://wavora.local`, and the session's `X-CSRF-Token` from `GET /session`. Send `Content-Type: application/json`, a framed body of at most 512 bytes, and `Idempotency-Key` with exactly 32 lowercase hexadecimal digits, not all zero. Clients should generate a fresh random key per deliberate operation. Keys are not credentials; never use a credential or session token as a key.

- `/devices/{id}/actions`: `{"action":"on"}`. Allowed values: `on`, `off`, `brighter`, `dimmer`, `warmer`, `cooler`, `cycle`, `night`, as supported by that device.
- `/devices/{id}/targets`: `{"dimension":"brightness","percent":50}`. Dimension is `brightness` or `temperature`; percent is an integer from 0 to 100.
- `/targets`: `{"dimension":"brightness","percent":50,"deviceIds":["light-03"]}`. Same target schema; selection is one to four distinct stable device IDs.
- `/master/power`: `{"power":"off"}`. Use `on` or `off`; applies to every enabled device. Disabled lamps are reported as `device_disabled` and receive no RF.
- `/devices/{id}/enabled`: `{"enabled":false}` or `{"enabled":true}`. Queues a persistent enable change. Disable is not Off and sends no RF.
- `/scenes/{id}/activate`: `{}`. Runs the fixed scene using the temperature preference at execution.
- `/temperature-preference`: `{"preference":"warm"}`. Use `warm`, `neutral`, or `cool`; an optional `deviceIds` selection uses the same rules as `/targets`. Omission selects all. Power and exclusion rules are enforced by the engine.
- `/devices/{id}/calibrations`: `{"kind":"brightness"}`. Use `full` or `brightness`; calibration does not implicitly power on a device.

IDs, names of fields, and enum values are literal case-sensitive ASCII with no escapes. Unknown or repeated fields, unsupported actions and unsupported target dimensions are rejected. There is no raw RF endpoint. The worker checks state-dependent prerequisites and effective enable flags at execution, so acceptance alone does not mean the operation can run or that lamps changed. Configuration jobs keep the existing FIFO and do not overtake earlier lighting jobs. There is no REST recovery mutation; configuration-fault recovery is USB Serial only. `GET /settings` and `PATCH /settings` are not implemented.

### Admission, ownership and errors

- After authentication, authorization, schema checks and admission, return **`202 Accepted`** with a boot-scoped job ID, `Location` under `/api/v1/jobs/`, and status `pending` (the job may already run by the time the client polls). Job reads return `200` with `pending`, `executing`, `completed` or `failed`. Terminal results preserve existing per-device `sent`, skipped, preflight, interrupted and uncertain distinctions; a failed job is not an HTTP transport failure. Queue full or worker unavailable returns **`503`** (`queue_full` or `worker_unavailable`) with no job ID. Use `400` for malformed/invalid payloads, `401` for no valid session, `403` for denied authorization/CSRF, `409` for conflicting settings or request keys, `413` for oversized bodies, `415` for wrong media type, and `429` for rate limits. Use bounded JSON errors such as `{ "error": { "code": "queue_full" } }`.
- **Result ownership:** Serial drains only Serial-origin results using `LightingWorker::consumeNext()` and `RequestScheduler::consumeOldest()`. HTTP results are published to separate history alongside the state snapshot and release of the in-flight slot. HTTP handlers copy results under a short lock and perform all I/O after release.
- **In-flight tracking and terminal history are separate.** Size HTTP in-flight tracking for the shared scheduler's maximum of **four pending plus one executing**, so tracking adds no independent admission limit. Never evict or expire pending or executing requests. Keep a separate history of **four terminal results**, for **up to 120 seconds from completion**: reclaim expired entries first, then evict the oldest terminal result when a new one needs space. Full history must not block admission, completion, Serial, or the worker. Return `410 job_expired` for a known evicted or expired job if its ID is still recorded in a bounded set of recent removals; otherwise return `404 job_unavailable` for an unknown or no-longer-trackable job. Neither means the job failed or never ran. Preserve authorization and do not reveal nonvisible job IDs. Reboot invalidates the boot epoch; logout and session expiry remove access, not admitted work.
- Submission keys are scoped to this boot, not to an individual session. The matching typed request returns `200 OK`, the original job ID and `Location`, and its current status without scheduling new work. JSON field order, whitespace and selection order do not affect matching. A different typed request with the same retained key returns `409 submission_key_conflict`. Completion carries the key into history; terminal eviction, expiry, or reboot forgets it. The eight-ID recent-removal ring supports lookup only. Explicit reuse after the key is forgotten can schedule new work. Never automatically replay after ambiguous admission, an unavailable result, or uncertain RF. Read current estimates and require a deliberate operator decision; a new request is not proof the old one never ran. Disconnect is not cancellation.
- Missing or malformed keys return `400 invalid_submission_key`; bad JSON or invalid operations return `400 invalid_request`; unavailable boot epoch or exhausted job IDs return `503 request_ids_unavailable`. Missing or incorrect CSRF returns `403 invalid_csrf`; an unapproved Origin returns `403 invalid_origin`. Invalid framing, including visible ambiguity or chunked requests, is rejected; duplicate raw header handling remains subject to the SDK parser. The request body receive uses the existing socket timeout and a two-second elapsed-time check.
- Both transports feed the same typed scheduler and only the lighting worker mutates state or sends RF. REST job reads return job data only; use `/state` for the latest coherent lighting estimates.

## Dashboard delivery

[`DashboardPage.h`](../firmware/wavora/DashboardPage.h) contains the responsive shell and dashboard CSS. [`DashboardScript.h`](../firmware/wavora/DashboardScript.h) separates transport and rendering in a single script, with reusable buttons, switches, scene tiles and light cards. [`HttpServer.cpp`](../firmware/wavora/HttpServer.cpp) selects the dashboard only for an authorized `GET /`, and serves its same-origin `/dashboard.js` using the existing GET dispatcher and security headers. Like `/auth.js`, the script contains no household or session data. Sign-in, autofill and logout use the authentication pages and `/auth.js` handler. The CSP permits the shell's inline CSS and local deferred scripts; it still disallows inline scripts, external styles and cross-origin requests.

The dashboard uses one serialized request loop, a 4.5-second deadline per request, and eight seconds between idle cycles. While tracking an accepted job it reads job detail about 1.2 seconds after the last successful cycle, backing off to the idle interval on errors. Hidden tabs pause idle polling; sign-out pauses dashboard requests. Catalog and scene metadata load initially and after a boot change or reconnect; only `/state` supplies enable flags and estimates. Failed reads clear estimates, `401` clears dashboard data and returns to `/`, and a reachable `/health` does not prove worker readiness.

Dashboard POSTs cover power, scene activation, relative brightness, individual and selected brightness targets, individual temperature targets, global temperature preference, device enable/disable and explicitly confirmed Resync. The client fetches the existing session token for CSRF authorization and sends a fresh nonzero 128-bit submission key generated by browser `getRandomValues`. Same-origin POSTs supply the browser's `Origin`. One mutation stays outstanding through job resolution and authoritative refresh, with only its initiating control showing a spinner. The client never automatically replays an uncertain POST or treats completion as lamp acknowledgment. The anchored **Details** popover discloses only the last successful, still-supported scene selection; it performs no mutation and the selection is not persisted. Room metadata and Night light mutations are outside the dashboard scope.

Master absolute brightness posts `{"dimension":"brightness","percent":N,"deviceIds":[...]}` to `/targets` with the currently eligible IDs. There is no group-relative REST operation. Master +/- therefore freezes the eligible set that can move in that direction, holds one dashboard lock, submits one per-device `brighter` or `dimmer` job at a time, refreshes and revalidates before each later job, and stops on failure, uncertainty, reboot or session loss. Serial `a+`/`a-` are not used and do not share that eligibility filter.

Resync uses `POST /api/v1/devices/{id}/calibrations` with `{"kind":"brightness"}` or `{"kind":"full"}`. Brightness only resets brightness in estimated normal mode; full resets brightness and temperature with the existing calibration planner. Neither powers on devices. Global Resync takes the explicitly confirmed eligible set, submits one job at a time, and rechecks the hub boot ID, configuration, queue and next device's eligibility using fresh state before continuing. Failure, uncertainty or stale state stops further submissions; a successful earlier job is not undone.

## Verification and limitations

See [testing](testing.md) for current production size, host suites, browser checks and hardware verification. Session expiry, raw SDK framing, concurrent load and peak HTTP resource usage require separate measurements; synthetic fixtures do not establish physical RF reliability.
