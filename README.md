# RivalPlay wired PC controller on Linux

**🇬🇧 [English](#english) · 🇮🇹 [Italiano](#italiano)**

Linux drivers that make the **RivalPlay wired PC controller** work completely:
rumble in X-Input mode, and all the buttons in Android mode.

> **Your system calls it something else.** This gamepad never says "RivalPlay".
> Linux shows it as **"Genesis Mangan 300 Wired"** or **"SHANWAN Android Gamepad"**
> (DragonRise), depending on the mode. If you got here by searching for one of
> those names, check the table below.

![RivalPlay wired PC controller, black with red lines](gamepad.jpg)

## English

### Is this your gamepad?

It is sold on Amazon as *"RivalPlay Controller PC, 2 mapping buttons, wired,
adjustable vibration"* (ASIN `B0D1VGDKZ6`). It has red-ringed sticks, five
buttons in a V in the middle (`-`, `+`, `T`, `O` and a round `H`) and four small
blue lights.

Plug it in and run `lsusb`:

| Mode | `lsusb` shows | Without these drivers | With these drivers |
|---|---|---|---|
| X-Input (default) | `331a:502b Genesis Mangan 300 Wired` | not recognized, or no rumble | everything works, **rumble included** |
| Android / legacy | `0079:181c DragonRise Inc. Android Gamepad` | recent kernels: no button works | all buttons, sticks and analog triggers; no rumble |

The ID is what matters, not the name. The real Genesis Mangan 300 may share the
same electronics, but **only the RivalPlay one has been tested**. If you try
another gamepad with these IDs, please open an issue and tell how it went.

### Install

```sh
git clone https://github.com/Morfryn/rivalplay-linux.git
cd rivalplay-linux
sudo bash install.sh
```

The script installs DKMS and the kernel headers, builds the two drivers and
loads them. DKMS rebuilds them at every kernel update. It does not depend on the
desktop environment. To remove everything: `sudo bash install.sh --uninstall`.

| | |
|---|---|
| Tested with the gamepad | Debian 13, kernel 6.12 (RT) |
| Compile-tested only | Debian kernels 6.1, 7.3 and 7.4 |
| Should work, untested | Ubuntu and derivatives, Fedora, Arch, openSUSE |
| Not supported | image-based systems (Silverblue, Bazzite, SteamOS), NixOS |

With Secure Boot you may have to enroll the DKMS key; the script tells you how.

### Switching mode

Hold **H** for about 3 seconds, then release it. Going back from Android to
X-Input takes a few seconds more: the gamepad cannot do it by itself, so the
computer suspends it for a moment and it wakes up in X-Input mode (this needs
systemd). Unplugging the cable always brings back X-Input.

### What was wrong

- **No rumble (X-Input).** The gamepad ignores rumble until it receives the USB
  vendor request `0xC0/0x01`. The "magic message" that `xpad` sends to every
  Xbox 360 pad then locks it again. The patched driver sends the first and
  skips the second.
- **Dead buttons (Android).** The gamepad declares 11-byte reports but sends 10.
  Recent kernels drop short reports, and the kernel log fills with
  `Event data for report 7 was too short (10 vs 9)`. `hid-rivalplay` corrects
  the declaration, and gives the gamepad the same layout as in X-Input mode.
- **No rumble in Android mode.** Fourteen known rumble formats were tried
  (Xbox, PS3, PS4, PS5, Switch and others) and none had any effect.

The `T` and `O` buttons are not handled. In both modes the gamepad appears as
"Generic X-Box pad", so that RetroArch configures it by itself.

### Files

- `driver/xpad.c`: [paroj/xpad](https://github.com/paroj/xpad) at commit
  `574ae4e` plus `patches/xpad-rivalplay.patch` (here with the generic name)
- `driver/hid-rivalplay.c`: new driver for Android mode
- `system/`: the return to X-Input mode when H is held

## Italiano

Driver per far funzionare del tutto su Linux il **joypad RivalPlay cablato per
PC**: vibrazione in modalità X-Input e tutti i tasti in modalità Android.

### È il tuo joypad?

Su Amazon si chiama *"RivalPlay Controller PC con 2 Pulsanti di Mappatura,
Cablato, con Vibrazione Regolabile"* (ASIN `B0D1VGDKZ6`). Ha cinque tasti a V al
centro (`-`, `+`, `T`, `O` e una `H` rotonda) e quattro lucine blu.

**Linux non lo chiama mai "RivalPlay".** Collegalo e scrivi `lsusb`:

| Modalità | `lsusb` mostra | Senza questi driver | Con questi driver |
|---|---|---|---|
| X-Input (di partenza) | `331a:502b Genesis Mangan 300 Wired` | non riconosciuto, o senza vibrazione | funziona tutto, **vibrazione compresa** |
| Android / legacy | `0079:181c DragonRise Inc. Android Gamepad` | kernel recenti: non va nessun tasto | tasti, levette e grilletti analogici; niente vibrazione |

Conta il codice, non il nome. Il vero Genesis Mangan 300 potrebbe avere la stessa
elettronica, ma **è stato provato solo il RivalPlay**. Se ne provi un altro con
questi codici, apri una segnalazione e racconta com'è andata.

### Installazione

```sh
git clone https://github.com/Morfryn/rivalplay-linux.git
cd rivalplay-linux
sudo bash install.sh
```

Lo script installa DKMS e gli header del kernel, compila i due driver e li
attiva. A ogni kernel nuovo si ricompilano da soli, e l'ambiente desktop non
conta. Per togliere tutto: `sudo bash install.sh --disinstalla`.

Provato col joypad su Debian 13 (kernel 6.12 RT). Sui kernel Debian 6.1, 7.3 e
7.4 è stata provata solo la compilazione. Ubuntu, Fedora, Arch e openSUSE
dovrebbero andare, ma non sono provati. Non sono supportati i sistemi a immagine
(Silverblue, Bazzite, SteamOS) e NixOS.

### Cambiare modalità

Tieni premuto **H** per circa 3 secondi, poi lascialo. Da Android a X-Input ci
vuole qualche secondo in più: il joypad da solo non ci riesce, così il computer
lo fa addormentare un momento e lui si risveglia in X-Input (serve systemd).
Staccando il cavo si riparte sempre da X-Input.

## Credits and license

`xpad.c` comes from the Linux kernel and from paroj/xpad; its authors are listed
in the file. The fixes were found and written with
[Claude Code](https://claude.com/claude-code), by measuring what the gamepad
really sends. Everything is GPL-2.0-or-later, see `LICENSE`.

This project is not affiliated with RivalPlay, Genesis or ShanWan. Use it at
your own risk.
