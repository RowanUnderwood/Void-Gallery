#!/bin/bash
# One-time setup so the Windows PC can deploy Image Tunnel with an SSH key instead of a password.
# Upload this file and imagetunnel_ed25519.pub to your home folder, then run:  bash ~/imagetunnel-key-setup.sh
set -euo pipefail
PUB="$HOME/imagetunnel_ed25519.pub"
[ -f "$PUB" ] || { echo "Upload imagetunnel_ed25519.pub to $HOME first."; exit 1; }

# 1. Key login (only from the LAN). Removes the earlier line-wrapped attempt first; backup kept.
mkdir -p ~/.ssh && chmod 700 ~/.ssh && touch ~/.ssh/authorized_keys
cp ~/.ssh/authorized_keys ~/.ssh/authorized_keys.bak
grep -v -e 'imagetunn' -e 'el-deploy' -e 'AAAAC3NzaC1lZDI1NTE5AAAAIF8hnxjx1pFLQ3R32Dpa2lsER70POGYEt' -e '^from="192\.168' \
    ~/.ssh/authorized_keys.bak > ~/.ssh/authorized_keys || true
echo "from=\"192.168.2.*\" $(tr -d '\r\n' < "$PUB")" >> ~/.ssh/authorized_keys
chmod 600 ~/.ssh/authorized_keys
echo "== authorized_keys entry:"; grep -n 'imagetunnel-deploy' ~/.ssh/authorized_keys

# 2. Deploys without the password: install folder owned by rowan, sudo only for the service.
sudo chown -R rowan:rowan /opt/imagetunnel
TMP=$(mktemp)
echo 'rowan ALL=(root) NOPASSWD: /usr/bin/systemctl stop imagetunnel, /usr/bin/systemctl start imagetunnel, /usr/bin/systemctl restart imagetunnel' > "$TMP"
sudo visudo -cf "$TMP"
sudo install -m 440 -o root -g root "$TMP" /etc/sudoers.d/imagetunnel-deploy
rm -f "$TMP" "$PUB"
echo "== sudo rule installed:"; sudo cat /etc/sudoers.d/imagetunnel-deploy
echo "Done. You can delete ~/imagetunnel-key-setup.sh."
