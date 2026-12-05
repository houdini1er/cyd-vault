#!/bin/bash
# Installe CYD Vault sur la CardputerZero (compile d'abord si besoin).
set -e
cd "$(dirname "$0")"
[ -x cyd-vault ] || ./build.sh
sudo install -m 0755 cyd-vault /usr/local/bin/cyd-vault
sudo install -d -m 0755 /usr/local/lib/cyd-vault
sudo install -m 0755 usb-gadget.sh /usr/local/lib/cyd-vault/usb-gadget.sh
sudo install -m 0644 cyd-vault.service /etc/systemd/system/cyd-vault.service
sudo systemctl daemon-reload
echo "Installe. Lancer : sudo cyd-vault"
echo "Au demarrage de la carte : sudo systemctl enable --now cyd-vault"
