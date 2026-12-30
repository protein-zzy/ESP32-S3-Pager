#!/bin/sh
set -eu
cd "$(dirname "$0")"
ip=${1:?Usage: sh router.sh LAN_IP [PORT]}
port=${2:-8787}
case "$ip" in
  192.168.*|10.*|172.1[6-9].*|172.2[0-9].*|172.3[01].*) ;;
  *) echo 'Use a private LAN IPv4 address'; exit 1;;
esac
case "$ip$port" in *[!0-9.]*) exit 1;; esac
case "$(uname -m)" in
  x86_64|aarch64|arm64) ;;
  *) echo "Requires x86_64 or arm64"; exit 1;;
esac
docker version >/dev/null
if docker inspect espbb-trial >/dev/null 2>&1; then
 echo 'espbb-trial already exists. No change made.'; exit 1
fi
test -f server.mjs && test -f public/index.html
docker run -d --name espbb-trial --restart=no --read-only --cap-drop ALL \
 --security-opt no-new-privileges:true --memory 128m --pids-limit 64 \
 --log-opt max-size=2m --log-opt max-file=2 \
 -p "$ip:$port:8787" -e BB_HOST=0.0.0.0 -e BB_DATA=/data \
 -v "$PWD/server.mjs:/app/server.mjs:ro" \
 -v "$PWD/public:/app/public:ro" -v espbb_trial_data:/data \
 -w /app node:24-alpine node server.mjs
sleep 3
docker exec espbb-trial node -e "fetch('http://127.0.0.1:8787/').then(r=>{if(!r.ok)process.exit(1);console.log('HTTP',r.status)})"
echo "Open http://$ip:$port ; read key locally with: docker exec espbb-trial cat /data/admin.key"
