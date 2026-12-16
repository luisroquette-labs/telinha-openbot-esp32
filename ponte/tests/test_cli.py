import pytest

from bridge_openbot import __main__ as cli
from bridge_openbot import certs


def test_certs_issues_for_ip_and_writes_overlay(tmp_path, monkeypatch):
    monkeypatch.setattr(cli, "lan_ip", lambda: "192.0.2.8")
    cli.main(["certs", "--dir", str(tmp_path)])
    certs.assert_host_in_san(tmp_path / "server.pem", "192.0.2.8")
    assert (tmp_path / "config.json").exists()
    assert (tmp_path / "ca.pem").exists()


def test_serve_exits_2_on_san_mismatch(tmp_path, monkeypatch, capsys):
    monkeypatch.setattr(cli, "lan_ip", lambda: "192.0.2.8")
    cli.main(["certs", "--dir", str(tmp_path)])
    monkeypatch.setattr(cli, "lan_ip", lambda: "10.9.9.9")
    with pytest.raises(SystemExit) as e:
        cli.main(["serve", "--fake", "--dir", str(tmp_path)])
    assert e.value.code == 2
    assert "cert SAN lacks 10.9.9.9" in capsys.readouterr().err


def test_certs_for_explicit_public_host(tmp_path):
    cli.main(["certs", "--dir", str(tmp_path), "--ip", "198.51.100.20", "--dns", "desk.example.com"])
    certs.assert_host_in_san(tmp_path / "server.pem", "198.51.100.20")


def test_serve_checks_san_against_explicit_host(tmp_path, monkeypatch, capsys):
    cli.main(["certs", "--dir", str(tmp_path), "--ip", "198.51.100.20"])
    monkeypatch.setattr(cli, "lan_ip", lambda: "10.0.0.5")
    with pytest.raises(SystemExit) as e:
        cli.main(["serve", "--fake", "--dir", str(tmp_path), "--host", "198.51.100.21"])
    assert e.value.code == 2 and "198.51.100.21" in capsys.readouterr().err


def test_default_userdata_is_platform_specific(monkeypatch):
    from bridge_openbot import source_openbot as so
    assert so.default_userdata("darwin").as_posix().endswith("Library/Application Support/OpenBot")
    assert so.default_userdata("linux").as_posix() == "/var/lib/openbot/.config/OpenBot"


def test_provision_uses_explicit_host(tmp_path, monkeypatch):
    sent = {}
    import bridge_openbot.provision as prov
    monkeypatch.setattr(prov, "wifi_credentials", lambda: ("Rede", "senha"))
    monkeypatch.setattr(prov, "send", lambda port, lines: sent.setdefault("lines", lines) and [])
    monkeypatch.setattr(cli, "lan_ip", lambda: "192.0.2.19")
    cli.main(["certs", "--dir", str(tmp_path), "--ip", "203.0.113.10"])
    cli.main(["provision", "/dev/null", "--dir", str(tmp_path), "--host", "203.0.113.10"])
    assert ">bridge.host=203.0.113.10" in sent["lines"]


def test_stage_fw_command(tmp_path, capsys):
    import struct
    img = tmp_path / "app.bin"
    img.write_bytes(b"\xe9" + b"\0" * 31 + struct.pack("<II8x32s", 0xABCD5432, 0, b"1.2.3") + b"\0" * 64)
    cli.main(["stage-fw", str(img), "--dir", str(tmp_path)])
    assert "'version': '1.2.3'" in capsys.readouterr().out
