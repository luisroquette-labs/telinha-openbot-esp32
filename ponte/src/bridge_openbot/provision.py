"""Send Wi-Fi and bridge settings to the Desk over its UART console (">key=value")."""
import getpass
import subprocess
import time

KEYCHAIN_SERVICE = "bridge-openbot-wifi"
LIMITS = {"wifi.ssid": 32, "wifi.pass": 63, "bridge.host": 127, "bridge.token": 255, "bridge.tls": 6,
          "bridge.port": 5}


def provision_lines(ssid: str, password: str, host: str, token: str, tls: str = "local",
                    port: int = 8765) -> list[str]:
    """tls "local": the Desk trusts our CA (direct to the bridge); "public": the CA bundle (tunnel)."""
    if tls not in ("local", "public") or not 1 <= port <= 65535:
        raise ValueError("invalid tls/port")
    values = {"wifi.ssid": ssid, "wifi.pass": password, "bridge.host": host, "bridge.token": token,
              "bridge.tls": tls, "bridge.port": str(port)}
    for key, value in values.items():
        if any(c in value for c in "\r\n") or len(value.encode()) > LIMITS[key]:
            raise ValueError(f"invalid {key}")
    return [f">{k}={v}" for k, v in values.items()] + [">reboot"]


def keychain_wifi() -> tuple[str, str]:
    """SSID is the Keychain item's account, password its secret."""
    info = subprocess.run(["security", "find-generic-password", "-s", KEYCHAIN_SERVICE],
                          capture_output=True, text=True, check=True).stdout
    ssid = next(line.split("=", 1)[1].strip().strip('"') for line in info.splitlines()
                if line.strip().startswith('"acct"'))
    password = subprocess.run(["security", "find-generic-password", "-s", KEYCHAIN_SERVICE, "-w"],
                              capture_output=True, text=True, check=True).stdout.rstrip("\n")
    return ssid, password


def wifi_credentials() -> tuple[str, str]:
    """The Mac Keychain item when it exists; otherwise asked in the terminal and never saved."""
    try:
        return keychain_wifi()
    except (OSError, StopIteration, subprocess.CalledProcessError):
        return input("Nome da rede Wi-Fi (2,4 GHz): ").strip(), getpass.getpass("Senha da rede (não aparece): ")


def send_lines(ser, lines: list[str], boot_wait: float = 3.0, line_timeout: float = 1.0, tries: int = 3) -> list[str]:
    """Write each ">key=value" until the board answers "ok key"; opening the port resets it."""
    time.sleep(boot_wait)
    ser.reset_input_buffer()
    replies = []
    for line in lines:
        key = line[1:].split("=", 1)[0] if "=" in line else None
        for _ in range(tries):
            ser.write((line + "\n").encode())
            if key is None:
                break
            deadline, buf = time.monotonic() + line_timeout, ""
            while time.monotonic() < deadline and f"ok {key}" not in buf and "error" not in buf:
                buf += ser.read(4096).decode(errors="replace")
                time.sleep(0.01)
            got = [r.strip() for r in buf.splitlines() if r.strip().startswith(("ok ", "error"))]
            replies += got
            if any(r.startswith(f"ok {key}") for r in got):
                break
        else:
            raise RuntimeError(f"board did not confirm {key}")
    return replies


def send(port: str, lines: list[str]) -> list[str]:
    import serial
    with serial.Serial(port, 115200, timeout=0.1) as ser:
        return send_lines(ser, lines)
