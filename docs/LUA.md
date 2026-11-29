# Lua scripting in OpenBLOX

Status (November 2026): a basic framework is in and runs the scripts of all three test places
in solo play on the N900, Android and PC builds (`OB_SCRIPTS`). The old SDL PC build (`make pc`)
does not include scripting.

- Code: `C_Engine/CoreEngine/Script/script.h` (runtime and bindings),
  `CoreEngine/Game/game.h` (`gameStartScripts`, `gameScriptUpdate`).
- Lua itself: `C_Engine/ThirdParty/lua-5.1.5` (MIT); see the changes listed in its README.

## 1. How the 2007 client did it (research)

From RBXDecomp (`Client/App/script/*.cpp`, `Client/App/lua-5.1.1`):

- **Lua 5.1.1.** OpenBLOX uses 5.1.5, the last 5.1 bug-fix release: the same language, so scripts
  behave the same.
- **One global state** per place (`ScriptContext::openState`) with these libraries opened:
  `luaopen_base` (which includes `coroutine` in 5.1), `string`, `math`, `table`. No `os`, `io`
  (`io` only with a debug setting), `debug` or `package`.
- **Globals** set by the client: `game`, `workspace`, `shared` (an empty table shared by every
  script), `print`, `tick`, `wait`, `delay`, plus `trustedThread`, `dofile`, `loadfile`, `stats`
  and `settings` (with security identities).
- **Each script runs in its own thread** (`startScript`). The thread gets a fresh global table
  whose metatable has `__index = <shared globals>`, so a script's globals don't leak into others.
  `script` is set in that table. The chunk is named `=` + the script's full name (that is what
  error messages show).
- **`wait(t)`** pushes the thread into `YieldingThreads` with the requested delay and yields.
  Every heartbeat adds the step to each waiting thread's elapsed time; when it reaches the delay,
  the thread is resumed with **the elapsed time as the return value**.
  **`delay(t, f)`** makes a new thread holding `f` and queues it the same way.
  A thread that yields any other way (for example `coroutine.yield` at the top level) is queued
  again for the next heartbeat.
- **Instances** are pushed as userdata (`SharedPtrBridge<DescribedBase>`). `__index` resolves a
  name in this order (`LuaInstanceBridge.cpp`, `on_index`):
  1. a reflected **property**,
  2. a reflected **function** (cached as a C closure per descriptor),
  3. a reflected **signal** (event),
  4. a **child with that name** (`findFirstChildByName`), which is how `script.Parent.Door` works,
  5. the same name with the **first letter capitalised** (`parent` → `Parent`), which is why lowercase
     `script.parent` and `:findFirstChild` work in old scripts,
  6. otherwise the error `"<name> is not a valid member of <ClassName>"`.
- **Value types** are bridged classes with their own libraries: `Vector3`, `CFrame`,
  `Color3`, `BrickColor`, plus signals (`RBXScriptSignal`) and connections
  (`RBXScriptConnection` with `disconnect`).
- **Networking:** RakNet 3.0 (`Client/Network/raknet30`) with the client's own replication. Not
  relevant to solo play; see `PLAN-server.md`.

## 2. OpenBLOX's runtime

Follows the design above, simplified where the 2007 details don't matter.

| Part | What it does |
|---|---|
| **State** | `scriptInit()` makes one `lua_State` per place and opens base, string, math and table. `dofile`, `loadfile`, `load` and `loadstring` are removed. |
| **Scripts** | `scriptRunAll()` starts every enabled Script (and LocalScript: solo play has no server) under Workspace, each in its own thread and global table, with `script` set. |
| **Scheduler** | `wait`, `delay`, `spawn` and `Debris:AddItem` put threads in `scripts.waiting` with a wake-up time on the script clock. `scriptStep(dt)` (called once per frame by the game) resumes due threads, within `SCRIPT_TIME_BUDGET` (4 ms); threads over the budget run next frame. The shortest wait is one 2007 heartbeat (1/30 s). `wait` returns the time waited and the script clock. |
| **Instances** | Userdata holding the `Node*`. The same node always gives the same userdata (a weak-valued table), so `==` works. Lookup order as in 2007 (properties, methods, events, children, capitalised retry, error). |
| **Events** | `Touched`, `TouchEnded`, `ChildAdded`, `ChildRemoved`, `Changed`, `PlayerAdded`, `Died` and `Chatted` (not fired yet). `:connect(f)` stores the function; firing runs each handler in a new thread. |
| **Live world** | Script changes to parts (properties, parent, new parts, moves) set `scriptWorldDirty`. The game rebakes collision and render data at most 4 times a second (`gameRebuildStatic`). This is a full rebuild for now; see section 5. |
| **Players** | `gameStartScripts` creates `Players` (if the place has none), a `Player` with `Backpack` and `PlayerGui`, and the character as a `Model` named after the player in Workspace, holding the body parts and a `Humanoid`. The player joins after the scripts start, as in 2007 solo play, so `PlayerAdded` and `ChildAdded` fire. |
| **Character** | `Touched` fires on parts the character starts touching, with the character's `Left Leg` as the argument (so `hit.Parent:FindFirstChild("Humanoid")` finds the humanoid). `Humanoid.Health` at 0 freezes the controls and respawns after 5 s. `Character:MoveTo` teleports. |
| **UI** | Message and Hint objects in Workspace are drawn by the HUD (a banner in the middle / a bar at the top). |
| **Errors** | Compile and run-time errors go to the log as `Script error (<where>): <message>`, with the 2007-style chunk name and line number. |

## 3. What is implemented

**Globals:** `game`/`Game`, `workspace`/`Workspace`, `script`, `shared`, `print`, `tick`, `time`,
`wait`, `delay`, `spawn`, `Instance.new`, `Vector3.new`, `CFrame.new` (`x,y,z`; `pos`; `pos, lookAt`;
12 numbers), `CFrame.Angles`/`fromEulerAnglesXYZ`, `BrickColor.new` (number or name), `BrickColor.random`,
`Color3.new`. Libraries: base, coroutine, string, math, table.

**Vector3:** `x y z X Y Z magnitude unit`, `+ - * / unary-`, `==`, tostring.
**CFrame:** `p x y z lookVector`, `CFrame * CFrame`, `CFrame * Vector3`, `CFrame ± Vector3`.
**BrickColor:** `Number`, `Name` (common colours), `==`. **Color3:** `r g b`.

**Instance (all):** `Name`, `ClassName`/`className`, `Parent`, `Archivable`; `GetChildren`,
`FindFirstChild(name [, recursive])`, `Remove`, `Destroy`, `Clone`, `IsA`, `GetFullName`,
`GetService`/`service`, `MakeJoints`, `BreakJoints`, `IsDescendantOf`, `children`.
Events also have `:wait()`.

**Physics:** adding or removing parts, `Anchored`, moving a loose part, `MakeJoints` and `BreakJoints`
update the joints and assemblies (batched, at most every 0.1-0.2 s). `Velocity` and `RotVelocity`
act on loose assemblies; on anchored parts `Velocity` is a conveyor (limited to 24 studs/s).
`Explosion` (`Position`, `BlastRadius`, `BlastPressure`) breaks joints, throws loose parts and kills
the character in range. Handhelds simulate at most 40 loose assemblies at once.

**Vector3** also has `Dot`, `Cross`, `lerp`. **CFrame** also has `inverse`, `toWorldSpace`,
`toObjectSpace`, `pointToWorldSpace`, `pointToObjectSpace`, `vectorToWorldSpace`,
`vectorToObjectSpace` and `components`.

| Class | Properties | Methods |
|---|---|---|
| Part (and Seat, TrussPart, WedgePart, SpawnLocation) | `Position`, `Size`, `CFrame`, `BrickColor`, `Transparency`, `Anchored`, `CanCollide`, `Locked`; `Velocity`, `RotVelocity`; `Reflectance` reads as zero | |
| Model | | `MoveTo` (teleports the character; other models move by the centre of their parts) |
| Script, LocalScript | `Disabled` | |
| Message, Hint | `Text` | |
| IntValue, NumberValue, StringValue, BoolValue, ObjectValue, ... | `Value` (IntValue rounds) | |
| Humanoid | `Health`, `MaxHealth`, `WalkSpeed` (applied to the character); `TakeDamage` | |
| Player | `Character`, `DataReady` (true), `userId` | `SaveNumber`/`SaveString`/`SaveBoolean`, `LoadNumber`/`LoadString`/`LoadBoolean` (per session), `WaitForDataReady` |
| Players | `LocalPlayer` | `GetPlayers`, `GetPlayerFromCharacter` |
| Debris | | `AddItem(item, seconds)` |
| BadgeService | | `AwardBadge` (logged), `UserHasBadge` (false) |

The loader now also keeps: Script/LocalScript (`Source` at full length, `Disabled`),
Message/Hint (`Text`), the Value classes (`Value`) and Humanoid (`Health`, `MaxHealth`, `WalkSpeed`).

Also: `Sound` objects (`SoundId`, `Volume`, `Looped`, `Play`, `Stop`) with sounds from the
client content (`rbxasset://`), `Player.Chatted`, and the 2007 health regeneration. Online,
Scripts run on the server and what they play and explode reaches every player.

**For later places (2010-2011), as Natural Disasters uses them:**

- `Region3.new`, `Ray.new`, `Workspace:FindPartsInRegion3(region, ignore, most)` and
  `FindPartOnRay(ray, ignore)` (parts count as boxes; both take an instance or a list to leave out).
- `Part:GetMass()`, `Shape`, `FormFactor` (accepted); `Explosion.Hit(part, distance)`.
- Scripts that arrive later (cloned in, or enabled) start, and a script's waiting threads end when
  it leaves the game.
- `Touched` also fires for scripted parts in flight (meteors).
- Objects that aren't parts keep any property a script gives them (`Fire.Size`, `BodyForce.force`).
- Solo, the character's parts follow the player, and moving or pushing the Torso moves it.
- **Screen GUI:** `ScreenGui`, `Frame`, `TextLabel`, `TextButton`, `ImageLabel`, `ImageButton`,
  `TextBox` (no typing yet), `UDim2`, `MouseButton1Click`. `StarterGui` is copied to each player's
  `PlayerGui`; online the server runs the scripts and sends each player their own GUI.
- Seats: walking onto a `Seat` or `VehicleSeat` sits down; jump to get up (vehicles don't drive).

Not yet: pictures and meshes that live on Roblox's site (the part's own shape is drawn),
`Tool` objects, body movers' forces.

- Welds: `Weld`, `Snap` and `Motor` objects hold their parts together (rigidly), from the place
  file or made by scripts (`Part0`, `Part1`, `C0`, `C1`). `Lighting.TimeOfDay`, `Brightness`,
  ambient colours and `SetMinutesAfterMidnight`.
- Characters that aren't players: `Humanoid:MoveTo`, `Humanoid.Jump`, `WalkSpeed`; at no health
  they fall apart. Falling off the world (below -500) kills.
- **Tools:** `StarterPack` (and the 2006 `Hopper`) is copied to the Backpack with every character;
  a toolbar equips `Tool`s (`Equipped(mouse)`, `Activated`, grip, `RightGrip`, `Handle.Touched`)
  and `HopperBin`s (`Selected(mouse)`; BinType 1-4 are the building tools). The mouse gives `Hit`,
  `Target`, `Button1Down`/`Up`; a tap on the world clicks it. LocalScripts in tools run (online
  too, on the server). `RunService.Stepped`, `Humanoid.TargetPoint`, `Vector3Value`,
  `BrickColorValue`, `Enum`, `GuiMain`. Not yet: keys and mouse movement, body movers.
- Leaderboards: players' `leaderstats` values show at the top right, solo and online.

Binary places (`<roblox!`) have to be converted first:
`python3 C_Engine/tools/rbxl_to_xml.py in.rbxl out.rbxlx`.

## 4. Results on the test places

- **2006 boat place:** 2 scripts start, no errors.
- **Autumn:** 53 of 56 scripts start. The rest:
  - 3 are real bugs in the place's own code (`h.Health = h.Health =100` in HealScript; a missing
    `end` in RemoveSnaps and Message Brick), so 2007 Roblox reported the same errors.
  - `Chatted` fires from the in-game chat, so chat commands work.
  - One script expects a part called `Altar` that isn't in Workspace.
- **2011 Natural Disasters:** 10 scripts start, and the round script runs whole rounds:
  - The intermission counts down.
  - A map and a disaster are cloned out of Lighting into Workspace.
  - The player is teleported onto the map.
  - Survival data is saved, and the badge is awarded at the end.
  
  All six disasters (meteors, flood, lightning, fire, tornado, tsunami) and its stats, survivors
  and next-map screens run without script errors, solo and online.

## 5. Next steps (in order)

1. **Per-chunk rebuilds.** Parts scripts change are drawn live and baked back in with a full
   rebuild once they settle. Rebuilding only the affected chunks would help the N900.
2. **Physics from scripts:** `BodyVelocity`, `BodyPosition`, `BodyGyro`, hinges and motors.
3. **Humanoid:**
   - `Jump`, `Sit`, `MoveTo`, `Died` fired;
   - the character's parts in Workspace follow the drawn character, so other parts' scripts see
     where it is.
4. **More events:** `TouchEnded`, `Changed` for more properties, `Chatted` (with chat, server plan),
   `Players.PlayerRemoving`.
5. **GUIs:** typing in a TextBox, pictures, borders, ZIndex.
6. **Tools:** the Backpack and `Tool` objects (the 2006 Hammer, Clone and Move HopperBins work).
7. **Performance on the N900 and ARMv6:**
   - profile `scriptStep`;
   - set the time budget per device;
   - decide between `float` and `double` for `LUA_NUMBER` on FPU-less ARMv6 (measure on the
     Backflip).
8. **Server split** (`PLAN-server.md`): Scripts run on the server and LocalScripts on clients, and
   the change tracking from step 1 feeds replication.

## 6. Debugging

- Script output and errors are in the program's log:
  - N900: stdout;
  - Android: `adb logcat -s OpenBLOX`.
- `print()` lines start with `Script:`.
- `Scripts: N started, E errors, T threads waiting` is logged when a place loads.
