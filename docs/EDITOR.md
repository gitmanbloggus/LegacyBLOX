# The place editor

A separate app, **LegacyBLOX Editor**, for tablets. The layout is based on openRBX's Studio, made
for touch. It is the game's code built with `OB_EDITOR_APP` (`CoreEngine/Editor`).

```sh
sh C_Engine/Platform/Android/build.sh editor     # build/legacyblox-editor.apk
make -C C_Engine editor-host                     # a PC window, for testing
OB_SIZE=1280x800 OB_INCHES=10.1 C_Engine/Makefiles/build_n900_host/legacyblox-editor
```

It uses the same `/sdcard/legacyblox` folder as the game, and makes it on its first start. The
client content comes from inside the app if built with `CLIENT_CONTENT`
([README](../README.md#android)), else from `legacyblox/content`.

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
- Move, resize (1 stud, 0.4 for thin parts) and rotate (quarter turns) with on-screen buttons. In
  Resize mode the selected part also has a dot on each face: drag it to stretch that side.
- Insert bricks, balls, cylinders, wedges and spawns onto whatever is in the middle of the view;
  copy and delete.
- Every object shows in the Explorer, with a coloured square for its sort (parts, models,
  scripts, values, screen GUI). Properties edits scripts (Disabled), values, messages, sounds,
  decals, meshes, humanoids and GUI objects; positions and sizes are typed as
  `x scale, x offset, y scale, y offset`, colours as `red, green, blue`.
- Insert also makes models, scripts, values, messages and GUI objects, inside what is selected
  (GUI objects go to StarterGui). With a GUI object selected the screen GUI is drawn over the view.
- Save, and Play to try the saved place, returning to the editor afterwards.
- To put an object inside another, hold it in the Explorer until its name follows your finger, then
  drop it on the other. Drag past the top or bottom edge to scroll.
- **ServerStorage** keeps things out of the world until a script wants them (maps, tools), and
  **StarterPack** holds the tools players are given. Insert > **Tool** makes one with a handle.
- **Lights:** a Spotlight or Lamp goes inside a part and shines from it; Sunlight lights everything
  from one side. Spotlights paint a pool of light on what they point at. At most four light the
  parts at once (the nearest), and there are no shadows.
- Saving keeps every property and script in the file, including those the engine doesn't use.

## Block scripts

Insert a **Script** (it goes inside what is selected) and the block screen opens; **Edit blocks** in
Properties opens it again. The blocks are on the left, in categories that fold and unfold when tapped; the script is on the
right.

- Blocks that give a value (variables, conditions, sums, joined text, a thing's parent...) go
  inside another block's white box: drag one onto the box, or tap the box and pick from the list.
  They nest.
- Drag a block across, or tap it to add it after the selected block. Drag blocks to reorder them;
  drag one back to the left to delete it. Drag empty space to scroll.
- Tap a white value to change it: a number or text, a colour, an object, or the next choice.
- A script starts with **events**: when the game starts, when a player touches a part, when a
  screen button is clicked, every few seconds, when a player joins, or says something (online).
- Other blocks cover waiting, repeating, chance, value and leaderboard tests; leaderboard points,
  falling copies, effects, putting an object back as it was, the time of day; colour, transparency, copying and
  removing; moving, gliding, turning, anchoring, pushing and breaking; the player's health, speed
  and place; messages, sounds, explosions, values and printing.
- **Control:** If, Otherwise if and Otherwise; While, Repeat until and Wait until; leaving a loop
  and stopping.
- **Variables** belong to the script; **shared** ones to every script in the place. Text is
  compared as written, so the codes `0012` and `12` differ; numbers that blocks work out are
  compared as numbers.
- **Conditions, numbers and text:** compare, and, or, not, contains, is there, is alive, a player is
  near; join, arithmetic, random, rounding, length and letters.
- **Objects and data:** a thing's name, class, position, size, value, text, health and number of
  children; its parent, a child by name or number, the nearest player, the newest copy, distances,
  the player's name and points.
- **Precision movement:** move or glide so many studs forward, back, left, right (the way the
  thing faces), up or down; to a position or to another thing; turn round any axis, set the
  rotation or size, face another thing. Models move whole.
- **Copies** stay until a block removes them ("Remove after" does it later), and can be made at a
  position or where another thing is.

- **Clones** work as in Scratch: "Create a clone of" copies an object with its scripts; the copy
  runs "When I start as a clone" (not "When the game starts") and can delete itself. At most 200.
- **EventService:** "Send event" runs every "When event is received" block in the place, in any
  script, with a value; the player who set it off stays "the player" there. Web page blocks fetch
  or send text over http and https, and pick a field out of JSON. A server must allow them, and
  they never reach private addresses.
- **ServerStorage blocks:** put a copy of a stored thing into the world, move things in, empty a
  folder, pick a random thing (a random map), and keep a player's points or other data between
  visits (signed-in players, on a server).
- **Players:** do something for every player, send everyone somewhere, give and take tools, put a
  script in the player, and a message at the top of the screen.

A code door: in a script inside the door, under "When a player says" with an empty box, set `code`
to join `code` and what was said; If `code` = `1234`, glide the door up, wait, and glide it down.
Touch pads work the same way with "When a player touches", one for each digit.

- **Code** shows the Lua the blocks become. Scripts written by hand can be read, or replaced with
  blocks.

- **Characters:** Insert > **Character** makes one (a model with a Humanoid). Put a script inside
  it: its blocks chase the nearest player, walk to an object, wander, jump, change speed or health,
  and react when a player is near. It walks over ground and small steps and hops low walls; it
  doesn't find ways round things. "When a player touches" its torso makes it hurt.
- **Rays and rain:** fire a coloured or invisible ray forward, at the nearest player, up or down;
  the blocks inside run on what it hits ("what was hit", and the player blocks act on whoever was
  hit). Rain drops colours over a part and hurts whoever they land on.

A block script's `Source` holds the blocks in a comment followed by the Lua made from them
(`CoreEngine/Editor/blocks.h`), so it saves, copies and runs like any other script.

## Publishing

**Publish**, at the top right of the view, saves the place and sends it to a server with its
picture, where everyone can play it. Choose the server, sign in with an account on it, name the
place and publish. Publishing the same name again replaces it.

The server decides who may publish ([SERVER.md](SERVER.md#publishing-places)). Admins also get
**Who can publish** on that screen, to allow other accounts.

## Next

1. Drag handles for rotate, and along one axis when moving (the buttons stay for precision), with a stylus in mind.
2. Undo and redo.
3. Multiple selection, grouping, and dragging parts in the Explorer.
4. Editing the code by hand, and moving several blocks at once.
5. An assets download, required on first start, for the editor's icons, meshes and textures.

## Open questions

- Where the assets download comes from (a game server of yours, or a release page), and what is in
  it. Roblox's own assets can't be redistributed.
