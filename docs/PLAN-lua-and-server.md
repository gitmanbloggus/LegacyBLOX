# Plan: Lua scripting and an OpenBLOX server

Status: the first plan (November 2026). Since then:
- **Lua:** the basic framework is built; the current state and the next steps are in
  [`LUA.md`](LUA.md).
- **Server:** the in-depth plan with accounts, friends, forum, instances, chat and avatars is
  [`PLAN-server.md`](PLAN-server.md), which replaces Part 2 below.
Targets: N900 (Maemo 5, 600 MHz Cortex-A8, 256 MB), Android 1.6+ (ARMv6 without FPU up to
ARMv7), PC.

## What the places need

Measured on the three test places:

| Place | Scripts | Lua | Most used API |
|---|---|---|---|
| 2006 boat place | 2 | <1 KB | `game.Workspace`, `wait`, `Instance.new`, `Message` |
| Autumn (2007-08) | 56 | 31 KB | `wait`, `script.Parent`, `game.Players`, `:Remove`, `Instance.new`, `Message`/`Hint`, `:connect`, `string.*`, `.Touched`, `Humanoid` |
| Natural Disasters (2011) | 26 | 34 KB | `Vector3.new`, `math.random`, `CFrame.new`, `game.Workspace`, `GetChildren`, `FindFirstChild`, `:connect`, `Instance.new`, `game.Lighting`, `.ChildAdded`, `delay`, `Explosion` |

The 2007 client (RBXDecomp) used **Lua 5.1.1** and **RakNet 3.0** for networking. Natural Disasters
also depends on the server: it moves maps out of `Lighting` into `Workspace` each round, which
only works once scripts run.

## Part 1: Lua

### 1.1 Engine changes first: a live world
Today the world is baked once at load: static geometry in GPU buffers, a static collision grid,
joints computed once. Scripts create, move and delete parts all the time, so first:

- **Instance ids and change tracking.** Every `Node` gets an id and a dirty flag. Changes go
  through setters, not raw field writes.
- **Renderer:** chunk rebuild on change (a chunk is 64 studs; rebuilding one costs about
  1-3 ms on the N900). Parts changed every frame stay in the dynamic list, like physics bodies
  now. Thumbnail and hidden-face logic run per chunk.
- **Collision:** insert/remove in the static grid. **Joints:** recompute for parts that
  move, are added or are removed (`MakeJoints` behaviour).
- **Workspace only:** keep the rule that only Workspace is the world. Moving a model from
  `Lighting` into `Workspace` adds it.

### 1.2 The Lua runtime
- **Lua 5.1** (MIT; the same version as the 2007 client, so scripts behave the same). It is
  plain C89 and builds unchanged for glibc 2.5 (N900), bionic (Android 1.6) and the PC.
- **Numbers:** keep `double` on ARMv7 and the PC. On ARMv6 without an FPU, every Lua number
  operation is software float. Option: build that target with `LUA_NUMBER float` (smaller,
  still soft float) and measure. Integer-only Lua would break scripts (`math.random()`,
  `wait(0.1)`), so no.
- **Sandbox:** no `io`, `os` (except `os.time`), `debug`, `package`; `loadstring` off by
  default.
- **Scheduler:** every script is a coroutine. `wait(t)`, `delay(t, f)` and `spawn(f)` park it in a
  timer queue. Each frame resumes due threads within a time budget (about 2 ms on the N900,
  configurable) so a busy place can't freeze the frame. `wait()` with no argument = next
  frame (about 1/30 s, like 2007).

### 1.3 The object model (bindings)
A small reflection table per class (name, parent class, properties with getter/setter and
type, methods, events), the same idea as RBXDecomp's `reflection/`. It also drives the XML
loader, so a property is described once.

First API set, from the table above:

- **Globals:** `game`, `workspace`, `script`, `wait`, `delay`, `spawn`, `tick`, `time`, `print`,
  `Instance.new`, `Vector3`, `CFrame`, `BrickColor`, `Color3`, `UDim2` (for 2011 GUIs later).
- **Instance:** `Name`, `Parent`, `ClassName`, `GetChildren`, `FindFirstChild`, `Clone`,
  `Remove`/`Destroy`, `IsA`, `ChildAdded`, `ChildRemoved`, `Changed`.
- **Part:** `Position`, `CFrame`, `Size`, `BrickColor`, `Transparency`, `Anchored`, `CanCollide`,
  `Velocity`, `Touched`, `TouchEnded`, `BreakJoints`, `MakeJoints`.
- **Services:** `Workspace`, `Players` (`LocalPlayer`, `PlayerAdded`, `GetPlayers`, `Character`),
  `Lighting` (`TimeOfDay`, `Ambient`...), `Debris:AddItem`.
- **Humanoid:** `Health`, `MaxHealth`, `WalkSpeed`, `Died`, `MoveTo`, `Jump`.
- **Other objects:** `Message` and `Hint` (drawn by the engine UI), `Explosion` (radius push, joint
  break, kill), `BodyVelocity`/`BodyPosition`/`BodyGyro`, `IntValue`/`StringValue`/`BoolValue`/
  `ObjectValue`.

Events need sources in the engine: `Touched` from the character and physics contacts (once
per pair per contact start), `ChildAdded`/`Changed` from the change tracking in 1.1.

### 1.4 Solo play first
Run every script locally, as "Play Solo" did in 2007. That makes single-player places work
without a server and tests the whole runtime. `Script` vs `LocalScript` only matters once
there is a server (Part 2).

### 1.5 Milestones
1. Lua builds on all targets; `print` and `wait` work; scripts load from places.
2. Instance bindings and value types; Autumn's door, message and `Touched` scripts work.
3. Live world (1.1) done; Natural Disasters' round script moves maps in and out.
4. Humanoid, Explosion, Debris and body movers; a full Natural Disasters round in solo.
5. Performance on the N900: script budget, profiling, `LUA_NUMBER` choice for ARMv6.

## Part 2: The server

Two services, one program:

### 2.1 Place directory (HTTP)
Feeds the browser's **Online** tab.

- **API:** small JSON over HTTP:
  - `GET /places`: name, author, size, play count, players online
  - `GET /places/<id>/file`: the `.rbxl`, gzip
  - `GET /places/<id>/thumb`: a 160x90 snapshot (the same format the client already makes)
  - `POST /places` (upload)
- **Clients:** plain HTTP/1.0 with a tiny client in the engine. No TLS on the devices at first;
  the N900's OpenSSL is from 2010 and Android 1.6's is worse. TLS can sit in a reverse proxy for
  the PC and newer devices.
- **Caching:** downloaded places go into the normal places folder.

### 2.2 Game server (multiplayer instances)
- **Same engine, no GL.** The server is the engine built headless (`make server`): it loads
  the place, runs the physics and the server-side scripts, and is the authority on the
  world. The renderer, UI and textures are not built.
- **Own protocol, not RakNet-compatible.** Speaking the 2007 client's RakNet protocol would
  let real 2007 clients join. But that is a reverse-engineering project of its own, and RakNet
  is heavy for an N900 or Android 1.6 phone. A small UDP protocol of our own: a reliable
  ordered channel for instance changes and chat, and an unreliable channel for positions.
  This can be revisited later.
- **Replication**
  - **On join:** the place is streamed from the server's copy, as compressed instances with ids.
  - **Changes:** instance create, destroy and property changes, from the change tracking in
    Lua milestone 3.
  - **Motion:** positions of moving parts at 10-20 Hz, quantised (16-bit positions relative to
    the place's bounds, 8-bit angle components), interpolated by clients about 100 ms behind.
  - **Characters:** each client simulates its own character and sends position, velocity and
    animation state at 10-15 Hz; the server checks speed and position limits. This is how 2007
    Roblox handled characters ("network ownership"), and it keeps movement responsive on slow
    phones.
- **Scripts**
  - `Script` runs on the server.
  - `LocalScript` runs on the client that owns it (in the player's character, backpack or GUI).
  - Server-to-client events come later (2007 had none; values in `ReplicatedStorage` /
    `Lighting` were the usual workaround).
- **Instances**
  - The server runs several place instances at once.
  - Each has a player cap, and closes when empty.
  - The directory reports them, and the Online tab lists "join" options.

### 2.3 Accounts
- **v1:** a name only, picked in the app (the top bar already shows the player). No passwords
  stored on the server.
- **Later:** optional accounts with a password hashed on the server (only over TLS through a
  proxy), and per-place admin.
- **Chat:** text over the reliable channel, with a word filter as an option per server.

### 2.4 Where it runs
- **Primary:** Linux PC or a small VPS: the server is a single C++ binary plus a folder of places.
- **On a phone:** an N900 can host a small instance (2-4 players, simple place) for LAN
  play. Measure before promising more.

### 2.5 Milestones
1. HTTP place directory and the Online tab: browse, download, play solo.
2. Headless server build; one client joins, sees the place and other players' characters
   move.
3. Replication of moving parts and of instance changes; server scripts.
4. LocalScripts, chat, several instances per server.
5. Tuning on the N900 and Android 1.6 over Wi-Fi: bandwidth caps, update rates, interpolation
   delay.

## Order

Lua milestones 1-3 come before the game server, because replication is built on the same change
tracking the live world needs. The place directory (server milestone 1) does not depend on
Lua and can be built at any time.

## Decisions needed

1. **Protocol:** our own (recommended, above) or compatibility with the 2007 client's RakNet
   protocol so real 2007 clients can join.
2. **Server hosting:** your PC or a VPS. Does it need to be reachable from the internet, or
   only the LAN at first?
3. **Accounts:** name-only to start (recommended) or real accounts from the beginning.
4. **ARMv6 Lua numbers:** `double` (exact, slower) or `float` (faster, small rounding
   differences): measure on the Backflip once its GPU driver works.
