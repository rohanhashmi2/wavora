# Isolated ESP32 web resource probe

This tool stages a fixed reference firmware revision (`web-probe-baseline`) in a new directory outside the repository. Open only the staged sketch for this experiment. Nothing in `firmware/wavora` is edited, the partition scheme stays at the board default, and mDNS continues to publish only the existing hostname. The probe never submits lighting requests; deliberate tests of real RF still use USB Serial and the original single worker.

## Stage and Verify

From the repository root, with the installed ESP32 Arduino 4.0.0 board package, existing RadioLib, Python 3 and `openssl`:

```sh
work=$(mktemp -d "${TMPDIR:-/tmp}/wavora-web-probe.XXXXXX")
for mode in baseline http https; do
  python3 tools/web-probe/stage_probe.py "$mode" "$work/$mode" || break
done
https_probe="$work/https"
```

1. For each variant, privately create `arduino_secrets.h` in its staged `wavora` folder using the private Wi-Fi configuration. The staging tool never copies or reads the real secrets file. Use the same network settings for the three builds. Keep the staging folder, keys, configured ELF/binaries and logs containing private addresses private.
2. Open `$work/<mode>/wavora/wavora.ino` in Arduino IDE. Select **DOIT ESP32 DEVKIT V1**, ESP32 package **4.0.0**, **Core Debug Level: None**, and keep the existing partition/board options. Run **Sketch → Verify/Compile** for each variant and record program storage and global-variable bytes separately. This does not upload anything. Compute both server variants against the instrumented baseline, rather than against the current production firmware.
3. For an explicitly planned real-radio hardware test, first verify it has no `--rf-stub` or `--synthetic-wifi` options and use an isolated test LAN. No port forwarding. Open Serial at **115200 baud** with LF/CRLF and note the banner `mode=0/1/2` and `RF-stub=0`. Wait for station IPv4 (`net`); the baseline has no web listener. The server binds to the station interface and restarts only after an observed usable address change or reconnect. If startup fails, record the error; a failed teardown latches the probe off rather than starting a second listener. Restore normal production firmware after the experiment.

For comparison links without RadioLib, stage all three with `--synthetic-wifi --rf-stub`. The only transmitter substitution is Ready/Sent in the scratch copies; **never flash those builds**. The matched CLI comparison procedure and reference measurements are documented below.

### Regenerate the HTTPS identity only

The generator creates distinct CA and leaf distinguished names, checks the leaf issuer and verifies the chain before embedding the leaf. Use a fresh directory for each disposable identity. The CA is trusted only for the specific client invocation.

From the repository root, stage only HTTPS in a fresh temporary directory; the existing baseline and HTTP sketches stay intact:

```sh
tls_work=$(mktemp -d "${TMPDIR:-/tmp}/wavora-probe-https.XXXXXX")
https_probe="$tls_work/https"
python3 tools/web-probe/stage_probe.py https "$https_probe"
openssl x509 -in "$https_probe/probe-ca.pem" -noout -subject -issuer -nameopt RFC2253
openssl x509 -in "$https_probe/probe-cert.pem" -noout -subject -issuer -nameopt RFC2253
openssl verify -purpose sslserver -CAfile "$https_probe/probe-ca.pem" "$https_probe/probe-cert.pem"
```

Expect CA subject and issuer `CN=Wavora Disposable Probe CA`, leaf subject `CN=wavora.local`, and leaf issuer `CN=Wavora Disposable Probe CA`. Privately configure Wi-Fi in the new staged sketch and open `$https_probe/wavora/wavora.ino` for Arduino IDE Verify. Use the CA belonging to the exact build under test; do not mix identities or add the probe CA to system trust.

## Verify the synthetic endpoints

The HTTP and HTTPS variants both offer only `GET /probe` (fixed JSON) and `GET /probe/stream` (4,096 bytes, eight 512-byte chunks). Neither exposes device state, settings, logins or control. Request bodies are refused on these routes; the SDK caps URI/header sizes, receive/send timeouts and sockets. TLS uses a unique, seven-day probe CA and leaf certificate with DNS SAN `wavora.local`, kept under the staging directory. Only the leaf and its key enter the staged sketch. The CA is trusted per `curl` invocation, not installed in system trust.

Set `ip` privately to the IPv4 printed by `net`; `--resolve` makes the connection deterministic and keeps `wavora.local` as the TLS name. HTTP uses **8080**, HTTPS **8443**.

```sh
# Set ip to the board's address before running these commands.
curl --fail --max-time 8 --resolve "wavora.local:8080:$ip" http://wavora.local:8080/probe
curl --fail --max-time 8 --resolve "wavora.local:8443:$ip" \
  --cacert "$https_probe/probe-ca.pem" https://wavora.local:8443/probe
curl --fail --max-time 8 --resolve "wavora.local:8443:$ip" \
  --cacert "$https_probe/probe-ca.pem" https://wavora.local:8443/probe/stream | wc -c
```

Expect `{"probe":"synthetic","value":42}` and `4096` bytes from the stream. Never use `curl -k`; a hostname or trust error is a test failure to diagnose. For plain HTTP, substitute `http://`, port `8080`, and omit `--cacert`. Confirm no listener in A and that the probe routes do not execute lighting commands.

## Measure coexistence

1. For A/B/C, record `Probe sample` free heap, boot-minimum heap, largest internal 8-bit free block and latest RF worker stack low-water sample. Align workloads. In B/C record `server-before-start` and `server-after-start` values, including the result code; a `server-stack-unused=0` on startup/stop means not sampled there. Connection callbacks sample the server task stack and timestamp their events.
2. For C, with no other clients, record an idle `Probe sample` immediately before one `curl` call. Pair it with `tls-handshake-complete` (`SESS_CREATE` is after a successful SDK handshake). This is a controlled pre/post free-heap comparison, not instrumentation inside the TLS parser or a per-client measurement under overlap. Record failed handshakes and close events separately, and do not infer peak allocation from the post-handshake sample. The boot-wide minimum includes transient activity; it does not identify which subsystem used it.
3. Make repeated requests in separate `curl` processes with finite timeouts; observe heap after connections close. For overlapping sessions, start two requests together and compare timestamps and open/close order; retry with the stream route if two short replies do not overlap. For slow-client behavior, use one client with `curl --limit-rate 1k --max-time 8` on `/probe/stream` alongside an ordinary request. Client-side pacing is not proof of TCP backpressure on a 4 KiB response; record what happened, including any serialization. Do not equate parallel curl invocations with parallel server handlers. Event output is drained in batches and explicitly reports drops.
4. To exercise a stalled receive instead of a slow reader, hold one test connection open with an incomplete GET header for five seconds. Run the snippet below for B; for C, change `port` to `8443` to verify TLS before sending the same bytes. In another terminal, time a normal `curl --max-time 8` and check Serial responsiveness. Observe whether the server closes the stalled request and accepts another connection. The SDK timeouts are per operation, not a hard deadline for a client that keeps sending bytes.
5. While requests run, use Serial `jobs`, `state 1`, and one deliberate scene on the test lights. Compare send counts, RF/Serial responsiveness and actual lamp behavior across A/B/C. Interrupt and restore test Wi-Fi and confirm stop/cleanup, reconnect, and no extra lighting sends. Run long enough to compare repeated minimum and largest-block samples; stable samples are not proof of no leaks. Instrument GDO0 or on-air timing to check equivalence if available. Use no public ingress or service advertisement.

```sh
port=8080
python3 - "$ip" "$port" "$https_probe/probe-ca.pem" <<'PY'
import socket
import ssl
import sys
import time

ip, port, ca = sys.argv[1:]
with socket.create_connection((ip, int(port)), timeout=5) as raw:
    client = raw
    if port == "8443":
        client = ssl.create_default_context(cafile=ca).wrap_socket(
            raw, server_hostname="wavora.local"
        )
    with client:
        client.sendall(b"GET /probe HTTP/1.1\r\nHost: wavora.local\r\n")
        time.sleep(5)
        print(repr(client.recv(256)))
PY
```

## Matched CLI size comparison (optional)

The following command stages all three variants with identical dummy Wi-Fi and RF stubs and uses the Arduino CLI bundled with Arduino IDE on macOS. Run only when a new comparison is needed. These builds must never be uploaded.

```sh
export TMPDIR=/tmp
repo=$PWD
work=$(mktemp -d /tmp/wavora-web-probe-build.XXXXXX)
cli="/Applications/Arduino IDE.app/Contents/Resources/app/lib/backend/resources/arduino-cli"
for mode in baseline http https; do
  python3 "$repo/tools/web-probe/stage_probe.py" "$mode" "$work/$mode" --synthetic-wifi --rf-stub &&
  "$cli" --config-file "$HOME/.arduinoIDE/arduino-cli.yaml" compile \
    --fqbn esp32:esp32:esp32doit-devkit-v1 --jobs 4 \
    --build-path "$work/$mode/build" "$work/$mode/wavora" || break
done
```

## Reference measurements

These are measurements of the fixed-reference isolated probe with the real RF implementation, not the current authenticated application.

| Variant | Flash (bytes) | Static RAM (bytes) | Connected idle free heap (bytes) |
| --- | ---: | ---: | ---: |
| A: instrumented baseline | 1,032,847 | 53,108 | 162,848 |
| B: HTTP | 1,071,027 | 53,676 | 149,832 |
| C: HTTPS | 1,157,487 | 53,868 | 140,252 |

HTTP added 38,180 flash and 568 static RAM bytes; HTTPS added 124,640 flash and 760 static RAM bytes relative to A. The HTTPS run sampled 86,608 bytes minimum free heap. The corrected certificate generator was validated locally, but not separately retested on the board.

These samples are not peak resource budgets, evidence of leak-free operation or production firmware measurements. Compare matched variants only, not unrelated production heap observations. See [web architecture](../../docs/web-architecture.md) for the actual HTTP security and resource model and [testing](../../docs/testing.md) for production measurements.

## Cleanup

This is an opt-in engineering utility, not a production server or certificate trust workflow. Stop test processes, restore production firmware after a deliberate physical experiment and remove only the temporary directories created for that experiment. Do not copy the disposable identity or private configured build artifacts into the repository.
