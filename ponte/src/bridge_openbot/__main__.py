import argparse
import asyncio
import logging
import subprocess
import sys
from pathlib import Path

from . import certs

PORT = 8765
HEALTH_PORT = 8766  # loopback only
FW_PORT = 8767  # firmware downloads (TLS, bearer)


def lan_ip() -> str:
    return subprocess.run(["ipconfig", "getifaddr", "en0"], capture_output=True, text=True, check=True).stdout.strip()


def cmd_certs(d: Path, ips: list[str], dns: list[str]) -> None:
    ca, _ = certs.ensure_ca(d)
    ips = ips or [lan_ip()]
    certs.issue_server_cert(d, [*ips, "127.0.0.1"], [*dns, "openbot-bridge.local", "localhost"])
    certs.ensure_config(d)
    print(f"CA: {ca}\nserver cert for {', '.join(ips + dns)} in {d}")


def cmd_serve(d: Path, fake: bool, host: str | None, userdata: Path | None, member: str | None = None,
              fake_items: int | None = None, fake_cycle: float | None = None) -> None:
    from .desk_server import DeskServer
    ip = host or lan_ip()
    try:
        certs.assert_host_in_san(d / "server.pem", ip)
    except (certs.CertMismatch, FileNotFoundError):
        print(f"cert SAN lacks {ip}; run: python -m bridge_openbot certs", file=sys.stderr)
        raise SystemExit(2)
    if fake:
        from .source import FakeSource
        source = FakeSource(fake_items, fake_cycle)
    else:
        from .source import DegradedSource
        from .source_openbot import USERDATA, LocalOpenBotSource, SchemaMismatch
        try:
            source = LocalOpenBotSource(userdata or USERDATA, member=member)
        except SchemaMismatch:
            logging.exception("OpenBot DB schema changed; serving a degraded Desk")
            source = DegradedSource("schema")
    cfg = certs.ensure_config(d)

    async def run() -> None:
        srv = DeskServer(source, "0.0.0.0", PORT, d / "server.pem", d / "server.key", cfg["token"], fw_dir=d,
                         health_port=HEALTH_PORT, fw_port=FW_PORT)
        await srv.start()
        logging.info("desk bridge on wss://%s:%d (%s)", ip, PORT, "fake" if fake else "openbot")
        await asyncio.Event().wait()

    asyncio.run(run())


def cmd_provision(d: Path, port: str, host: str | None = None, tls: str = "local",
                  bridge_port: int | None = None) -> None:
    from .provision import wifi_credentials, provision_lines, send
    ssid, password = wifi_credentials()
    lines = provision_lines(ssid, password, host or lan_ip(), certs.ensure_config(d)["token"], tls,
                            bridge_port or (443 if tls == "public" else PORT))
    for reply in send(port, lines):
        print(reply)


def main(argv: list[str] | None = None) -> None:
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(name)s %(message)s")
    p = argparse.ArgumentParser(prog="bridge_openbot")
    sub = p.add_subparsers(dest="cmd", required=True)
    for name in ("certs", "serve", "provision", "stage-fw"):
        s = sub.add_parser(name)
        s.add_argument("--dir", type=Path, default=certs.DEFAULT_DIR)
        if name == "serve":
            s.add_argument("--fake", action="store_true")
            s.add_argument("--fake-items", type=int, help="with --fake: how many items need the owner")
            s.add_argument("--fake-cycle", type=float, help="with --fake: working agents finish every N s")
            s.add_argument("--host", help="address the Desk uses (cert SAN check); default: this Mac's en0 IP")
            s.add_argument("--userdata", type=Path, help="OpenBot data folder; default per platform")
            s.add_argument("--member", help="OpenBot member id whose unread counts the Desk shows; "
                                            "default: the member who read most recently")
        if name == "certs":
            s.add_argument("--ip", action="append", default=[], help="IP for the cert SAN (repeatable)")
            s.add_argument("--dns", action="append", default=[], help="DNS name for the cert SAN (repeatable)")
        if name == "stage-fw":
            s.add_argument("image", type=Path, help="build/openbot-desk.bin")
        if name == "provision":
            s.add_argument("port")
            s.add_argument("--host", help="bridge address for the Desk; default: this Mac's en0 IP")
            s.add_argument("--tls", choices=["local", "public"], default="local",
                           help="public: the Desk reaches the bridge through a tunnel with a public certificate")
            s.add_argument("--bridge-port", type=int, help="default 8765 (local) or 443 (public)")
    a = p.parse_args(argv)
    if a.cmd == "certs":
        cmd_certs(a.dir, a.ip, a.dns)
    elif a.cmd == "stage-fw":
        from .ota import stage
        print(stage(a.image, a.dir))
    elif a.cmd == "provision":
        cmd_provision(a.dir, a.port, a.host, a.tls, a.bridge_port)
    else:
        cmd_serve(a.dir, a.fake, a.host, a.userdata, a.member, a.fake_items, a.fake_cycle)


if __name__ == "__main__":
    main()
