import pytest
from bridge_openbot.provision import provision_lines


def test_lines_cover_all_keys_in_order():
    lines = provision_lines("Casa", "s3nh@=x", "192.0.2.26", "tok")
    assert lines == [
        ">wifi.ssid=Casa",
        ">wifi.pass=s3nh@=x",
        ">bridge.host=192.0.2.26",
        ">bridge.token=tok",
        ">bridge.tls=local",
        ">bridge.port=8765",
        ">reboot",
    ]


def test_rejects_newlines_and_overlong_values():
    import pytest
    with pytest.raises(ValueError):
        provision_lines("Ca\nsa", "p", "h", "t")
    with pytest.raises(ValueError):
        provision_lines("s" * 33, "p", "h", "t")
    with pytest.raises(ValueError):
        provision_lines("s", "p" * 64, "h", "t")


class DroppingSerial:
    """Fake console that loses the first line written after open (board still booting)."""

    def __init__(self):
        self.lines, self.out, self.dropped = [], b"", False

    def write(self, data):
        line = data.decode().strip()
        if not self.dropped:
            self.dropped = True
            return
        self.lines.append(line)
        if "=" in line:
            self.out += f"ok {line[1:].split('=')[0]}\n".encode()

    def read(self, n):
        out, self.out = self.out, b""
        return out

    def reset_input_buffer(self):
        pass


def test_send_retries_lost_line_until_ok():
    from bridge_openbot.provision import send_lines
    fake = DroppingSerial()
    replies = send_lines(fake, provision_lines("Casa", "pw", "h", "t"), boot_wait=0, line_timeout=0.05)
    assert [r for r in replies if r.startswith("ok")] == ["ok wifi.ssid", "ok wifi.pass", "ok bridge.host", "ok bridge.token",
                                                         "ok bridge.tls", "ok bridge.port"]
    assert fake.lines[0] == ">wifi.ssid=Casa" and fake.lines[-1] == ">reboot"


def test_send_raises_when_key_never_confirmed():
    import pytest
    from bridge_openbot.provision import send_lines

    class Deaf(DroppingSerial):
        def write(self, data):
            pass

    with pytest.raises(RuntimeError, match="wifi.ssid"):
        send_lines(Deaf(), provision_lines("Casa", "pw", "h", "t"), boot_wait=0, line_timeout=0.02)


def test_tls_mode_and_port_always_sent():
    local = provision_lines("Casa", "s3nh@=x", "203.0.113.10", "tok")
    assert ">bridge.tls=local" in local and ">bridge.port=8765" in local
    public = provision_lines("Casa", "s3nh@=x", "desk.example.com", "tok", tls="public", port=443)
    assert ">bridge.tls=public" in public and ">bridge.port=443" in public
    with pytest.raises(ValueError):
        provision_lines("Casa", "p", "h", "t", tls="none")


def test_wifi_is_asked_without_a_keychain_item(monkeypatch):
    from bridge_openbot import provision as prov

    def missing():
        raise FileNotFoundError("security")

    monkeypatch.setattr(prov, "keychain_wifi", missing)
    monkeypatch.setattr("builtins.input", lambda _: " Casa ")
    monkeypatch.setattr(prov.getpass, "getpass", lambda _: "senha ficticia")
    assert prov.wifi_credentials() == ("Casa", "senha ficticia")
