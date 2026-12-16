#!/bin/sh
# Post-deploy check, run on the server as root: sudo sh deploy/check.sh
# Exit 0 only when every line says PASS.
DATA=/var/lib/openbot/bridge-openbot
fail=0
ok() { echo "PASS $1"; }
no() { echo "FAIL $1"; fail=1; }

systemctl is-active -q bridge-openbot && ok "service active" || no "service not active"

score=$(systemd-analyze security bridge-openbot 2>/dev/null | sed -n 's/.*Overall exposure level.*: \([0-9.]*\) .*/\1/p')
echo "exposure: ${score:-unknown}"
awk -v s="${score:-99}" 'BEGIN { exit !(s <= 5.0) }' && ok "exposure <= 5.0" || no "exposure > 5.0"

[ ! -e "$DATA/ca.key" ] && ok "no ca.key on server" || no "ca.key present in $DATA"

since=$(systemctl show -p ActiveEnterTimestamp --value bridge-openbot)
for i in $(seq 1 12); do
  journalctl -u bridge-openbot --since "$since" --no-pager | grep -q "connection open" && break
  sleep 5
done
journalctl -u bridge-openbot --since "$since" --no-pager | grep -q "connection open" \
  && ok "Desk connected since start" || no "no Desk connection since the service started"
sleep 2
curl -fsS --max-time 5 http://127.0.0.1:8766/healthz | grep -q '"ok": true' && ok "healthz ok" || no "healthz not ok"
systemctl is-active -q bridge-openbot-health.timer && ok "health timer active" || no "health timer inactive"
exit $fail
