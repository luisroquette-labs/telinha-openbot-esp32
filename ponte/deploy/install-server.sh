#!/bin/sh
# Installs the Desk bridge next to a self-hosted OpenBot server (Ubuntu, service user `openbot`).
# Run as root from the unpacked bridge folder:  sudo sh deploy/install-server.sh <public-ip-or-dns>
# Expects deploy/secrets/{ca.pem,server.pem,server.key,config.json} (made on the Mac with
# `python -m bridge_openbot certs --ip <public-ip>`), so the Desk keeps its CA and token.
# The CA private key never leaves the Mac.
set -eu
HOST=${1:?usage: install-server.sh <public-ip-or-dns>}
SRC=$(cd "$(dirname "$0")/.." && pwd)
id openbot >/dev/null 2>&1 || { echo "no 'openbot' user: is this the OpenBot server?" >&2; exit 1; }
# Never let apt's needrestart restart openbot.service (or anything else) behind our back.
export NEEDRESTART_SUSPEND=1 DEBIAN_FRONTEND=noninteractive

command -v curl >/dev/null 2>&1 || apt-get install -y -qq curl
command -v rsync >/dev/null 2>&1 || apt-get install -y -qq rsync
NODE_MAJOR=$(node -v 2>/dev/null | sed 's/^v\([0-9]*\).*/\1/' || echo 0)
if [ "${NODE_MAJOR:-0}" -lt 20 ]; then
  curl -fsSL https://deb.nodesource.com/setup_22.x | bash - >/dev/null
  apt-get install -y -qq nodejs
fi
if ! /usr/local/bin/uv --version 2>/dev/null | grep -q '^uv 0.13.11'; then
  curl -LsSf https://astral.sh/uv/0.13.11/install.sh | env UV_INSTALL_DIR=/usr/local/bin sh
fi

install -d -o openbot -g openbot /opt/bridge-openbot
rsync -a --delete --exclude .venv --exclude chrome --exclude mascot/node_modules --exclude mascot/web/dist \
  "$SRC/src" "$SRC/mascot" "$SRC/pyproject.toml" "$SRC/uv.lock" "$SRC/README.md" /opt/bridge-openbot/
chown -R openbot:openbot /opt/bridge-openbot
sudo -u openbot -H sh -c 'cd /opt/bridge-openbot && /usr/local/bin/uv sync --frozen --no-dev -q && cd mascot && npm ci --silent --ignore-scripts && npm run -s build'

# Chrome for the mascot renderer: Chrome for Testing on x86_64, distro Chromium on arm64.
if [ "$(uname -m)" = x86_64 ]; then
  sudo -u openbot -H sh -c 'cd /opt/bridge-openbot/mascot && npx -y @puppeteer/browsers@2.10.5 install chrome-headless-shell@stable --path /opt/bridge-openbot/chrome >/dev/null'
  CHROME=$(ls -d /opt/bridge-openbot/chrome/chrome-headless-shell/*/chrome-headless-shell-linux64/chrome-headless-shell | sort -V | tail -1)
else
  apt-get install -y -qq chromium-browser || apt-get install -y -qq chromium
  CHROME=$(command -v chromium-browser || command -v chromium)
fi

DATA=/var/lib/openbot/bridge-openbot
install -d -m 0700 -o openbot -g openbot "$DATA"
rm -f "$DATA/ca.key"
for f in ca.pem server.pem server.key config.json; do
  install -m 0600 -o openbot -g openbot "$SRC/deploy/secrets/$f" "$DATA/$f"
done

# Optional Cloudflare Tunnel (desk reachable outside the office): deploy/secrets/tunnel.token
if [ -f "$SRC/deploy/secrets/tunnel.token" ]; then
  if ! command -v cloudflared >/dev/null 2>&1; then
    install -d -m 0755 /usr/share/keyrings
    curl -fsSL https://pkg.cloudflare.com/cloudflare-main.gpg -o /usr/share/keyrings/cloudflare-main.gpg
    echo "deb [signed-by=/usr/share/keyrings/cloudflare-main.gpg] https://pkg.cloudflare.com/cloudflared any main" \
      > /etc/apt/sources.list.d/cloudflared.list
    apt-get update -qq && apt-get install -y -qq cloudflared
  fi
  systemctl is-enabled -q cloudflared 2>/dev/null || cloudflared service install "$(cat "$SRC/deploy/secrets/tunnel.token")"
fi

sed -e "s#@HOST@#$HOST#" -e "s#@CHROME@#$CHROME#" "$SRC/deploy/bridge-openbot.service" > /etc/systemd/system/bridge-openbot.service
install -m 0644 "$SRC/deploy/bridge-openbot-health.service" "$SRC/deploy/bridge-openbot-health.timer" /etc/systemd/system/
systemctl daemon-reload
systemctl enable bridge-openbot >/dev/null
systemctl enable --now bridge-openbot-health.timer >/dev/null
systemctl restart bridge-openbot
sleep 3
systemctl --no-pager --lines=5 status bridge-openbot
