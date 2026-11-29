# The place editor

A separate app, **LegacyBLOX Editor**, for tablets. The layout is based on openRBX's Studio, made
for touch. It is the game's code built with `OB_EDITOR_APP` (`CoreEngine/Editor`).

```sh
sh C_Engine/Platform/Android/build.sh editor     # build/legacyblox-editor.apk
make -C C_Engine editor-host                     # a PC window, for testing
OB_SIZE=1280x800 OB_INCHES=10.1 C_Engine/Makefiles/build_n900_host/legacyblox-editor
```

It reads the same `/sdcard/legacyblox` folder as the game, including the client content.

## Requirements

| | Minimum | Recommended |
|---|---|---|
| Screen | 7" | 10.1" with a stylus |
| Processor | dual core | quad core |
| Memory | 512 MB (with a warning below 1 GB) | 2 GB |
| Free storage | | 2 GB |

The Samsung Galaxy Note 10.1 (2012) is the reference recommended device; the first Kindle Fire is
near the minimum. Smaller or weaker devices are told so when the app starts.

## Home

- **Left:** a tap on the big box makes a new place (a baseplate and a spawn) after asking its name.
- **Right:** existing places, two to a row, newest first, each with a picture taken when it was
  last saved and when it was edited. The bar down the middle scrolls them.
- The editor's places are in `places/`, where the game lists them too. Opening a place from
  elsewhere edits a copy there, `Name (edit).rbxl`; the original is never written over.

## Layout

- **Top:** one toolbar: Back, Select, Move, Resize, Rotate, Copy, Delete, then Colour, Surface (the
  material applier: studs, inlet, weld, glue) with Insert beside it, and Save and Play on the
  right. No menu bar, no file buttons, no command bar.
- **Middle:** the 3D view. Drag to move over the ground (with the view held level, dragging up and
  down moves up and down), drag two fingers to turn, pinch to zoom, tap to select. In Move mode,
  hold a finger or the stylus on a part until it highlights, then drag it: it rests against
  whatever is under it, on the stud grid.
- **Right:** Explorer above Properties.

## What the first version does

- New places, and editing existing ones.
- Select in the view or the Explorer; rename; change colour, surfaces per face, transparency,
  Anchored, CanCollide and Locked.
- Move, resize (1 stud, 0.4 for thin parts) and rotate (quarter turns) with on-screen buttons.
- Insert bricks, balls, cylinders, wedges and spawns onto whatever is in the middle of the view;
  copy and delete.
- Every object shows in the Explorer, with a coloured square for its sort (parts, models,
  scripts, values, screen GUI). Properties edits scripts (Disabled), values, messages, sounds,
  decals, meshes, humanoids and GUI objects; positions and sizes are typed as
  `x scale, x offset, y scale, y offset`, colours as `red, green, blue`.
- Insert also makes models, scripts, values, messages and GUI objects, inside what is selected
  (GUI objects go to StarterGui). With a GUI object selected the screen GUI is drawn over the view.
- Save, and Play to try the saved place, returning to the editor afterwards.
- Saving keeps every property and script in the file, including those the engine doesn't use.

## Block scripts

Insert a **Script** (it goes inside what is selected) and the block screen opens; **Edit blocks** in
Properties opens it again. Categories and their blocks are on the left, the script on the right.

- Drag a block across, or tap it to add it after the selected block. Drag blocks to reorder them;
  drag one back to the left to delete it. Drag empty space to scroll.
- Tap a white value to change it: a number or text, a colour, an object, or the next choice.
- A script starts with **events**: when the game starts, when a player touches a part, when a
  screen button is clicked, or every few seconds.
- Other blocks cover waiting, repeating, chance and value tests; colour, transparency, copying and
  removing; moving, gliding, turning, anchoring, pushing and breaking; the player's health, speed
  and place; messages, sounds, explosions, values and printing.
- **Code** shows the Lua the blocks become. Scripts written by hand can be read, or replaced with
  blocks.

A block script's `Source` holds the blocks in a comment followed by the Lua made from them
(`CoreEngine/Editor/blocks.h`), so it saves, copies and runs like any other script.

## Next

1. Drag handles for resize and rotate, and along one axis when moving (the buttons stay for precision), with a stylus in mind.
2. Undo and redo.
3. Multiple selection, grouping, and dragging parts in the Explorer.
4. Publishing a place to a server under your account.
5. More blocks, editing the code by hand, variables and moving several blocks at once.
6. An assets download, required on first start, for the editor's icons, meshes and textures.

## Open questions

- Where the assets download comes from (a game server of yours, or a release page), and what is in
  it. Roblox's own assets can't be redistributed.
