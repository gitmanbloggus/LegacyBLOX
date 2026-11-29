/*
    Block scripts: what the blocks are, how a script keeps them, and the Lua
    they become. No drawing here (blockui.h).

    A block script's Source is the blocks in a comment, then the Lua made from
    them, so the game runs it like any other script and the editor can open the
    blocks again:

        --[==[LegacyBLOX blocks 1
        0 <tab> touched <tab> this
        1 <tab> color <tab> this <tab> 21
        ]==]
        local this = script.Parent
        ...

    Each line is a block: how deep it is inside others, its name, its values.
*/

#ifndef _EDITOR_BLOCKS_H_
#define _EDITOR_BLOCKS_H_

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

enum BlockValue { BV_NONE, BV_OBJECT, BV_NUMBER, BV_TEXT, BV_COLOUR, BV_CHOICE };
enum BlockGroup { BG_EVENTS, BG_CONTROL, BG_LOOKS, BG_MOTION, BG_PLAYER, BG_GAME, BG_COUNT };

static const char *const blockGroupNames[BG_COUNT] = {"Events", "Control", "Looks", "Motion", "Player", "Game"};

#define BLOCK_VALUES 5

struct BlockKind {
    const char *id;             // as saved
    int group;
    bool event, holds;          // starts a stack; has blocks inside
    const char *words;          // each {} is a value
    int types[BLOCK_VALUES];
    const char *defaults[BLOCK_VALUES];
    const char *choices;        // for BV_CHOICE, separated by |
};

static const BlockKind blockKinds[] = {
    {"start", BG_EVENTS, true, true, "When the game starts", {}, {}, nullptr},
    {"touched", BG_EVENTS, true, true, "When a player touches {}", {BV_OBJECT}, {"this"}, nullptr},
    {"clicked", BG_EVENTS, true, true, "When button {} is clicked", {BV_OBJECT}, {"this"}, nullptr},
    {"every", BG_EVENTS, true, true, "Every {} seconds", {BV_NUMBER}, {"5"}, nullptr},

    {"wait", BG_CONTROL, false, false, "Wait {} seconds", {BV_NUMBER}, {"1"}, nullptr},
    {"repeat", BG_CONTROL, false, true, "Repeat {} times", {BV_NUMBER}, {"10"}, nullptr},
    {"forever", BG_CONTROL, false, true, "Repeat forever", {}, {}, nullptr},
    {"chance", BG_CONTROL, false, true, "With a {} % chance", {BV_NUMBER}, {"50"}, nullptr},
    {"ifvalue", BG_CONTROL, false, true, "If value {} is {} {}", {BV_OBJECT, BV_CHOICE, BV_TEXT}, {"this", "equal to", "1"},
     "equal to|not|more than|less than"},

    {"color", BG_LOOKS, false, false, "Colour {} {}", {BV_OBJECT, BV_COLOUR}, {"this", "21"}, nullptr},
    {"see", BG_LOOKS, false, false, "Make {} {} % see-through", {BV_OBJECT, BV_NUMBER}, {"this", "50"}, nullptr},
    {"solid", BG_LOOKS, false, false, "Make {} {}", {BV_OBJECT, BV_CHOICE}, {"this", "passable"}, "passable|solid"},
    {"copy", BG_LOOKS, false, false, "Make a copy of {}", {BV_OBJECT}, {"this"}, nullptr},
    {"remove", BG_LOOKS, false, false, "Remove {}", {BV_OBJECT}, {"this"}, nullptr},

    {"move", BG_MOTION, false, false, "Move {} by x {} y {} z {}", {BV_OBJECT, BV_NUMBER, BV_NUMBER, BV_NUMBER},
     {"this", "0", "4", "0"}, nullptr},
    {"glide", BG_MOTION, false, false, "Glide {} x {} y {} z {} in {} s",
     {BV_OBJECT, BV_NUMBER, BV_NUMBER, BV_NUMBER, BV_NUMBER}, {"this", "0", "8", "0", "2"}, nullptr},
    {"turn", BG_MOTION, false, false, "Turn {} by {} degrees", {BV_OBJECT, BV_NUMBER}, {"this", "90"}, nullptr},
    {"anchor", BG_MOTION, false, false, "{} {}", {BV_CHOICE, BV_OBJECT}, {"Unanchor", "this"}, "Unanchor|Anchor"},
    {"push", BG_MOTION, false, false, "Push {} at x {} y {} z {}", {BV_OBJECT, BV_NUMBER, BV_NUMBER, BV_NUMBER},
     {"this", "0", "50", "0"}, nullptr},
    {"break", BG_MOTION, false, false, "Break {} apart", {BV_OBJECT}, {"this"}, nullptr},

    {"hurt", BG_PLAYER, false, false, "Take {} health from the player", {BV_NUMBER}, {"100"}, nullptr},
    {"heal", BG_PLAYER, false, false, "Give the player {} health", {BV_NUMBER}, {"25"}, nullptr},
    {"speed", BG_PLAYER, false, false, "Set the player's speed to {}", {BV_NUMBER}, {"32"}, nullptr},
    {"teleport", BG_PLAYER, false, false, "Send the player to {}", {BV_OBJECT}, {"this"}, nullptr},

    {"message", BG_GAME, false, false, "Show message {} for {} s", {BV_TEXT, BV_NUMBER}, {"Hello!", "3"}, nullptr},
    {"sound", BG_GAME, false, false, "Play sound {}", {BV_CHOICE}, {"victory"},
     "victory|electronicpingshort|button|snap|splat|swordslash|swoosh|uuhhh"},
    {"explode", BG_GAME, false, false, "Explosion at {} size {}", {BV_OBJECT, BV_NUMBER}, {"this", "8"}, nullptr},
    {"setvalue", BG_GAME, false, false, "Set value {} to {}", {BV_OBJECT, BV_TEXT}, {"this", "0"}, nullptr},
    {"addvalue", BG_GAME, false, false, "Add {} to value {}", {BV_NUMBER, BV_OBJECT}, {"1", "this"}, nullptr},
    {"print", BG_GAME, false, false, "Print {}", {BV_TEXT}, {"Hello"}, nullptr},
};
#define BLOCK_KINDS ((int)(sizeof(blockKinds) / sizeof(blockKinds[0])))

struct Block {
    int kind = 0, id = 0;       // id: tells blocks apart while editing
    std::string values[BLOCK_VALUES];
    std::vector<Block> body;
};

static int blockNextId = 1;

static int blockValueCount(int kind) {
    int n = 0;
    while (n < BLOCK_VALUES && blockKinds[kind].types[n] != BV_NONE) n++;
    return n;
}

static Block blockMake(int kind) {
    Block b;
    b.kind = kind;
    b.id = blockNextId++;
    for (int i = 0; i < blockValueCount(kind); i++) b.values[i] = blockKinds[kind].defaults[i];
    return b;
}

// A copy with ids of its own
static Block blockCopy(const Block &from) {
    Block b = from;
    b.id = blockNextId++;
    for (size_t i = 0; i < b.body.size(); i++) b.body[i] = blockCopy(b.body[i]);
    return b;
}

static int blockKindNamed(const std::string &id) {
    for (int i = 0; i < BLOCK_KINDS; i++) if (id == blockKinds[i].id) return i;
    return -1;
}

// ---- saving ----------------------------------------------------------------------

static const char *const blockOpening = "--[==[LegacyBLOX blocks 1\n";

// Tabs, newlines and ']' (which could end the comment) are written as \t \n \b
static std::string blockEscape(const std::string &s) {
    std::string r;
    for (size_t i = 0; i < s.size(); i++) {
        char c = s[i];
        if (c == '\\') r += "\\\\";
        else if (c == '\t') r += "\\t";
        else if (c == '\n') r += "\\n";
        else if (c == ']') r += "\\b";
        else if ((unsigned char)c >= 32) r += c;
    }
    return r;
}
static std::string blockUnescape(const std::string &s) {
    std::string r;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] != '\\' || i + 1 >= s.size()) { r += s[i]; continue; }
        char c = s[++i];
        r += c == 't' ? '\t' : c == 'n' ? '\n' : c == 'b' ? ']' : c;
    }
    return r;
}

static void blockWrite(const std::vector<Block> &list, int depth, std::string &out) {
    for (size_t i = 0; i < list.size(); i++) {
        const Block &b = list[i];
        char start[24];
        snprintf(start, sizeof(start), "%d\t", depth);
        out += start;
        out += blockKinds[b.kind].id;
        for (int v = 0; v < blockValueCount(b.kind); v++) out += "\t" + blockEscape(b.values[v]);
        out += "\n";
        blockWrite(b.body, depth + 1, out);
    }
}

static bool blockIsBlocks(const std::string &source) { return source.compare(0, strlen(blockOpening), blockOpening) == 0; }

// False if the source isn't a block script, or holds blocks this editor doesn't know.
static bool blockRead(const std::string &source, std::vector<Block> &out) {
    out.clear();
    if (!blockIsBlocks(source)) return false;
    size_t at = strlen(blockOpening);
    std::vector<std::vector<Block>*> stack(1, &out);
    for (;;) {
        size_t end = source.find('\n', at);
        if (end == std::string::npos) return false;
        std::string line = source.substr(at, end - at);
        at = end + 1;
        if (line == "]==]") return true;
        std::vector<std::string> f;
        for (size_t a = 0;;) {
            size_t tab = line.find('\t', a);
            f.push_back(line.substr(a, tab == std::string::npos ? std::string::npos : tab - a));
            if (tab == std::string::npos) break;
            a = tab + 1;
        }
        if (f.size() < 2) return false;
        int depth = atoi(f[0].c_str()), kind = blockKindNamed(f[1]);
        if (kind < 0 || depth < 0 || depth >= (int)stack.size() || depth > 30) return false;
        stack.resize(depth + 1);
        Block b = blockMake(kind);
        for (int v = 0; v < blockValueCount(kind) && v + 2 < (int)f.size(); v++) b.values[v] = blockUnescape(f[v + 2]);
        stack[depth]->push_back(b);
        if (blockKinds[kind].holds) stack.push_back(&stack[depth]->back().body);
    }
}

// ---- the Lua ----------------------------------------------------------------------

// A Lua string literal holding exactly these characters
static std::string blockQuote(const std::string &s) {
    std::string r = "\"";
    for (size_t i = 0; i < s.size(); i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '"' || c == '\\') { r += '\\'; r += (char)c; }
        else if (c == '\n') r += "\\n";
        else if (c < 32) { char e[8]; snprintf(e, sizeof(e), "\\%03d", c); r += e; }
        else r += (char)c;
    }
    return r + "\"";
}

static std::string blockNumber(const std::string &s) {
    char *end = nullptr;
    double v = strtod(s.c_str(), &end);
    if (s.empty() || *end || !(v > -1e9 && v < 1e9)) v = 0;
    char text[32];
    snprintf(text, sizeof(text), "%.10g", v);
    return text;
}

// "this", or the names from the top of the game down, separated by '/'
static std::string blockObject(const std::string &path) {
    if (path == "this") return "this";
    std::string r = "find(";
    for (size_t a = 0;;) {
        size_t slash = path.find('/', a);
        r += blockQuote(path.substr(a, slash == std::string::npos ? std::string::npos : slash - a));
        if (slash == std::string::npos) break;
        r += ", ";
        a = slash + 1;
    }
    return r + ")";
}

static void blockLua(const std::vector<Block> &list, int indent, std::string &out);

static void blockLine(std::string &out, int indent, const std::string &text) {
    out.append(indent * 2, ' ');
    out += text;
    out += '\n';
}

static void blockOne(const Block &b, int n, std::string &out) {
    const std::string id = blockKinds[b.kind].id;
    const std::string *v = b.values;
    // Do something with an object, if it is there
    auto with = [&](int value, const std::string &action) {
        blockLine(out, n, "do local t = " + blockObject(v[value]) + " if t then " + action + " end end");
    };
    auto vector = [&](int from) {
        return "Vector3.new(" + blockNumber(v[from]) + ", " + blockNumber(v[from + 1]) + ", " + blockNumber(v[from + 2]) + ")";
    };
    if (id == "wait") blockLine(out, n, "wait(" + blockNumber(v[0]) + ")");
    else if (id == "repeat" || id == "forever" || id == "chance" || id == "ifvalue") {
        if (id == "repeat") blockLine(out, n, "for i = 1, " + blockNumber(v[0]) + " do");
        else if (id == "forever") blockLine(out, n, "while true do");
        else if (id == "chance") blockLine(out, n, "if math.random() * 100 < " + blockNumber(v[0]) + " then");
        else {
            const char *test = v[1] == "not" ? "~=" : v[1] == "more than" ? ">" : v[1] == "less than" ? "<" : "==";
            blockLine(out, n, "if compare(" + blockObject(v[0]) + ", " + blockQuote(v[2]) + ", function(a, b) return a " +
                              test + " b end) then");
        }
        blockLua(b.body, n + 1, out);
        if (id == "forever") blockLine(out, n + 1, "wait()");       // never runs away with the game
        else if (id == "repeat" && b.body.empty()) blockLine(out, n + 1, "wait()");
        blockLine(out, n, "end");
    }
    else if (id == "color") with(0, "t.BrickColor = BrickColor.new(" + blockNumber(v[1]) + ")");
    else if (id == "see") with(0, "t.Transparency = " + blockNumber(v[1]) + " / 100");
    else if (id == "solid") with(0, std::string("t.CanCollide = ") + (v[1] == "solid" ? "true" : "false"));
    else if (id == "copy") with(0, "local c = t:Clone() c.Parent = t.Parent");
    else if (id == "remove") with(0, "t:Remove()");
    else if (id == "move") with(0, "t.CFrame = t.CFrame + " + vector(1));
    else if (id == "glide") with(0, "glide(t, " + vector(1) + ", " + blockNumber(v[4]) + ")");
    else if (id == "turn") with(0, "t.CFrame = t.CFrame * CFrame.Angles(0, math.rad(" + blockNumber(v[1]) + "), 0)");
    else if (id == "anchor") with(1, std::string("t.Anchored = ") + (v[0] == "Anchor" ? "true" : "false"));
    else if (id == "push") with(0, "t.Velocity = " + vector(1));
    else if (id == "break") with(0, "t:BreakJoints()");
    else if (id == "hurt") blockLine(out, n, "if humanoid then humanoid.Health = humanoid.Health - " + blockNumber(v[0]) + " end");
    else if (id == "heal") blockLine(out, n, "if humanoid then humanoid.Health = humanoid.Health + " + blockNumber(v[0]) + " end");
    else if (id == "speed") blockLine(out, n, "if humanoid then humanoid.WalkSpeed = " + blockNumber(v[0]) + " end");
    else if (id == "teleport")
        blockLine(out, n, "do local t = " + blockObject(v[0]) +
                          " if t and character then character:MoveTo(t.Position + Vector3.new(0, 5, 0)) end end");
    else if (id == "message") blockLine(out, n, "message(" + blockQuote(v[0]) + ", " + blockNumber(v[1]) + ")");
    else if (id == "sound") blockLine(out, n, "sound(" + blockQuote(v[0]) + ")");
    else if (id == "explode") with(0, "explode(t.Position, " + blockNumber(v[1]) + ")");
    else if (id == "setvalue") with(0, "set(t, " + blockQuote(v[1]) + ")");
    else if (id == "addvalue") with(1, "t.Value = t.Value + " + blockNumber(v[0]));
    else if (id == "print") blockLine(out, n, "print(" + blockQuote(v[0]) + ")");
}

static void blockLua(const std::vector<Block> &list, int indent, std::string &out) {
    for (size_t i = 0; i < list.size(); i++)
        if (!blockKinds[list[i].kind].event) blockOne(list[i], indent, out);
}

static bool blockUses(const std::vector<Block> &list, const char *id) {
    for (size_t i = 0; i < list.size(); i++)
        if (!strcmp(blockKinds[list[i].kind].id, id) || blockUses(list[i].body, id)) return true;
    return false;
}

static bool blockUsesPaths(const std::vector<Block> &list) {
    for (size_t i = 0; i < list.size(); i++) {
        for (int v = 0; v < blockValueCount(list[i].kind); v++)
            if (blockKinds[list[i].kind].types[v] == BV_OBJECT && list[i].values[v] != "this") return true;
        if (blockUsesPaths(list[i].body)) return true;
    }
    return false;
}

// The whole Source for these blocks. Each event becomes a part of its own.
static std::string blockSource(const std::vector<Block> &list) {
    std::string out = blockOpening;
    blockWrite(list, 0, out);
    out += "]==]\n";
    out += "-- Made from blocks: changes to the code below are lost when the blocks are edited.\n";
    out += "local this = script.Parent\n";
    // Only the helpers these blocks need
    if (blockUsesPaths(list))
        out += "local function find(...)\n"
               "  local n = game\n"
               "  for _, name in ipairs({...}) do n = n and n:FindFirstChild(name) end\n"
               "  return n\n"
               "end\n";
    if (blockUses(list, "ifvalue"))
        out += "local function compare(t, text, test)\n"
               "  if not t then return false end\n"
               "  local a = t.Value\n"
               "  if type(a) == \"number\" then return test(a, tonumber(text) or 0) end\n"
               "  return test(tostring(a), text)\n"
               "end\n";
    if (blockUses(list, "setvalue"))
        out += "local function set(t, text)\n"
               "  if type(t.Value) == \"number\" then t.Value = tonumber(text) or 0\n"
               "  elseif type(t.Value) == \"boolean\" then t.Value = text == \"true\" or text == \"yes\"\n"
               "  else t.Value = text end\n"
               "end\n";
    if (blockUses(list, "glide"))
        out += "local function glide(t, by, seconds)\n"
               "  local steps = math.max(1, math.floor(seconds * 30))\n"
               "  for i = 1, steps do t.CFrame = t.CFrame + by * (1 / steps) wait() end\n"
               "end\n";
    if (blockUses(list, "message"))
        out += "local function message(text, seconds)\n"
               "  local m = Instance.new(\"Message\")\n"
               "  m.Text = text\n"
               "  m.Parent = workspace\n"
               "  game:GetService(\"Debris\"):AddItem(m, seconds)\n"
               "end\n";
    if (blockUses(list, "sound"))
        out += "local function sound(name)\n"
               "  local s = Instance.new(\"Sound\")\n"
               "  s.SoundId = \"rbxasset://sounds/\" .. name .. \".wav\"\n"
               "  s.Parent = workspace\n"
               "  s:Play()\n"
               "  game:GetService(\"Debris\"):AddItem(s, 5)\n"
               "end\n";
    if (blockUses(list, "explode"))
        out += "local function explode(at, size)\n"
               "  local e = Instance.new(\"Explosion\")\n"
               "  e.Position = at\n"
               "  e.BlastRadius = size\n"
               "  e.Parent = workspace\n"
               "end\n";
    for (size_t i = 0; i < list.size(); i++) {
        const Block &b = list[i];
        const std::string id = blockKinds[b.kind].id;
        out += "\n";
        if (id == "start" || id == "every") {
            out += "spawn(function()\n  local character, humanoid\n";
            if (id == "every") {
                blockLine(out, 1, "while true do");
                blockLine(out, 2, "wait(" + blockNumber(b.values[0]) + ")");
                blockLua(b.body, 2, out);
                blockLine(out, 1, "end");
            } else {
                blockLua(b.body, 1, out);
            }
            out += "end)\n";
        } else if (id == "touched") {
            // One at a time for each character, or one step would run it many times
            out += "do\n  local busy = {}\n  local t = " + blockObject(b.values[0]) + "\n"
                   "  if t then t.Touched:connect(function(hit)\n"
                   "    local character = hit and hit.Parent\n"
                   "    local humanoid = character and character:FindFirstChild(\"Humanoid\")\n"
                   "    if not humanoid or humanoid.Health <= 0 or busy[character] then return end\n"
                   "    busy[character] = true\n";
            blockLua(b.body, 2, out);
            out += "    wait(0.5)\n    busy[character] = nil\n  end) end\nend\n";
        } else if (id == "clicked") {
            out += "do\n  local t = " + blockObject(b.values[0]) + "\n"
                   "  if t then t.MouseButton1Click:connect(function()\n"
                   "    local owner = t\n"
                   "    while owner and owner.className ~= \"Player\" do owner = owner.Parent end\n"
                   "    local character = owner and owner.Character\n"
                   "    local humanoid = character and character:FindFirstChild(\"Humanoid\")\n";
            blockLua(b.body, 2, out);
            out += "  end) end\nend\n";
        }
    }
    return out;
}

#endif // _EDITOR_BLOCKS_H_
