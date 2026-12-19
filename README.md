# FruitScape

<img src="icon.png" width="96" alt="FruitScape icon">

Old School RuneScape on the GTA VI phone. RuneLite keeps running on your PC; FruitScape shows its window on the phone
and sends your pointer, clicks and a few keys back. A [FruitBasket](https://github.com/hadobedo/FruitBasket) app for a
jailbroken PS5.

![Old School RuneScape in FruitScape on the GTA VI phone, above a beach](docs/on-the-phone.jpg)

RuneLite itself cannot run on the console (it needs Java and a desktop), so this is a viewer for the copy on your own
PC. Not made by or connected to Jagex or RuneLite.

## What you need

- A PS5 with FruitBasket 0.3.0 or newer and GTA VI
- A Windows PC on the same home network, with RuneLite and [Python](https://www.python.org/downloads/) 3.9 or newer. Jagex may
  ask you to start RuneLite from its own launcher; that works too

## Setup

1. Install the app on the console: send `install-fruitscape.elf` to the ELF loader, with the game closed.
2. On the PC, download this repository (Code, Download ZIP) and double-click `start-host.cmd` in its `host` folder. The first run installs numpy and
   Pillow. Allow it on private networks if Windows Firewall asks.
3. Start RuneLite and log in on the PC as usual.
4. Open FruitScape on the phone. Your PC shows up by name. Pick it and enter the 6-digit code from the host window.

Pairing is once. After that the phone connects by itself whenever the host is running. If the PC does not show up,
press Square and type the address the host prints (like 192.168.0.20).

## Controls

| Button | Does |
| --- | --- |
| D-pad | Move the pointer (hold to go faster) |
| Cross | Click. Hold it and move to drag |
| Square | Right click |
| L1 / R1 | Zoom out / in (whole window, 75%, 100%, 150%, 200%). The view follows the pointer |
| L2 / R2 | Mouse wheel |
| L3 | Switch the D-pad between the pointer and the camera (arrow keys) |
| R3 | Turn the picture sideways and back (the phone itself stays upright) |
| Triangle | Menu: type a message, Enter, Escape, picture quality, disconnect, forget this PC |
| Circle | Leave |

Everything L3 and R3 do is also in the Triangle menu.

## Filling the phone's screen

The host sends only the game, not the title bar or the empty space around it. How much of the phone it fills depends on the
game's layout (in game: Settings, Display):

- **Fixed:** upright, the scene and chat box are on top and the map and side panel below them (`--no-stack` turns this off).
  R3 shows the game as one wide picture, sideways. RuneLite's Stretched Mode can stay on: the phone gets the game in its own shape.
- **Resizable:** the host gives RuneLite's window the phone's shape, upright or sideways, and puts it back when the phone
  disconnects.

`--whole-window` sends the whole window as before (side panel included); `--keep-size` never changes the window's size.

## Good to know

- One press on the pad is one press on the PC. FruitScape repeats nothing and automates nothing.
- Jagex has rules for third-party clients, including about moving or resizing what you click. FruitScape doesn't change
  RuneLite or the game, but the upright layout does rearrange the picture on the phone. Whether you use it is your call;
  `--no-stack` turns that layout off.
- RuneLite has to be the window in front on the PC. The host brings it forward when the phone connects, and it passes
  input on only while RuneLite is in front and the pointer is inside it.
- Log in on the PC, not through the phone. The link between console and PC is not encrypted, so it is for your own
  home network only, and passwords should not be typed through it.
- The pairing code keeps other devices on your network from connecting. Someone already listening on your network
  while you pair could still work the code out, so pair at home, not on shared Wi-Fi.
- The host answers private network addresses only.
- No sound in this version.
- If the picture stays black with RuneLite's GPU plugin on, the host switches to copying the screen by itself after a
  moment. In that mode the RuneLite window must not be covered by another window.

Host options: `--pair` (take a new console), `--view-only` (picture only, no input), `--max-fps N`, `--name NAME`,
`--window TITLE` (another window than RuneLite).

## Build

`.\build.ps1 release` on Windows (Docker Desktop running) or `make release` on Linux, with FruitBasket v0.3.4 cloned
next to this folder or `FRUITBASKET` set to it. `make test` runs the app against the host's stand-in window on the PC,
no console needed. `tests/fit_check.py` checks the phone layout on Windows, and `tests/win_check.py` tries the real Windows host against a test window (`tests/win_target.py`).

## How it works

The host copies only the game in the RuneLite window, scales the part the phone asks for to the phone's 384 x 640 picture, cuts it
into the phone's twelve textures and sends the ones that changed as JPEG over TCP. The app decodes them, packs them to
BC7 and hands them to the phone. Discovery is a UDP broadcast on port 47823; the connection is TCP on the same port.

## License

GPL-3.0. `vendor/stb/stb_image.h` is public domain (Sean Barrett). The icon is original artwork drawn by
`tools/make_icon.py`.
