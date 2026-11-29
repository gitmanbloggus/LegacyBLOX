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
#include <algorithm>

enum BlockValue { BV_NONE, BV_OBJECT, BV_NUMBER, BV_TEXT, BV_COLOUR, BV_CHOICE };
enum BlockGroup { BG_EVENTS, BG_CONTROL, BG_LOOKS, BG_MOTION, BG_PLAYER, BG_GAME, BG_NPC, BG_RAYS, BG_COUNT };

static const char *const blockGroupNames[BG_COUNT] = {"Events", "Control", "Looks", "Motion", "Player", "Game",
                                                      "Characters", "Rays and rain"};

#define BLOCK_VALUES 5

struct BlockKind {
    const char *id;             // as saved
    int group;
    bool event, holds;          // starts a stack; has blocks inside
    const char *words;          // each {} is a value
    int types[BLOCK_VALUES];
    const char *defaults[BLOCK_VALUES];
    const char *choices;        // for BV_CHOICE, separated by | (a second choice value's after ;)
};

static const BlockKind blockKinds[] = {
    {"start", BG_EVENTS, true, true, "When the game starts", {}, {}, nullptr},
    {"touched", BG_EVENTS, true, true, "When a player touches {}", {BV_OBJECT}, {"this"}, nullptr},
    {"clicked", BG_EVENTS, true, true, "When button {} is clicked", {BV_OBJECT}, {"this"}, nullptr},
    {"every", BG_EVENTS, true, true, "Every {} seconds", {BV_NUMBER}, {"5"}, nullptr},
    {"joins", BG_EVENTS, true, true, "When a player joins", {}, {}, nullptr},

    {"wait", BG_CONTROL, false, false, "Wait {} seconds", {BV_NUMBER}, {"1"}, nullptr},
    {"repeat", BG_CONTROL, false, true, "Repeat {} times", {BV_NUMBER}, {"10"}, nullptr},
    {"forever", BG_CONTROL, false, true, "Repeat forever", {}, {}, nullptr},
    {"chance", BG_CONTROL, false, true, "With a {} % chance", {BV_NUMBER}, {"50"}, nullptr},
    {"waitrandom", BG_CONTROL, false, false, "Wait {} to {} seconds", {BV_NUMBER, BV_NUMBER}, {"2", "6"}, nullptr},
    {"ifstat", BG_CONTROL, false, true, "If the player's {} is at least {}", {BV_TEXT, BV_NUMBER}, {"Points", "10"}, nullptr},
    {"ifvalue", BG_CONTROL, false, true, "If value {} is {} {}", {BV_OBJECT, BV_CHOICE, BV_TEXT}, {"this", "equal to", "1"},
     "equal to|not|more than|less than"},

    {"color", BG_LOOKS, false, false, "Colour {} {}", {BV_OBJECT, BV_COLOUR}, {"this", "21"}, nullptr},
    {"see", BG_LOOKS, false, false, "Make {} {} % see-through", {BV_OBJECT, BV_NUMBER}, {"this", "50"}, nullptr},
    {"solid", BG_LOOKS, false, false, "Make {} {}", {BV_OBJECT, BV_CHOICE}, {"this", "passable"}, "passable|solid"},
    {"copy", BG_LOOKS, false, false, "Make a copy of {}", {BV_OBJECT}, {"this"}, nullptr},
    {"remove", BG_LOOKS, false, false, "Remove {}", {BV_OBJECT}, {"this"}, nullptr},
    {"effect", BG_LOOKS, false, false, "Add {} to {}", {BV_CHOICE, BV_OBJECT}, {"Sparkles", "this"}, "Sparkles|Fire|Smoke"},

    {"move", BG_MOTION, false, false, "Move {} by x {} y {} z {}", {BV_OBJECT, BV_NUMBER, BV_NUMBER, BV_NUMBER},
     {"this", "0", "4", "0"}, nullptr},
    {"glide", BG_MOTION, false, false, "Glide {} x {} y {} z {} in {} s",
     {BV_OBJECT, BV_NUMBER, BV_NUMBER, BV_NUMBER, BV_NUMBER}, {"this", "0", "8", "0", "2"}, nullptr},
    {"turn", BG_MOTION, false, false, "Turn {} by {} degrees", {BV_OBJECT, BV_NUMBER}, {"this", "90"}, nullptr},
    {"anchor", BG_MOTION, false, false, "{} {}", {BV_CHOICE, BV_OBJECT}, {"Unanchor", "this"}, "Unanchor|Anchor"},
    {"push", BG_MOTION, false, false, "Push {} at x {} y {} z {}", {BV_OBJECT, BV_NUMBER, BV_NUMBER, BV_NUMBER},
     {"this", "0", "50", "0"}, nullptr},
    {"break", BG_MOTION, false, false, "Break {} apart", {BV_OBJECT}, {"this"}, nullptr},
    {"drop", BG_MOTION, false, false, "Drop a copy of {} from {} studs up", {BV_OBJECT, BV_NUMBER}, {"this", "40"}, nullptr},

    {"hurt", BG_PLAYER, false, false, "Take {} health from the player", {BV_NUMBER}, {"100"}, nullptr},
    {"heal", BG_PLAYER, false, false, "Give the player {} health", {BV_NUMBER}, {"25"}, nullptr},
    {"speed", BG_PLAYER, false, false, "Set the player's speed to {}", {BV_NUMBER}, {"32"}, nullptr},
    {"teleport", BG_PLAYER, false, false, "Send the player to {}", {BV_OBJECT}, {"this"}, nullptr},
    {"give", BG_PLAYER, false, false, "Add {} to the player's {}", {BV_NUMBER, BV_TEXT}, {"1", "Points"}, nullptr},
    {"setstat", BG_PLAYER, false, false, "Set the player's {} to {}", {BV_TEXT, BV_NUMBER}, {"Points", "0"}, nullptr},

    {"message", BG_GAME, false, false, "Show message {} for {} s", {BV_TEXT, BV_NUMBER}, {"Hello!", "3"}, nullptr},
    {"sound", BG_GAME, false, false, "Play sound {}", {BV_CHOICE}, {"victory"},
     "victory|electronicpingshort|button|snap|splat|swordslash|swoosh|uuhhh"},
    {"explode", BG_GAME, false, false, "Explosion at {} size {}", {BV_OBJECT, BV_NUMBER}, {"this", "8"}, nullptr},
    {"setvalue", BG_GAME, false, false, "Set value {} to {}", {BV_OBJECT, BV_TEXT}, {"this", "0"}, nullptr},
    {"addvalue", BG_GAME, false, false, "Add {} to value {}", {BV_NUMBER, BV_OBJECT}, {"1", "this"}, nullptr},
    {"restore", BG_GAME, false, false, "Put {} back as it was", {BV_OBJECT}, {"this"}, nullptr},
    {"daytime", BG_GAME, false, false, "Set the time of day to {} o'clock", {BV_NUMBER}, {"0"}, nullptr},
    {"print", BG_GAME, false, false, "Print {}", {BV_TEXT}, {"Hello"}, nullptr},

    // A character is a model with a Humanoid; "this" is the script's parent
    {"chase", BG_NPC, false, false, "{} chases the nearest player for {} s", {BV_OBJECT, BV_NUMBER}, {"this", "5"}, nullptr},
    {"walkto", BG_NPC, false, false, "{} walks to {}", {BV_OBJECT, BV_OBJECT}, {"this", "this"}, nullptr},
    {"wander", BG_NPC, false, false, "{} wanders up to {} studs", {BV_OBJECT, BV_NUMBER}, {"this", "20"}, nullptr},
    {"npcjump", BG_NPC, false, false, "{} jumps", {BV_OBJECT}, {"this"}, nullptr},
    {"npcspeed", BG_NPC, false, false, "Set {}'s walk speed to {}", {BV_OBJECT, BV_NUMBER}, {"this", "12"}, nullptr},
    {"npchealth", BG_NPC, false, false, "Set {}'s health to {}", {BV_OBJECT, BV_NUMBER}, {"this", "100"}, nullptr},
    {"ifnear", BG_NPC, false, true, "If a player is within {} studs of {}", {BV_NUMBER, BV_OBJECT}, {"6", "this"}, nullptr},
    {"ifalive", BG_NPC, false, true, "If {} is alive", {BV_OBJECT}, {"this"}, nullptr},

    // Inside "ray", "what was hit" can be chosen as an object, and the player
    // blocks act on whoever was hit
    {"ray", BG_RAYS, false, true, "Fire a {} ray from {} {} for {} studs",
     {BV_CHOICE, BV_OBJECT, BV_CHOICE, BV_NUMBER}, {"red", "this", "forward", "100"},
     "red|green|blue|yellow|invisible;forward|at the nearest player|down|up"},
    {"hurthit", BG_RAYS, false, false, "Take {} health from whoever was hit", {BV_NUMBER}, {"20"}, nullptr},
    {"rain", BG_RAYS, false, false, "Rain {} drops over {} for {} s, hurting {}",
     {BV_COLOUR, BV_OBJECT, BV_NUMBER, BV_NUMBER}, {"37", "this", "10", "8"}, nullptr},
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

// The choices of one of a block's values
static std::vector<std::string> blockChoices(int kind, int value) {
    std::string list = blockKinds[kind].choices ? blockKinds[kind].choices : "";
    int which = 0;
    for (int i = 0; i < value; i++) which += blockKinds[kind].types[i] == BV_CHOICE;
    while (which-- > 0 && list.find(';') != std::string::npos) list.erase(0, list.find(';') + 1);
    list = list.substr(0, list.find(';'));
    std::vector<std::string> all;
    for (size_t a = 0;;) {
        size_t bar = list.find('|', a);
        all.push_back(list.substr(a, bar == std::string::npos ? std::string::npos : bar - a));
        if (bar == std::string::npos) break;
        a = bar + 1;
    }
    return all;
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
    if (path == "hit") return "hit";        // what a ray hit
    if (path == "player") return "(character and character:FindFirstChild(\"Torso\"))";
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

// The objects "Put back" blocks name: each is kept as it was when the script began
static std::vector<std::string> blockKept;
static void blockFindKept(const std::vector<Block> &list) {
    for (size_t i = 0; i < list.size(); i++) {
        if (!strcmp(blockKinds[list[i].kind].id, "restore") &&
            std::find(blockKept.begin(), blockKept.end(), list[i].values[0]) == blockKept.end())
            blockKept.push_back(list[i].values[0]);
        blockFindKept(list[i].body);
    }
}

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
    else if (id == "waitrandom")
        blockLine(out, n, "wait(" + blockNumber(v[0]) + " + math.random() * (" + blockNumber(v[1]) + " - " + blockNumber(v[0]) + "))");
    else if (id == "repeat" || id == "forever" || id == "chance" || id == "ifvalue" || id == "ifstat") {
        if (id == "repeat") blockLine(out, n, "for i = 1, " + blockNumber(v[0]) + " do");
        else if (id == "forever") blockLine(out, n, "while true do");
        else if (id == "chance") blockLine(out, n, "if math.random() * 100 < " + blockNumber(v[0]) + " then");
        else if (id == "ifstat")
            blockLine(out, n, "if player and stat(player, " + blockQuote(v[0]) + ").Value >= " + blockNumber(v[1]) + " then");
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
    else if (id == "copy") with(0, "local c = copy(t) c.Parent = t.Parent");
    else if (id == "effect") with(1, "Instance.new(" + blockQuote(v[0]) + ").Parent = t");
    else if (id == "drop") with(0, "drop(t, " + blockNumber(v[1]) + ")");
    else if (id == "give")
        blockLine(out, n, "if player then local s = stat(player, " + blockQuote(v[1]) + ") s.Value = s.Value + " + blockNumber(v[0]) + " end");
    else if (id == "setstat")
        blockLine(out, n, "if player then stat(player, " + blockQuote(v[0]) + ").Value = " + blockNumber(v[1]) + " end");
    else if (id == "restore") {
        char number[16];
        snprintf(number, sizeof(number), "%d", (int)(std::find(blockKept.begin(), blockKept.end(), v[0]) - blockKept.begin()) + 1);
        blockLine(out, n, std::string("restore(") + number + ")");
    }
    else if (id == "daytime") blockLine(out, n, "daytime(" + blockNumber(v[0]) + ")");
    else if (id == "chase") with(0, "chase(t, " + blockNumber(v[1]) + ")");
    else if (id == "walkto")
        blockLine(out, n, "do local t, to = " + blockObject(v[0]) + ", " + blockObject(v[1]) +
                          " if t and to then walk(t, position(to)) end end");
    else if (id == "wander")
        with(0, "local r = " + blockNumber(v[1]) + " walk(t, position(t) + Vector3.new(math.random() * 2 * r - r, 0, math.random() * 2 * r - r))");
    else if (id == "npcjump") with(0, "local h = humanoidOf(t) if h then h.Jump = true end");
    else if (id == "npcspeed") with(0, "local h = humanoidOf(t) if h then h.WalkSpeed = " + blockNumber(v[1]) + " end");
    else if (id == "npchealth") with(0, "local h = humanoidOf(t) if h then h.Health = " + blockNumber(v[1]) + " end");
    else if (id == "ifalive") {
        blockLine(out, n, "if alive(" + blockObject(v[0]) + ") then");
        blockLua(b.body, n + 1, out);
        blockLine(out, n, "end");
    } else if (id == "ifnear") {
        blockLine(out, n, "do local t = " + blockObject(v[1]));
        blockLine(out, n + 1, "local player = t and nearest(position(t), " + blockNumber(v[0]) + ")");
        blockLine(out, n + 1, "if player then");
        blockLine(out, n + 2, "local character = player.Character");
        blockLine(out, n + 2, "local humanoid = character:FindFirstChild(\"Humanoid\")");
        blockLua(b.body, n + 2, out);
        blockLine(out, n + 1, "end");
        blockLine(out, n, "end");
    } else if (id == "ray") {
        const char *colour = v[0] == "green" ? "28" : v[0] == "blue" ? "23" : v[0] == "yellow" ? "24" : v[0] == "invisible" ? "nil" : "21";
        blockLine(out, n, "ray(" + blockObject(v[1]) + ", " + blockQuote(v[2]) + ", " + blockNumber(v[3]) + ", " + colour +
                          ", function(hit, character, humanoid)");
        blockLine(out, n + 1, "local player = character and game.Players:GetPlayerFromCharacter(character)");
        blockLua(b.body, n + 1, out);
        blockLine(out, n, "end)");
    }
    else if (id == "hurthit") blockLine(out, n, "if humanoid then humanoid.Health = humanoid.Health - " + blockNumber(v[0]) + " end");
    else if (id == "rain")
        with(1, "rain(t, " + blockNumber(v[0]) + ", " + blockNumber(v[2]) + ", " + blockNumber(v[3]) + ")");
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
            if (blockKinds[list[i].kind].types[v] == BV_OBJECT && list[i].values[v].find('/') != std::string::npos) return true;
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
    blockKept.clear();
    blockFindKept(list);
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
    if (blockUses(list, "copy") || blockUses(list, "drop"))
        // Without its scripts, or a copy of this object would make copies of itself without end
        out += "local function copy(t)\n"
               "  local c = t:Clone()\n"
               "  for _, inside in ipairs(c:GetChildren()) do\n"
               "    if inside.className == \"Script\" then inside:Remove() end\n"
               "  end\n"
               "  return c\n"
               "end\n";
    if (blockUses(list, "drop"))
        out += "local function drop(t, height)\n"
               "  if not t:IsA(\"BasePart\") then return end\n"
               "  local c = copy(t)\n"
               "  c.CFrame = t.CFrame + Vector3.new(0, height, 0)\n"
               "  c.Anchored = false\n"
               "  c.Parent = workspace\n"
               "  c.Velocity = Vector3.new(0, -1, 0)\n"
               "  game:GetService(\"Debris\"):AddItem(c, 15)\n"
               "end\n";
    if (blockUses(list, "give") || blockUses(list, "setstat") || blockUses(list, "ifstat"))
        out += "local function stat(player, name)\n"
               "  local board = player:FindFirstChild(\"leaderstats\")\n"
               "  if not board then\n"
               "    board = Instance.new(\"IntValue\")\n"
               "    board.Name = \"leaderstats\"\n"
               "    board.Parent = player\n"
               "  end\n"
               "  local value = board:FindFirstChild(name)\n"
               "  if not value then\n"
               "    value = Instance.new(\"IntValue\")\n"
               "    value.Name = name\n"
               "    value.Parent = board\n"
               "  end\n"
               "  return value\n"
               "end\n";
    // Characters and rays
    bool moves = blockUses(list, "chase") || blockUses(list, "walkto") || blockUses(list, "wander") || blockUses(list, "ifnear");
    bool people = moves || blockUses(list, "ray");
    bool minds = moves || blockUses(list, "npcjump") || blockUses(list, "npcspeed") || blockUses(list, "npchealth") ||
                 blockUses(list, "ifalive");
    if (people)
        // A part of a thing that has a place: itself, or a character's torso
        out += "local function body(t)\n"
               "  if t:IsA(\"BasePart\") then return t end\n"
               "  local found = t:FindFirstChild(\"Torso\") or t:FindFirstChild(\"Head\")\n"
               "  if found then return found end\n"
               "  for _, inside in ipairs(t:GetChildren()) do\n"
               "    if inside:IsA(\"BasePart\") then return inside end\n"
               "  end\n"
               "end\n"
               "local function position(t)\n"
               "  local part = body(t)\n"
               "  return part and part.Position or Vector3.new(0, 0, 0)\n"
               "end\n"
               "local function nearest(from, range)\n"
               "  local best, distance\n"
               "  for _, p in ipairs(game.Players:GetChildren()) do\n"
               "    local c = p.Character\n"
               "    local torso = c and c:FindFirstChild(\"Torso\")\n"
               "    local h = c and c:FindFirstChild(\"Humanoid\")\n"
               "    if torso and h and h.Health > 0 then\n"
               "      local d = (torso.Position - from).magnitude\n"
               "      if d <= range and (not distance or d < distance) then best, distance = p, d end\n"
               "    end\n"
               "  end\n"
               "  return best\n"
               "end\n";
    if (minds)
        // The humanoid of a character, given the character or one of its parts
        out += "local function humanoidOf(t)\n"
               "  return t:FindFirstChild(\"Humanoid\") or (t.Parent and t.Parent:FindFirstChild(\"Humanoid\"))\n"
               "end\n"
               "local function alive(t)\n"
               "  local h = t and humanoidOf(t)\n"
               "  return h ~= nil and h.Health > 0\n"
               "end\n"
               "local function walk(t, to)\n"
               "  local h = humanoidOf(t)\n"
               "  if h and h.Health > 0 then h:MoveTo(to) end\n"
               "end\n";
    if (blockUses(list, "chase"))
        out += "local function chase(t, seconds)\n"
               "  local left = seconds\n"
               "  while left > 0 and alive(t) do\n"
               "    local p = nearest(position(t), 1000)\n"
               "    if p then walk(t, p.Character.Torso.Position) end\n"
               "    left = left - wait(0.2)\n"
               "  end\n"
               "end\n";
    if (blockUses(list, "ray"))
        out += "local function ray(from, aim, range, colour, found)\n"
               "  if not from then return end\n"
               "  local start = from:FindFirstChild(\"Head\") or body(from)\n"
               "  if not start then return end\n"
               "  -- a character's rays don't hit itself\n"
               "  local self = start.Parent and start.Parent:FindFirstChild(\"Humanoid\") and start.Parent or start\n"
               "  local way = start.CFrame.lookVector\n"
               "  if aim == \"down\" then way = Vector3.new(0, -1, 0)\n"
               "  elseif aim == \"up\" then way = Vector3.new(0, 1, 0)\n"
               "  elseif aim == \"at the nearest player\" then\n"
               "    local p = nearest(start.Position, range)\n"
               "    if not p or p.Character == self then return end\n"
               "    way = (p.Character.Torso.Position - start.Position).unit\n"
               "  end\n"
               "  local hit, at = workspace:FindPartOnRay(Ray.new(start.Position, way * range), self)\n"
               "  if colour then\n"
               "    local length = (at - start.Position).magnitude\n"
               "    local beam = Instance.new(\"Part\")\n"
               "    beam.Name = \"Beam\"\n"
               "    beam.Anchored = true\n"
               "    beam.CanCollide = false\n"
               "    beam.BrickColor = BrickColor.new(colour)\n"
               "    beam.Transparency = 0.3\n"
               "    beam.Size = Vector3.new(0.3, 0.3, math.max(length, 0.2))\n"
               "    beam.CFrame = CFrame.new((start.Position + at) * 0.5, at)\n"
               "    local holder = workspace:FindFirstChild(\"Beams\")\n"
               "    if not holder then holder = Instance.new(\"Model\") holder.Name = \"Beams\" holder.Parent = workspace end\n"
               "    beam.Parent = holder\n"
               "    game:GetService(\"Debris\"):AddItem(beam, 0.15)\n"
               "  end\n"
               "  if hit then\n"
               "    local character = hit.Parent\n"
               "    local humanoid = character and character:FindFirstChild(\"Humanoid\")\n"
               "    found(hit, humanoid and character, humanoid)\n"
               "  end\n"
               "end\n";
    if (blockUses(list, "rain"))
        // Drops are moved by the script and look below them with a ray, which
        // costs a phone much less than falling parts would
        out += "local function rain(over, colour, seconds, damage)\n"
               "  local clouds = Instance.new(\"Model\")\n"
               "  clouds.Name = \"Rain\"\n"
               "  clouds.Parent = workspace\n"
               "  local x, z, top = 40, 40, 0\n"
               "  if over:IsA(\"BasePart\") then x, z, top = over.Size.x, over.Size.z, over.Size.y / 2 end\n"
               "  local middle = over:IsA(\"BasePart\") and over.Position or Vector3.new(0, 0, 0)\n"
               "  local function drop()\n"
               "    local p = Instance.new(\"Part\")\n"
               "    p.Name = \"Drop\"\n"
               "    p.Anchored = true\n"
               "    p.CanCollide = false\n"
               "    p.BrickColor = BrickColor.new(colour)\n"
               "    p.Transparency = 0.3\n"
               "    p.Size = Vector3.new(0.4, 1.6, 0.4)\n"
               "    p.Position = middle + Vector3.new((math.random() - 0.5) * x, top + 50, (math.random() - 0.5) * z)\n"
               "    p.Parent = clouds\n"
               "    for i = 1, 40 do\n"
               "      local hit = workspace:FindPartOnRay(Ray.new(p.Position, Vector3.new(0, -4, 0)), clouds)\n"
               "      if hit and hit ~= over then\n"
               "        local h = hit.Parent and hit.Parent:FindFirstChild(\"Humanoid\")\n"
               "        if h then h.Health = h.Health - damage end\n"
               "      end\n"
               "      if hit and (hit ~= over or p.Position.y < middle.y + top + 4) then break end\n"
               "      p.Position = p.Position - Vector3.new(0, 3, 0)\n"
               "      wait()\n"
               "    end\n"
               "    p:Remove()\n"
               "  end\n"
               "  local left = seconds\n"
               "  while left > 0 do\n"
               "    spawn(drop)\n"
               "    left = left - wait(0.15)\n"
               "  end\n"
               "  game:GetService(\"Debris\"):AddItem(clouds, 5)\n"
               "end\n";
    if (blockUses(list, "daytime"))
        out += "local function daytime(hour)\n"
               "  local light = game:FindFirstChild(\"Lighting\")\n"
               "  if light then light:SetMinutesAfterMidnight(hour * 60) end\n"
               "end\n";
    if (!blockKept.empty()) {
        out += "local kept = {}\n"
               "local function keep(n, t)\n"
               "  if t then kept[n] = {as = t:Clone(), parent = t.Parent, now = t} end\n"
               "end\n"
               "local function restore(n)\n"
               "  local k = kept[n]\n"
               "  if not k then return end\n"
               "  local new = k.as:Clone()\n"
               "  if k.now then k.now:Remove() end\n"
               "  k.now = new\n"
               "  new.Parent = k.parent\n"
               "  new:MakeJoints()\n"
               "end\n";
        for (size_t i = 0; i < blockKept.size(); i++) {
            char number[16];
            snprintf(number, sizeof(number), "%d", (int)i + 1);
            out += std::string("keep(") + number + ", " + blockObject(blockKept[i]) + ")\n";
        }
    }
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
            out += "spawn(function()\n  local player, character, humanoid\n";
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
                   "    busy[character] = true\n"
                   "    local player = game.Players:GetPlayerFromCharacter(character)\n";
            blockLua(b.body, 2, out);
            out += "    wait(0.5)\n    busy[character] = nil\n  end) end\nend\n";
        } else if (id == "joins") {
            out += "do\n  local function joined(player)\n"
                   "    local character = player.Character\n"
                   "    local humanoid = character and character:FindFirstChild(\"Humanoid\")\n";
            blockLua(b.body, 2, out);
            out += "  end\n  game.Players.ChildAdded:connect(joined)\n"
                   "  for _, player in ipairs(game.Players:GetChildren()) do spawn(function() joined(player) end) end\n"
                   "end\n";
        } else if (id == "clicked") {
            out += "do\n  local t = " + blockObject(b.values[0]) + "\n"
                   "  if t then t.MouseButton1Click:connect(function()\n"
                   "    local player = t\n"
                   "    while player and player.className ~= \"Player\" do player = player.Parent end\n"
                   "    local character = player and player.Character\n"
                   "    local humanoid = character and character:FindFirstChild(\"Humanoid\")\n";
            blockLua(b.body, 2, out);
            out += "  end) end\nend\n";
        }
    }
    return out;
}

#endif // _EDITOR_BLOCKS_H_
