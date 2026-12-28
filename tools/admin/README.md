# Administrator USB utility

Use Python 3 on macOS with the board directly connected over USB. Close Arduino Serial Monitor, work from the repository root in a trusted, non-logged interactive terminal, and replace `/dev/cu.usbserial-YOUR_PORT` with the port shown in Arduino IDE. Do not use a network serial bridge or pass keys as command-line arguments.

## Create and save credentials

```sh
python3 tools/admin/admin_usb.py /dev/cu.usbserial-YOUR_PORT status
python3 tools/admin/admin_usb.py /dev/cu.usbserial-YOUR_PORT create
```

Run `status` first; use `create` only if Wavora reports `unprovisioned`. When asked `Confirm USB create? Type CONFIRM:`, type `CONFIRM` and press Return. After saving, the client displays the username `admin` and the generated 256-bit access key once. Wavora stores only the verifier and cannot display the key again.

In a password manager (for example, Apple Passwords), create a login for `wavora.local`, enter `admin` as the username, and save the full 64-character access key in the **Password** field. Do not put it in docs, shell commands, or logs. Browser sign-in at `http://wavora.local/` does not encrypt credentials or session traffic; use it only on a trusted LAN.

## Verify or rotate a saved key

```sh
python3 tools/admin/admin_usb.py /dev/cu.usbserial-YOUR_PORT verify
python3 tools/admin/admin_usb.py /dev/cu.usbserial-YOUR_PORT rotate
```

Run only the operation you intend. Enter the current access key at the non-echoing prompt, then type `CONFIRM` and press Return. `verify` checks the key without changing the record. `rotate` replaces the key and displays the new one once; update the **Password** field in your password manager immediately.

## Recover a forgotten or lost key

```sh
python3 tools/admin/admin_usb.py /dev/cu.usbserial-YOUR_PORT recover
```

When asked `Replace the current record without its key over physical USB? Type CONFIRM:`, type `CONFIRM` and press Return. Recovery does not require the old key. Save the new key in the **Password** field of your password manager entry.

Once rotation or recovery saves a replacement, the old key stops working and existing browser sessions are invalidated. An unsupported profile cannot be verified or overwritten with this client. If a response is lost, check `status` first: a replacement may already have been saved. Do not automatically replay the command.
