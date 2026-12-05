#!/bin/bash
# Mode clavier USB de CYD Vault (gadget HID Linux) : "up" l'active, "down" le retire.
# Appele par cyd-vault (en root) au moment de la saisie USB. EXPERIMENTAL.
# Prerequis : port USB du CM0 en mode peripherique, par exemple dans /boot/firmware/config.txt :
#   dtoverlay=dwc2,dr_mode=peripheral
set -e
G=/sys/kernel/config/usb_gadget/cydvault

case "$1" in
up)
  modprobe libcomposite
  mountpoint -q /sys/kernel/config || mount -t configfs none /sys/kernel/config
  UDC=$(ls /sys/class/udc 2>/dev/null | head -n 1)
  [ -n "$UDC" ] || { echo "aucun controleur USB peripherique (dwc2 ?)" >&2; exit 1; }
  [ -d "$G" ] && exit 0
  mkdir -p "$G"
  cd "$G"
  echo 0x1d6b > idVendor   # Linux Foundation
  echo 0x0104 > idProduct  # Multifunction Composite Gadget
  echo 0x0100 > bcdDevice
  echo 0x0200 > bcdUSB
  mkdir -p strings/0x409
  echo "CYD Vault" > strings/0x409/manufacturer
  echo "Clavier CardputerZero" > strings/0x409/product
  echo "CYDV0001" > strings/0x409/serialnumber
  mkdir -p configs/c.1/strings/0x409
  echo "Clavier" > configs/c.1/strings/0x409/configuration
  echo 100 > configs/c.1/MaxPower
  mkdir -p functions/hid.usb0
  echo 1 > functions/hid.usb0/protocol   # clavier
  echo 1 > functions/hid.usb0/subclass   # boot
  echo 8 > functions/hid.usb0/report_length
  # Descripteur standard d'un clavier "boot" (modificateurs, 6 touches, voyants)
  printf '\x05\x01\x09\x06\xa1\x01\x05\x07\x19\xe0\x29\xe7\x15\x00\x25\x01\x75\x01\x95\x08\x81\x02\x95\x01\x75\x08\x81\x03\x95\x05\x75\x01\x05\x08\x19\x01\x29\x05\x91\x02\x95\x01\x75\x03\x91\x03\x95\x06\x75\x08\x15\x00\x25\x65\x05\x07\x19\x00\x29\x65\x81\x00\xc0' \
    > functions/hid.usb0/report_desc
  ln -s functions/hid.usb0 configs/c.1/
  echo "$UDC" > UDC
  ;;
down)
  [ -d "$G" ] || exit 0
  cd "$G"
  echo "" > UDC 2>/dev/null || true
  rm -f configs/c.1/hid.usb0
  rmdir configs/c.1/strings/0x409 configs/c.1 functions/hid.usb0 strings/0x409
  cd ..
  rmdir cydvault
  ;;
*)
  echo "usage : $0 up|down" >&2
  exit 2
  ;;
esac
