#!/usr/bin/env python3
"""Stage an opt-in ESP32 web resource probe outside the repository."""

import argparse
import io
from pathlib import Path
import subprocess
import tarfile


TOOLS = Path(__file__).resolve().parent
ROOT = TOOLS.parents[1]
BASELINE = "web-probe-baseline"
SKETCH = "firmware/wavora"
MODES = {"baseline": 0, "http": 1, "https": 2}
RF_STUB = """#include "RfTransmitter.h"
namespace wavora { namespace rf {
RadioResult begin() { return {RadioOutcome::Ready, 0, 0, true}; }
RadioResult transmit(const Device&, uint32_t) { return {RadioOutcome::Sent, 0, 0, true}; }
} }
"""


def git(*args):
    return subprocess.check_output(["git", "--no-optional-locks", *args], cwd=ROOT)


def baseline_sources():
    paths = git("ls-tree", "--name-only", "-z", f"{BASELINE}:{SKETCH}").decode().split("\0")
    names = [name for name in paths if Path(name).suffix in {".ino", ".h", ".cpp"}
             and name != "arduino_secrets.h"]
    archive = git("archive", BASELINE, "--", *(f"{SKETCH}/{name}" for name in names))
    with tarfile.open(fileobj=io.BytesIO(archive)) as tar:
        return {name: tar.extractfile(f"{SKETCH}/{name}").read() for name in names}


def certificate_name(cert, field):
    line = subprocess.check_output(
        ["openssl", "x509", "-in", str(cert), "-noout", f"-{field}", "-nameopt", "RFC2253"],
        text=True,
    )
    label, separator, value = line.partition("=")
    if label.strip() != field or not separator or not value.strip():
        raise SystemExit(f"Could not inspect {field} of {cert.name}")
    return value.strip()


def generate_identity(directory):
    # LibreSSL can use the configured DN instead of -subj with prompt = no.
    # Give each req invocation its own explicit distinguished name.
    ca_config = directory / "probe-ca.cnf"
    ca_config.write_text("""[req]
prompt = no
distinguished_name = ca_name
[ca_name]
CN = Wavora Disposable Probe CA
[ca]
basicConstraints = critical,CA:TRUE,pathlen:0
keyUsage = critical,keyCertSign,cRLSign
subjectKeyIdentifier = hash
authorityKeyIdentifier = keyid:always
""")
    leaf_config = directory / "probe-leaf.cnf"
    leaf_config.write_text("""[req]
prompt = no
distinguished_name = leaf_name
[leaf_name]
CN = wavora.local
[leaf]
subjectAltName = DNS:wavora.local
basicConstraints = critical,CA:FALSE
keyUsage = critical,digitalSignature,keyEncipherment
extendedKeyUsage = serverAuth
subjectKeyIdentifier = hash
authorityKeyIdentifier = keyid:always
""")
    key, cert = directory / "probe-key.pem", directory / "probe-cert.pem"
    ca_key, ca = directory / "probe-ca-key.pem", directory / "probe-ca.pem"
    request = directory / "probe.csr"
    subprocess.run(["openssl", "req", "-new", "-newkey", "rsa:2048", "-nodes", "-x509",
                    "-sha256", "-days", "7", "-config", str(ca_config), "-extensions", "ca",
                    "-keyout", str(ca_key),
                    "-out", str(ca)], check=True)
    subprocess.run(["openssl", "req", "-new", "-newkey", "rsa:2048", "-nodes",
                    "-sha256", "-config", str(leaf_config), "-keyout", str(key),
                    "-out", str(request)], check=True)
    subprocess.run(["openssl", "x509", "-req", "-in", str(request), "-CA", str(ca),
                    "-CAkey", str(ca_key), "-CAcreateserial", "-sha256", "-days", "7",
                    "-extfile", str(leaf_config), "-extensions", "leaf", "-out", str(cert)], check=True)
    ca_subject = certificate_name(ca, "subject")
    leaf_subject = certificate_name(cert, "subject")
    if (ca_subject != "CN=Wavora Disposable Probe CA" or leaf_subject != "CN=wavora.local"
            or ca_subject == leaf_subject or certificate_name(cert, "issuer") != ca_subject):
        raise SystemExit("Unexpected disposable probe certificate subjects or issuer")
    subprocess.run(["openssl", "verify", "-purpose", "sslserver", "-CAfile", str(ca), str(cert)], check=True)
    ca_key.chmod(0o600)
    key.chmod(0o600)
    return f"""#pragma once
constexpr char kProbeCertificate[] = R"PEM({cert.read_text()})PEM";
constexpr char kProbePrivateKey[] = R"PEM({key.read_text()})PEM";
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=MODES)
    parser.add_argument("output", type=Path, help="new directory outside the repository")
    parser.add_argument("--rf-stub", action="store_true", help="link-only comparison; do not flash")
    parser.add_argument("--synthetic-wifi", action="store_true", help="use dummy strings for link measurement")
    args = parser.parse_args()
    output = args.output.resolve()
    if output == ROOT or ROOT in output.parents:
        parser.error("output must be outside the repository")
    if output.exists():
        parser.error("output must not already exist")
    if args.rf_stub and not args.synthetic_wifi:
        parser.error("RF-stub build requires --synthetic-wifi")

    sources = baseline_sources()
    ino = sources["wavora.ino"].decode()
    hook = "  wifi.poll();\n  serviceWorkerOutput();"
    if ino.count(hook) != 1:
        raise SystemExit("4B.3 probe hook not found exactly once")
    sources["wavora.ino"] = ('#include "WebProbe.h"\n' + ino.replace(
        hook, "  wifi.poll();\n  webProbePoll(wifi, worker);\n  serviceWorkerOutput();")).encode()
    output.mkdir(mode=0o700)
    sketch = output / "wavora"
    sketch.mkdir()
    for name, data in sources.items():
        (sketch / name).write_bytes(data)
    for name in ("WebProbe.cpp", "WebProbe.h"):
        (sketch / name).write_bytes((TOOLS / name).read_bytes())
    (sketch / "ProbeConfig.h").write_text(
        f"#define WAVORA_WEB_PROBE {MODES[args.mode]}\n#define WAVORA_RF_STUB {int(args.rf_stub)}\n")
    if args.mode == "https":
        (sketch / "ProbeIdentity.h").write_text(generate_identity(output))
        (sketch / "ProbeIdentity.h").chmod(0o600)
    if args.synthetic_wifi:
        (sketch / "arduino_secrets.h").write_text(
            '#define SECRET_SSID "synthetic-only"\n#define SECRET_PASS "synthetic-only"\n')
    if args.rf_stub:
        (sketch / "RfTransmitter.cpp").write_text(RF_STUB)
    print(f"Staged {args.mode} ({BASELINE}) at {sketch}")


if __name__ == "__main__":
    main()
