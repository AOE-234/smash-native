# Playing

How to build and install a game: [README](../README.md#how-to-play).

- **Settings:** a screen before the game starts sets frame rate, resolution, docked or handheld mode, language, rumble and more. Tap **Play**; your choices are remembered. What each one does: [Settings](settings.md).
- **Saves and logs** are in the Files app, under the game's name: `save/` and `log.txt` (the previous run is `log.prev.txt`). When something goes wrong, send `log.txt`.
- **Reinstalling:** some sideloading tools give a reinstalled app a new data folder. Copy `save/` and `pso_user.tsv` over from the old one to keep your progress.

## Touch controls

The gear starts at the top centre and opens the in-game menu: **Tap** (in handheld mode, no controls and every touch to the game), **Touch controls** lets you adjust **Size** (`80%`, `100%`, `120%`) and **Opacity** (`25%`–`100%`), **Swap A/B and X/Y**, toggle **Left stick**, **D-pad**, **Right stick** and **L3 / R3** (all on by default; hiding the left stick moves the D-pad into the bottom-left thumb spot at the left stick's size), or **Reset** them, and the settings that take effect at once are there too, such as **Console mode** and **Game rumble** ([In-game menu](settings.md#in-game-menu)). The app remembers your choices.

At the top of the same menu, **Take Screenshot** saves the next presented frame at the game's cropped picture resolution — without the touch controls, menu or FPS counter, and correctly tone-mapped when HDR output is on — directly to your Photos library (first use asks for add-only permission). A connected controller's **Capture** (**Share** on an Xbox or PlayStation controller) button takes one too, including Switch 2 controllers over Bluetooth; a short flash and a "Screenshot saved to Photos" note confirm it. If Photos permission is denied or unavailable, the PNG is saved in `Documents/album/` in the Files app instead (overridable with `DM_ALBUM_DIR`).

The right stick (the camera in most games) is not drawn: swipe on the right third of the screen, starting anywhere off the buttons. In Super Mario Galaxy and Super Mario Galaxy 2, other touches outside the controls move the pointer; in Captain Toad: Treasure Tracker they touch the game's screen (touch blocks, stun enemies), and in Big Brain Academy: Brain vs. Brain too (its menus and activities).

A connected game controller hides the touch controls. The gear follows the [Menu button](settings.md#menu-button) setting.

In portrait (an iPad, an iPhone Duo's inner screen) the picture sits above the controls; so it does on a Duo half folded, the picture on the upper half. An iPad game also runs in a window of any size (Stage Manager).

## Rumble

Game vibration uses the iPhone's haptic engine or a compatible connected controller. Controllers with separate left/right haptic outputs keep those effects separate. The settings screen's **Game rumble** and **Rumble strength** control it independently of **Touch feedback**. Phone rumble approximates the Switch's effects; physical feel and controller compatibility still need device testing.

## Motion (gyro)

A controller that supplies gyro data through Apple's controller support (DualSense, DualShock 4) drives the game's motion controls, on the Mac and the iPhone: aiming and tilt puzzles in games that read the controller's motion, such as Breath of the Wild with its Motion Controls option on. A controller without one (Backbone One, Razer Kishi and other controllers the phone mounts in) uses the iPhone's own gyro, as a Switch in handheld. Motion follows the controller in docked mode, the default.

`DM_PHONE_MOTION=0` in `Documents/env.txt` stops the phone's gyro, `DM_MOTION=0` all motion. If motion misbehaves, pack with `--no-motion` (`MOTION = False` in Spyder) for an app without it; `DM_MOTION=1` in `Documents/env.txt` turns it back on.

Joy-Con 2 and Pro Controller 2 gyro come over Bluetooth LE ([Switch 2 controllers](#switch-2-controllers-mac)). On the Mac, nxnative reads a single Switch Pro Controller's, DualShock 4's (over Bluetooth), or 8BitDo Ultimate 2 Wireless's (over Bluetooth, firmware 1.03+) gyro from its own HID reports when GameController provides no usable motion. It also reads gyro reports from identical Pro Controllers over USB when it assigns each one its own player slot. When multiple controllers of the same model connect over Bluetooth, nxnative falls back to GameController motion because it cannot match each HID stream to its player ([controller routing details](reference/services.md#switch-pro-controller-advertises-motion-but-sends-zeroes)). Pass `DM_MOTION_HID=0` at launch to disable HID motion in both cases.

**Shaking.** Shake the iPhone to shake the controller, in games that read its motion: Super Mario Odyssey's motion moves (such as the cap throw on a shake) need it, and Odyssey only takes them in its default docked mode. A light bump does not count; a sharp flick of the phone does.

**Controllers without a gyro (Mac).** In Smash this has no menu: pass `DM_STICK_MOTION=1` at launch. With the mode on, player 1's right stick turns the virtual controller. A small push turns it slowly, a full push can flip a maze over, and releasing the stick holds the angle. Turn the mode off to use the right stick for the camera again.

## Game language

English by default. Pick another when packing with `--language` (`-l`), by code or by name: `-l ja`, `-l zh-Hans`, `-l French` (`LANGUAGE` in Spyder). It must be one the game has; the script prints the game's languages and stops on one it lacks. To change it without rebuilding, pick another on the settings screen.

## Settings in a file

Lines like `DM_OPMODE=0` (handheld mode: lower resolution, higher frame rate) in `Documents/env.txt` win over the settings screen, which then shows them greyed out ([the full list](settings.md#settings-in-a-file)). `DM_FPS_TARGET=30` keeps Breath of the Wild, Tears of the Kingdom, Octopath Traveler 0 and Octopath Traveler II at their original 30 fps, which saves battery; `DM_PRESENT_INTERVAL=game` does the same for Monster Train 2. `DM_SHOW_FPS=1` shows the frame rate at the top left (`--show-fps` when packing turns it on from the start). `DM_LAUNCHER=0` skips the settings screen.

## Miis and console files

Mii heads and your own Miis come from your console, not from this project. Copy them from your own console into the system folder. On iPhone and iPad it is `Documents/system`. Standalone Smash uses `~/Library/Application Support/Smash/run/platform/system` by default:

- `sysdata/<system data ID>/`: a system data archive's files, for example `sysdata/0100000000000802/` (the Switch's Mii heads), `sysdata/0400000000000802/` or `sysdata/0400000000000849/` (a Switch 2 game's);
- `save/8000000000000030/MiiDatabase.dat`: your console's Miis, listed before the six default ones. The file is only read.

Without them, Miis have no heads, and only the six default Miis are listed ([details](reference/services.md#a-consoles-own-mii-database-and-system-data)). When a game asks you to make a Mii, it gets the default Mii, kept in `system/host/` for every game ([details](reference/services.md#a-mii-made-in-the-editors-place)).

## On the Mac

Smash opens directly in fullscreen, with its controller guide. Its log is `~/Library/Application Support/Smash/last run.log`. The standalone app does not read `env.txt` or open a settings window. For an isolated test, pass `NAME=value` to the project’s `tools/app_run.sh <app> <test-folder>`. Options on this page that mention the upstream settings window or `env.txt` apply to that launcher.

**Match the labels on an Xbox controller.** By default, the game uses Switch button positions, so the Xbox pad's right-hand B presses the game's A. To use the printed Xbox letters in an isolated Smash run, pass `DM_PAD_LETTERS=1` at launch: it changes this game only, for every controller with Xbox letters, including wired USB Xbox pads, raw HID pads and the Steam Controller, while leaving Nintendo controllers unchanged. Alternatively, connect the controller, open **System Settings → Game Controllers**, and select the controller. In its button settings, map **A to B**, **B to A**, **X to Y** and **Y to X**. Leave the other buttons on **Standard**. Changing the controller's default mapping can affect other apps. Use one or the other: together they undo each other. Follow the button symbols in the Home quit prompt. [Apple's controller settings guide](https://support.apple.com/en-us/111099)

A controller macOS pairs but Apple's controller support does not list, such as an 8BitDo in its own mode (Ultimate 2C Wireless over Bluetooth), is read as a raw HID gamepad, with full analog sticks: it becomes a player at its first button press (a device that only declares a gamepad, such as a keyboard receiver, never presses one and so takes no player), and the log says `controller '<name>' (HID) connected: press a button to play`, then `a button pressed: player N`. The press that joins also reaches the game. A pad Apple's support says it will list gets two seconds to appear there first, so it is never read twice (an Xbox, PlayStation or Nintendo controller is always left to Apple's support); if it never appears, it is read as HID after that wait, and the log says so. Raw HID pads usually use 8BitDo's numbering. The HORI Taiko Drum for Switch (USB `0f0d:00f0`), the PDP Wired Fight Pad Pro for Switch (USB `0e6f:0185`) and the PowerA Core (Plus) Wired Controller (USB `20d6:a711`) use the Switch wired HID button map, which the log identifies. Passing `DM_HID_MAP=A=1,B=2,X=4,Y=5` at launch changes them (here: the printed letters instead of the positions), `DM_HID_LOG=1` logs the number of each button pressed, and `DM_HID_PADS=0` turns this off.

A wired Xbox One or Xbox 360 controller from another maker than Microsoft, such as a PDP Wired Controller or Turtle Beach REACT-R, has no macOS driver: macOS sees it on USB, but Apple's controller support never lists it. The game reads it itself: it configures and opens the pad over USB (`Xbox One` pads are powered on so their light comes on), and the pad is a player from its connection; the log says `controller '<name>' (USB, Xbox One|Xbox 360, …): no macOS driver has it: read here`, then `(USB) connected: player N`. Its buttons go by position, as an Xbox controller's do through Apple's support (or by its Xbox letters with [Buttons by letter](settings.md#buttons-by-letter)), and an Xbox One pad's Xbox button is Home. Vibration and player lights work on controllers that provide an output endpoint. Only one app can read such a pad at a time, and a pad macOS's own Xbox driver takes (Microsoft's) is left to it. Pass `DM_GIP_PADS=0` (Xbox One) or `DM_XUSB=0` (Xbox 360) at launch to disable these readers.

**A PlayStation 3 controller** (DualShock 3, `054c:0268`) over USB has no macOS driver: macOS lists it, but its lights keep blinking and it sends nothing. The game puts it in operational mode itself over USB, reads it by button position (circle A, cross B, triangle X, square Y), with L2 / R2 as ZL / ZR, and its lights show its player once it joins (all off until its first press). The log says `DualShock 3 put in operational mode`. Rumble works; Bluetooth and motion are not supported yet. Pass `DM_DS3=0` at launch to disable this reader. ([DualShock 3](reference/services.md#sonys-dualshock-3-sends-nothing-until-it-is-put-in-operational-mode))

**Valve's Steam Controller** (the first one, over USB, its wireless receiver or Bluetooth): with Steam running, Steam reads it itself, so start the game from Steam with Steam Input on for the game (add the app to Steam as a non-Steam game). The game then gets Steam's virtual Xbox pad, `GamePad-1` in the log, and a button press makes it a player. To start the game on its own, quit Steam first: nxnative then reads the controller itself, by button position (right A, bottom B; by its letters with [Buttons by letter](settings.md#buttons-by-letter)), the left pad clicked as the d-pad and the right pad touched as the right stick, and gives it its keyboard and mouse back when the game quits. Started on its own while Steam runs, the log says `Steam is running and reads it itself`. Over Bluetooth the controller is also a keyboard, so macOS lets the game read it only with Input Monitoring: the first start asks for it. Allow the game in System Settings > Privacy & Security > Input Monitoring and start it again; after the app is rebuilt, remove it from that list (−), start it and allow it again. Until then the log says `not read: macOS requires Input Monitoring for this device` and the controller only types keys. By cable or through its wireless receiver it needs no permission. Pass `DM_STEAM_PAD=0` at launch to disable this reader. ([Steam Controller](reference/services.md#valves-steam-controller-is-a-keyboard-and-a-mouse))

Two identical controllers that Apple's controller support lists as one, such as two Pro Controllers over USB, are each a player of their own: after 3 seconds the log says `GameController lists 1 of 2`, and each takes a player, by USB port. Two Switch Pro Controllers also have rumble, player lights and Home to quit. Other models have no rumble or lights; Home works when the controller sends it. Pass `DM_PAD_IDENTICAL=0` at launch to turn this off.

A controller with player lights (a Switch Pro Controller, a DualSense) shows its player number on the Mac and on iOS: players 1 to 4 light their own, and the log says `controller '<name>': player lights N`. Apple's controller support has player indices only for players 1 to 4, so players 5 to 8 and controllers with no player have their player index cleared (checked on the Mac with a Switch Pro Controller; iOS device confirmation still open).

On the Mac, if a single Switch Pro-compatible controller has a thumbstick that stays at zero in Apple's controller support while its raw HID report `0x30` moves, nxnative automatically switches that stick to the passive HID reader after a brief tilt while keeping buttons, vibration, motion and any working stick on GameController ([details](reference/services.md#switch-pro-controller-stick-stays-zero-in-gamecontroller)). Set `DM_PRO_STICKS=0` in `env.txt` to disable this fallback.

If a single Switch Pro-compatible controller (`057e:2009`, USB or Bluetooth) is listed by Apple's controller support while that profile delivers no button or stick input at all (seen on macOS 27.3 with third-party pads), nxnative automatically switches it to report `0x30` on the first gameplay button press (buttons, calibrated sticks, motion, rumble, player lights and Home). The log says `raw report 0x30 button input while GameController was silent; switching to report 0x30` ([details](reference/services.md#a-physical-switch-pro-controllers-gamecontroller-profile-stays-silent)).

With [Press a button to join](settings.md#press-a-button-to-join) on (`DM_PAD_PRESS_TO_JOIN=1` at launch in standalone Smash), a controller becomes a player only when one of its buttons is pressed, as the lowest player free: the players choose their order and how many play, over Bluetooth or USB, identical pads included, and a controller connected while the game runs joins at its first press. The log says `press a button to play`, then `a button pressed: player N`. The press that joins also reaches the game. When a game asks for more players than it sees, a prompt over the game says how many are wanted and joined and waits for the others: a controller that presses a button (or connects, with the setting off) joins, A finishes once enough are in, and B or Escape closes it, as on a Switch.

On the Mac, **Controls › Reassign Players** (⌘⇧P, disabled under `DM_PAD_MERGE=1`) frees every controller's player slot (and any Separate or Per-keyboard slot) during play — even when **Press a button to join** is off — so controllers and separated keyboards join again in the order you press their buttons for the rest of the session.

Hold Home (the logo button on Xbox or PlayStation) for two seconds, then follow the prompt’s **Quit** and **Cancel** button symbols. With the default Xbox layout, **B** quits and **A** cancels. Home or Escape also cancels, and Return quits. Quitting is the same as ⌘Q and loses unsaved progress. If macOS opens Games instead, check its Home-button setting. Pass `DM_HOME_QUIT=0` at launch to disable the hold in a test run.

**The controller guide (Mac)** opens with the game: who plays, how to connect each kind of controller, and its buttons in the game, with a picture of each (`assets/guide`, in the app's `Resources/guide`). It is about controllers only. L and R turn its pages, and a click on a controller on its first page opens that one's; while L and R are held together to join two Joy-Con the page stays; A, B, + or − on any controller closes it. (The arrow keys, Return, Space and Escape do the same, for when no controller works; the guide does not mention them.) The first press of a controller that connects while it is open only says that the controller is there; the next one counts. With `DM_PAD_MAP` set, the controls it shows are called the default ones. VoiceOver reads each page, and its tabs, columns and buttons can be pressed from there. **Window › Controller Guide** (⌘G, or ⌘? in the Help menu) opens it again. Pass `DM_NO_GUIDE=1` at launch to skip the startup guide in a test run.

**The on-screen keyboard** needs only a controller: A types, B and X delete (held, they repeat), the left stick goes from key to key (so do up and down on the d-pad), Y is a space, left and right on the d-pad (or L and R) move the caret through the letters, pressing either stick goes from abc to Abc (the next letter) to ABC and back, + is Done and − cancels. The line at its foot shows these as they are printed on the controller used last. A real keyboard types into it too.

**Full screen (Mac)**: ⌃⌘F, the green button or fn+F, and Escape to leave it. Escape goes first to a box that is open over the game. Control with the arrow keys changes Spaces, and ⌘Tab, ⌘H and ⌘M work as in any app.

To take a screenshot, press **Capture** (also on Switch 2 controllers over Bluetooth) or the controller’s **Share** button or ⌘⇧S (**Window › Take Screenshot**). It saves the next presented frame at the game's cropped picture resolution, before window scaling and properly tone-mapped when HDR output is on, in `~/Pictures/Smash/` by default (**Window › Show Screenshots** opens the folder).

**Window › Keep on Top** keeps the game window above other apps' windows for the current session while still allowing fullscreen ([Keep the game window on top](settings.md#keep-the-game-window-on-top), `DM_WINDOW_TOP=1`).

### Switch 2 controllers (Mac)

Pair Joy-Con 2 and Pro Controller 2 from inside Smash. Bluetooth support is already on. If macOS asks for Bluetooth access, allow it to use these controllers. Smash gives the question up to five seconds before proceeding with fullscreen.

1. **Pair a controller once, in the game.** While the game runs, hold the controller's small Sync button until its player lights sweep. The game pairs it and it plays; the log says `paired with this Mac`. A controller paired this way forgets the console it was paired with: pair it there again to use it with one.
2. **From then on, press any button on it** while Smash is running: it wakes and connects, no Sync needed. A controller woken for a Switch 2 nearby is left alone.

**Third-party Joy-Con 2s.** Some replacements that advertise as Joy-Con 2s take commands only the way the console sends them (a NYXI Hyperion 3). The game notices within about two seconds of the connection and talks to them that way: buttons, sticks, motion, rumble and pairing all work, and the log says `commands go to the vibration + command channel`. Their stick uses typical calibration ([details](reference/services.md#a-third-party-joy-con-2-that-answers-only-on-the-consoles-command-channel)).

**Pairs and singles.** A left and a right Joy-Con 2 that connect play together as one pair. To make one of a pair a player of its own, held sideways, hold its **SL and SR** (the small rail buttons) for three seconds; to pair two single Joy-Cons again, hold **L** on the left one and **R** on the right one together for three seconds. The player lights show the new player numbers. A game that asks for more players than there are controllers splits a pair itself, as on a Switch (Super Mario Bros. Wonder's two-player screen). The game sees Joy-Cons as Joy-Cons: a pair is a dual controller with a sensor in each Joy-Con, a single one a sideways Joy-Con with its own sensor and rail buttons; a game that knows no Joy-Cons reads them as a Pro Controller. The gyro works, and so does rumble: each Joy-Con of a pair plays its side, a Joy-Con alone plays both, and **Game rumble**, **Rumble strength** and **Rumble cutoff** apply. Hold **Home** for two seconds for the quit prompt, as on other controllers. Not yet: the Joy-Con 2's mouse sensor. On a Pro Controller 2, pairing, every button, the sticks and Home are checked, and its rumble is [checked in Echoes of Wisdom](../dm/games/01008CF01BAAC000/README.md#controller-rumble); its gyro scale and axes are borrowed from the Joy-Con 2 and the Pro Controller, not measured on it.

The mouse pointer hides when you press a key or a controller button, or move a stick, while it is over the game picture. Moving the mouse shows it again, as does switching to another window or app.

### Switch 2 controllers (iPhone and iPad)

The same setting, **Switch 2 controllers**, plays Joy-Con 2 and the Pro Controller 2 on iPhone and iPad. iOS does not give an app the device's own Bluetooth address, which a controller needs to wake toward it, so a controller is used without pairing: **hold its Sync button after each start of the game**, until its player lights sweep. A press of a button alone does not connect it. The rest (pairs and singles, rumble, motion) is the Mac's code, and the touch controls hide while a controller is connected.

## Shaders on first sight

Standalone Smash ships with finished shaders and pipelines and does not compile them during play. The following instructions apply to upstream development builds.

In those builds, short stutters the first time a new scene appears are normal: the app compiles graphics for it once and remembers them for the next launch. What it remembered, and what the game's list names, is built before the game starts, behind "Preparing shaders" and a progress bar when that takes more than half a second.
