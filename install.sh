#!/bin/bash
# Linux drivers for the RivalPlay wired PC controller (331a:502b / 0079:181c).
#
#   sudo bash install.sh              install or update
#   sudo bash install.sh --uninstall  remove everything
#
# DKMS rebuilds the drivers by itself at every kernel update.
set -euo pipefail
cd "$(dirname "$(readlink -f "$0")")"

NAME=rivalplay
VERSION=1.0
SOURCE=/usr/src/$NAME-$VERSION
HELPER=/usr/local/sbin/rivalplay-xinput
SERVICE=/etc/systemd/system/rivalplay-xinput.service
RULE=/etc/udev/rules.d/72-rivalplay.rules

say() {   # say "english" "italiano"
    case "${LC_ALL:-${LC_MESSAGES:-${LANG:-}}}" in it*) echo "$2" ;; *) echo "$1" ;; esac
}
die() { say "$@" >&2; exit 1; }

[ "$(id -u)" -eq 0 ] || die "Run it with sudo: sudo bash install.sh" "Serve sudo: sudo bash install.sh"
[ ! -e /run/ostree-booted ] || die \
    "Image-based systems (Silverblue, Bazzite...) are not supported: DKMS cannot install there." \
    "I sistemi a immagine (Silverblue, Bazzite...) non sono supportati: DKMS non può installarci nulla."

has_systemd() { [ -d /run/systemd/system ]; }

dkms_versions() {   # dkms_versions <package>: versions known to DKMS
    dkms status -m "$1" 2>/dev/null | sed -nE "s#^$1[/, ]+([^,: ]+).*#\1#p" | sort -u
}

dkms_remove() {     # dkms_remove <package> <version>
    dkms remove -m "$1" -v "$2" --all >/dev/null || true
    rm -rf "/usr/src/${1:?}-${2:?}"
}

reload_system() {
    udevadm control --reload || true
    if has_systemd; then systemctl daemon-reload; fi
}

uninstall() {
    local v
    modprobe -r hid-rivalplay 2>/dev/null || true
    modprobe -r xpad 2>/dev/null || true
    if command -v dkms >/dev/null; then
        for v in $(dkms_versions $NAME); do dkms_remove $NAME "$v"; done
    fi
    rm -f "$HELPER" "$SERVICE" "$RULE"
    reload_system
    modprobe xpad 2>/dev/null || true
    say "Removed. The standard kernel drivers are back in use." \
        "Tolto. Tornano in uso i driver normali del kernel."
}

kernels() {         # installed kernels, by name
    local k
    for k in /lib/modules/*; do
        if [ -d "$k/kernel" ]; then echo "${k##*/}"; fi
    done
}

install_packages() {
    local k p wanted=()
    say "==> Build tools and kernel headers" "==> Strumenti di compilazione e header dei kernel"
    if command -v apt-get >/dev/null; then
        apt-get update || true
        # The metapackages (linux-headers-amd64, -generic...) keep the headers
        # coming with every future kernel; the exact ones serve today's kernels.
        for p in $(dpkg-query -W -f '${Package} ${db:Status-Status}\n' 'linux-image-*' 2>/dev/null |
                   sed -nE 's/^linux-image-([^ ]+) installed$/\1/p'); do
            wanted+=("linux-headers-$p")
        done
        for k in $(kernels); do wanted+=("linux-headers-$k"); done
        local found=(dkms build-essential)
        for p in $(printf '%s\n' "${wanted[@]}" | sort -u); do
            if apt-cache show "$p" >/dev/null 2>&1; then found+=("$p"); fi
        done
        DEBIAN_FRONTEND=noninteractive apt-get install -y "${found[@]}"
    elif command -v dnf >/dev/null; then
        dnf install -y dkms gcc make kernel-devel
        dnf install -y "kernel-devel-$(uname -r)" || true
    elif command -v pacman >/dev/null; then
        for k in $(kernels); do
            if [ -r "/lib/modules/$k/pkgbase" ]; then wanted+=("$(cat "/lib/modules/$k/pkgbase")-headers"); fi
        done
        pacman -S --needed --noconfirm dkms base-devel "${wanted[@]}"
    elif command -v zypper >/dev/null; then
        zypper --non-interactive install dkms gcc make kernel-devel kernel-default-devel
    else
        say "Unknown package manager: install dkms, gcc, make and the kernel headers yourself." \
            "Gestore di pacchetti sconosciuto: installa tu dkms, gcc, make e gli header del kernel."
    fi
    command -v dkms >/dev/null || die "dkms is missing." "Manca dkms."
}

install_drivers() {
    local k v ok=0
    for v in $(dkms_versions xpad); do
        grep -q '0x331a, 0x502b' "/usr/src/xpad-$v/xpad.c" 2>/dev/null || die \
            "Another DKMS xpad ($v) is installed. Remove it first: sudo dkms remove -m xpad -v $v --all" \
            "C'è già un altro xpad DKMS ($v). Prima toglilo: sudo dkms remove -m xpad -v $v --all"
    done

    say "==> Trial build" "==> Compilazione di prova"
    local trial
    trial=$(mktemp -d)
    cp driver/* "$trial/"
    for k in $(kernels); do
        [ -e "/lib/modules/$k/build" ] || continue
        make -C "$trial" KVERSION="$k" clean >/dev/null 2>&1 || true
        if make -C "$trial" KVERSION="$k" >"$trial/log" 2>&1; then
            echo "    $k: ok"; ok=1
        else
            echo "    $k: ERROR"; grep -E 'error|Error' "$trial/log" | head -5
        fi
    done
    rm -rf "$trial"
    # Nothing has been touched yet: a failure here leaves the system as it was.
    [ $ok -eq 1 ] || die "The drivers do not build on this kernel. Nothing was changed." \
                         "I driver non si compilano su questo kernel. Non ho cambiato nulla."

    say "==> Installation" "==> Installazione"
    for v in $(dkms_versions $NAME); do dkms_remove $NAME "$v"; done
    # Earlier versions of these same drivers, installed as two packages
    for v in $(dkms_versions hid-rivalplay); do dkms_remove hid-rivalplay "$v"; done
    for v in $(dkms_versions xpad); do dkms_remove xpad "$v"; done

    install -d "$SOURCE"
    install -m 644 driver/* "$SOURCE/"
    dkms add -m $NAME -v $VERSION
    for k in $(kernels); do
        if [ ! -e "/lib/modules/$k/build" ]; then
            say "    $k: no headers, skipped" "    $k: mancano gli header, saltato"
        elif ! dkms install -m $NAME -v $VERSION -k "$k" --force; then
            say "    $k: NOT installed" "    $k: NON installato"
        fi
    done
}

install_mode_switch() {
    if ! has_systemd; then
        say "No systemd: holding H will not bring the pad back to X-Input. Replug the cable instead." \
            "Senza systemd H non riporta il pad in X-Input: stacca e riattacca il cavo."
        return
    fi
    install -D -m 755 system/rivalplay-xinput "$HELPER"
    install -D -m 644 system/rivalplay-xinput.service "$SERVICE"
    install -D -m 644 system/72-rivalplay.rules "$RULE"
    command -v restorecon >/dev/null && restorecon "$HELPER" "$SERVICE" "$RULE" || true
}

load_drivers() {
    modprobe -r hid-rivalplay 2>/dev/null || true
    modprobe -r xpad 2>/dev/null || true
    if modprobe xpad && modprobe hid-rivalplay; then return; fi
    if command -v mokutil >/dev/null && mokutil --sb-state 2>/dev/null | grep -qi enabled; then
        say "Secure Boot refuses the drivers. Enroll the DKMS key, then reboot and confirm:" \
            "Secure Boot rifiuta i driver. Registra la chiave di DKMS, poi riavvia e conferma:"
        echo "    sudo mokutil --import /var/lib/dkms/mok.pub"
    else
        say "The drivers are installed but did not load: reboot." \
            "I driver sono installati ma non si sono caricati: riavvia."
    fi
}

case "${1:-}" in
    "") ;;
    --uninstall | --disinstalla) uninstall; exit 0 ;;
    *) die "Usage: sudo bash install.sh [--uninstall]" "Uso: sudo bash install.sh [--disinstalla]" ;;
esac

install_packages
install_drivers
install_mode_switch
reload_system
load_drivers
echo
dkms status -m $NAME
sleep 1
if grep -q 'Vendor=331a Product=502b' /proc/bus/input/devices; then
    say "Done: the gamepad is connected and working." "Fatto: il pad è collegato e riconosciuto."
else
    say "Done: plug in the gamepad." "Fatto: collega il pad."
fi
