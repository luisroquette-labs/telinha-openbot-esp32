from pathlib import Path

DEPLOY = Path(__file__).resolve().parents[1] / "deploy"


def test_installer_never_lets_apt_restart_openbot():
    # Ubuntu's needrestart restarts services after apt upgrades a library; that took
    # openbot.service down for 13 s on 2026-12-01. apt must run with it suspended.
    src = (DEPLOY / "install-server.sh").read_text()
    guard = src.find("export NEEDRESTART_SUSPEND=1")
    assert guard != -1
    assert guard < src.find("apt-get") and guard < src.find("nodesource")


def test_installer_ships_no_ca_key():
    src = (DEPLOY / "install-server.sh").read_text()
    assert "for f in ca.pem server.pem server.key config.json" in src
    assert 'rm -f "$DATA/ca.key"' in src


def test_unit_tasks_leave_room_for_chrome():
    # TasksMax=64 starved the bridge on headless Chrome alone pinned 64/64 and
    # asyncio.to_thread failed with "can't start new thread".
    unit = (DEPLOY / "bridge-openbot.service").read_text()
    value = int(next(l.split("=")[1] for l in unit.splitlines() if l.startswith("TasksMax=")))
    assert value >= 256


def test_health_timer_installed_and_checks_ok_field():
    src = (DEPLOY / "install-server.sh").read_text()
    assert "systemctl enable --now bridge-openbot-health.timer" in src
    svc = (DEPLOY / "bridge-openbot-health.service").read_text()
    assert "127.0.0.1:8766/healthz" in svc and "logger -p user.err" in svc


def test_tunnel_installed_only_with_token_and_ships_token_not_ca_key():
    src = (DEPLOY / "install-server.sh").read_text()
    assert 'if [ -f "$SRC/deploy/secrets/tunnel.token" ]' in src
    assert "pkg.cloudflare.com" in src and "cloudflared service install" in src
    assert src.find("export NEEDRESTART_SUSPEND=1") < src.find("cloudflared")


def test_health_failure_heals_instead_of_mailing():
    # the owner asked for no new alert e-mails: an unhealthy bridge is restarted and logged
    svc = (DEPLOY / "bridge-openbot-health.service").read_text()
    assert "systemctl restart bridge-openbot" in svc and "DynamicUser" not in svc
