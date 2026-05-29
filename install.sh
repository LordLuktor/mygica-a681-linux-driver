#!/bin/bash
# Build and install the MyGica A681 ATSC driver, registered with DKMS so it
# survives kernel upgrades. Run as root (sudo ./install.sh).
set -e

if [ "$(id -u)" -ne 0 ]; then
	echo "Run as root: sudo ./install.sh" >&2
	exit 1
fi

VER=1.0
SRC=/usr/src/a681-${VER}

echo "==> Installing source to ${SRC}"
mkdir -p "$SRC"
cp -t "$SRC" \
	dvb-usb-a681.c dvb-usb.h dvb-pll.h \
	mn88436.c mn88436.h MN_DMD_API.h MXL603_API.h \
	Makefile dkms.conf

echo "==> Registering with DKMS"
dkms add     -m a681 -v "$VER" || true
dkms build   -m a681 -v "$VER"
dkms install -m a681 -v "$VER"

echo "==> Loading modules"
modprobe mn88436 || true
modprobe dvb-usb-a681

echo
echo "Done. Re-plug the tuner (or 'modprobe dvb-usb-a681') and check 'dmesg | tail'."
echo "A DVB frontend should appear at /dev/dvb/adapter0/."
