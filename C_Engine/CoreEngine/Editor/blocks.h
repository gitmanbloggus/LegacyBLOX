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

    Some blocks give a value ("reporters": a variable, a sum, a parent...) and
    go inside another block's white box. Such a value is saved in its place as
    \(name\,value\,value\), which nest.
*/

#ifndef _EDITOR_BLOCKS_H_
#define _EDITOR_BLOCKS_H_

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>
#include <algorithm>

// BV_ANY: a number or text. BV_BOOL: a condition (only a block). BV_NAME: a
// variable's name.
enum BlockValue { BV_NONE, BV_OBJECT, BV_NUMBER, BV_TEXT, BV_COLOUR, BV_CHOICE, BV_ANY, BV_BOOL, BV_NAME };
enum BlockGroup { BG_EVENTS, BG_CONTROL, BG_LOOKS, BG_MOTION, BG_PLAYER, BG_GAME, BG_NPC, BG_RAYS, BG_VARS, BG_LOGIC,
                  BG_MATH, BG_DATA, BG_SERVICE, BG_STORAGE, BG_COUNT };
// What a reporter gives
enum BlockReports { BR_NOTHING, BR_VALUE, BR_BOOL, BR_OBJECT };

static const char *const blockGroupNames[BG_COUNT] = {"Events", "Control", "Looks", "Motion", "Player", "Game",
                                                      "Characters", "Rays and rain", "Variables", "Conditions",
                                                      "Numbers and text", "Objects and data", "EventService",
                                                      "ServerStorage"};

#define BLOCK_VALUES 5

struct BlockKind {
    const char *id;             // as saved
    int group;
    bool event, holds;          // starts a stack; has blocks inside
    const char *words;          // each {} is a value
    int types[BLOCK_VALUES];
    const char *defaults[BLOCK_VALUES];
    const char *choices;        // for BV_CHOICE, separated by | (a second choice value's after ;)
    int reports;                // BlockReports: it goes inside a white box
};

static const BlockKind blockKinds[] = {
    {"start", BG_EVENTS, true, true, "When the game starts", {}, {}, nullptr},
    {"touched", BG_EVENTS, true, true, "When a player touches {}", {BV_OBJECT}, {"this"}, nullptr},
    {"clicked", BG_EVENTS, true, true, "When button {} is clicked", {BV_OBJECT}, {"this"}, nullptr},
    {"every", BG_EVENTS, true, true, "Every {} seconds", {BV_NUMBER}, {"5"}, nullptr},
    {"joins", BG_EVENTS, true, true, "When a player joins", {}, {}, nullptr},
    {"chat", BG_EVENTS, true, true, "When a player says {} (online)", {BV_TEXT}, {"open"}, nullptr},

    {"wait", BG_CONTROL, false, false, "Wait {} seconds", {BV_NUMBER}, {"1"}, nullptr},
    {"repeat", BG_CONTROL, false, true, "Repeat {} times", {BV_NUMBER}, {"10"}, nullptr},
    {"forever", BG_CONTROL, false, true, "Repeat forever", {}, {}, nullptr},
    {"chance", BG_CONTROL, false, true, "With a {} % chance", {BV_NUMBER}, {"50"}, nullptr},
    {"waitrandom", BG_CONTROL, false, false, "Wait {} to {} seconds", {BV_NUMBER, BV_NUMBER}, {"2", "6"}, nullptr},
    {"ifstat", BG_CONTROL, false, true, "If the player's {} is at least {}", {BV_TEXT, BV_NUMBER}, {"Points", "10"}, nullptr},
    {"ifvalue", BG_CONTROL, false, true, "If value {} is {} {}", {BV_OBJECT, BV_CHOICE, BV_ANY}, {"this", "equal to", "1"},
     "equal to|not|more than|less than"},
    {"if", BG_CONTROL, false, true, "If {}", {BV_BOOL}, {""}, nullptr},
    // These two follow an "If" block (any of them)
    {"elseif", BG_CONTROL, false, true, "Otherwise, if {}", {BV_BOOL}, {""}, nullptr},
    {"else", BG_CONTROL, false, true, "Otherwise", {}, {}, nullptr},
    {"while", BG_CONTROL, false, true, "While {}", {BV_BOOL}, {""}, nullptr},
    {"until", BG_CONTROL, false, true, "Repeat until {}", {BV_BOOL}, {""}, nullptr},
    {"waituntil", BG_CONTROL, false, false, "Wait until {}", {BV_BOOL}, {""}, nullptr},
    {"leave", BG_CONTROL, false, false, "Leave the loop", {}, {}, nullptr},
    {"stop", BG_CONTROL, false, false, "Stop here", {}, {}, nullptr},

    {"color", BG_LOOKS, false, false, "Colour {} {}", {BV_OBJECT, BV_COLOUR}, {"this", "21"}, nullptr},
    {"see", BG_LOOKS, false, false, "Make {} {} % see-through", {BV_OBJECT, BV_NUMBER}, {"this", "50"}, nullptr},
    {"solid", BG_LOOKS, false, false, "Make {} {}", {BV_OBJECT, BV_CHOICE}, {"this", "passable"}, "passable|solid"},
    {"copy", BG_LOOKS, false, false, "Make a copy of {}", {BV_OBJECT}, {"this"}, nullptr},
    {"copyat", BG_LOOKS, false, false, "Copy {} to x {} y {} z {}", {BV_OBJECT, BV_NUMBER, BV_NUMBER, BV_NUMBER},
     {"this", "0", "10", "0"}, nullptr},
    {"copyto", BG_LOOKS, false, false, "Copy {} to where {} is", {BV_OBJECT, BV_OBJECT}, {"this", "this"}, nullptr},
    {"remove", BG_LOOKS, false, false, "Remove {}", {BV_OBJECT}, {"this"}, nullptr},
    {"removeafter", BG_LOOKS, false, false, "Remove {} after {} seconds", {BV_OBJECT, BV_NUMBER}, {"this", "10"}, nullptr},
    {"setprop", BG_LOOKS, false, false, "Set {}'s {} to {}", {BV_OBJECT, BV_CHOICE, BV_ANY}, {"this", "name", "Door"},
     "name|text|see-through %|solid|anchored"},
    {"effect", BG_LOOKS, false, false, "Add {} to {}", {BV_CHOICE, BV_OBJECT}, {"Sparkles", "this"}, "Sparkles|Fire|Smoke"},

    {"move", BG_MOTION, false, false, "Move {} by x {} y {} z {}", {BV_OBJECT, BV_NUMBER, BV_NUMBER, BV_NUMBER},
     {"this", "0", "4", "0"}, nullptr},
    {"glide", BG_MOTION, false, false, "Glide {} x {} y {} z {} in {} s",
     {BV_OBJECT, BV_NUMBER, BV_NUMBER, BV_NUMBER, BV_NUMBER}, {"this", "0", "8", "0", "2"}, nullptr},
    {"turn", BG_MOTION, false, false, "Turn {} by {} degrees", {BV_OBJECT, BV_NUMBER}, {"this", "90"}, nullptr},
    // Precision: forward, back, left and right are the way the object faces
    {"movein", BG_MOTION, false, false, "Move {} {} studs {}", {BV_OBJECT, BV_NUMBER, BV_CHOICE}, {"this", "4", "forward"},
     "forward|back|left|right|up|down"},
    {"glidein", BG_MOTION, false, false, "Glide {} {} studs {} in {} s", {BV_OBJECT, BV_NUMBER, BV_CHOICE, BV_NUMBER},
     {"this", "8", "up", "2"}, "forward|back|left|right|up|down"},
    {"moveto", BG_MOTION, false, false, "Move {} to x {} y {} z {}", {BV_OBJECT, BV_NUMBER, BV_NUMBER, BV_NUMBER},
     {"this", "0", "10", "0"}, nullptr},
    {"glideto", BG_MOTION, false, false, "Glide {} to x {} y {} z {} in {} s",
     {BV_OBJECT, BV_NUMBER, BV_NUMBER, BV_NUMBER, BV_NUMBER}, {"this", "0", "10", "0", "2"}, nullptr},
    {"movewhere", BG_MOTION, false, false, "Move {} to where {} is", {BV_OBJECT, BV_OBJECT}, {"this", "this"}, nullptr},
    {"turnon", BG_MOTION, false, false, "Turn {} {} degrees around {}", {BV_OBJECT, BV_NUMBER, BV_CHOICE},
     {"this", "90", "y"}, "x|y|z"},
    {"rotation", BG_MOTION, false, false, "Set {}'s rotation to x {} y {} z {}",
     {BV_OBJECT, BV_NUMBER, BV_NUMBER, BV_NUMBER}, {"this", "0", "0", "0"}, nullptr},
    {"face", BG_MOTION, false, false, "Turn {} to face {}", {BV_OBJECT, BV_OBJECT}, {"this", "player"}, nullptr},
    {"size", BG_MOTION, false, false, "Set {}'s size to x {} y {} z {}", {BV_OBJECT, BV_NUMBER, BV_NUMBER, BV_NUMBER},
     {"this", "4", "1", "2"}, nullptr},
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

    {"message", BG_GAME, false, false, "Show message {} for {} s", {BV_ANY, BV_NUMBER}, {"Hello!", "3"}, nullptr},
    {"sound", BG_GAME, false, false, "Play sound {}", {BV_CHOICE}, {"victory"},
     "victory|electronicpingshort|button|snap|splat|swordslash|swoosh|uuhhh"},
    {"explode", BG_GAME, false, false, "Explosion at {} size {}", {BV_OBJECT, BV_NUMBER}, {"this", "8"}, nullptr},
    {"setvalue", BG_GAME, false, false, "Set value {} to {}", {BV_OBJECT, BV_ANY}, {"this", "0"}, nullptr},
    {"addvalue", BG_GAME, false, false, "Add {} to value {}", {BV_NUMBER, BV_OBJECT}, {"1", "this"}, nullptr},
    {"restore", BG_GAME, false, false, "Put {} back as it was", {BV_OBJECT}, {"this"}, nullptr},
    {"daytime", BG_GAME, false, false, "Set the time of day to {} o'clock", {BV_NUMBER}, {"0"}, nullptr},
    {"print", BG_GAME, false, false, "Print {}", {BV_ANY}, {"Hello"}, nullptr},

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

    // Variables belong to the script; shared ones to every script in the place
    {"setvar", BG_VARS, false, false, "Set {} to {}", {BV_NAME, BV_ANY}, {"code", ""}, nullptr},
    {"changevar", BG_VARS, false, false, "Change {} by {}", {BV_NAME, BV_NUMBER}, {"count", "1"}, nullptr},
    {"var", BG_VARS, false, false, "{}", {BV_NAME}, {"code"}, nullptr, BR_VALUE},
    {"setshared", BG_VARS, false, false, "Set shared {} to {}", {BV_NAME, BV_ANY}, {"score", "0"}, nullptr},
    {"changeshared", BG_VARS, false, false, "Change shared {} by {}", {BV_NAME, BV_NUMBER}, {"score", "1"}, nullptr},
    {"sharedvar", BG_VARS, false, false, "shared {}", {BV_NAME}, {"score"}, nullptr, BR_VALUE},

    {"compare", BG_LOGIC, false, false, "{} {} {}", {BV_ANY, BV_CHOICE, BV_ANY}, {"", "=", "1234"},
     "=|not|>|<|at least|at most", BR_BOOL},
    {"and", BG_LOGIC, false, false, "{} and {}", {BV_BOOL, BV_BOOL}, {"", ""}, nullptr, BR_BOOL},
    {"or", BG_LOGIC, false, false, "{} or {}", {BV_BOOL, BV_BOOL}, {"", ""}, nullptr, BR_BOOL},
    {"not", BG_LOGIC, false, false, "not {}", {BV_BOOL}, {""}, nullptr, BR_BOOL},
    {"contains", BG_LOGIC, false, false, "{} contains {}", {BV_ANY, BV_ANY}, {"hello", "ell"}, nullptr, BR_BOOL},
    {"exists", BG_LOGIC, false, false, "{} is there", {BV_OBJECT}, {"this"}, nullptr, BR_BOOL},
    {"near", BG_LOGIC, false, false, "a player is within {} of {}", {BV_NUMBER, BV_OBJECT}, {"8", "this"}, nullptr, BR_BOOL},
    {"living", BG_LOGIC, false, false, "{} is alive", {BV_OBJECT}, {"this"}, nullptr, BR_BOOL},

    {"join", BG_MATH, false, false, "join {} {}", {BV_ANY, BV_ANY}, {"", ""}, nullptr, BR_VALUE},
    {"math", BG_MATH, false, false, "{} {} {}", {BV_NUMBER, BV_CHOICE, BV_NUMBER}, {"1", "+", "1"}, "+|-|*|/|mod", BR_VALUE},
    {"random", BG_MATH, false, false, "random {} to {}", {BV_NUMBER, BV_NUMBER}, {"1", "10"}, nullptr, BR_VALUE},
    {"round", BG_MATH, false, false, "{} of {}", {BV_CHOICE, BV_NUMBER}, {"round", "1.5"}, "round|floor|ceiling|size", BR_VALUE},
    {"length", BG_MATH, false, false, "length of {}", {BV_ANY}, {"hello"}, nullptr, BR_VALUE},
    {"letter", BG_MATH, false, false, "letter {} of {}", {BV_NUMBER, BV_ANY}, {"1", "hello"}, nullptr, BR_VALUE},
    {"clock", BG_MATH, false, false, "seconds played", {}, {}, nullptr, BR_VALUE},

    {"info", BG_DATA, false, false, "{} of {}", {BV_CHOICE, BV_OBJECT}, {"name", "this"},
     "name|class|x position|y position|z position|x size|y size|z size|see-through %|colour number|value|text|health|"
     "number of children", BR_VALUE},
    {"parent", BG_DATA, false, false, "parent of {}", {BV_OBJECT}, {"this"}, nullptr, BR_OBJECT},
    {"child", BG_DATA, false, false, "{} inside {}", {BV_TEXT, BV_OBJECT}, {"Door", "this"}, nullptr, BR_OBJECT},
    {"childnumber", BG_DATA, false, false, "child {} of {}", {BV_NUMBER, BV_OBJECT}, {"1", "this"}, nullptr, BR_OBJECT},
    {"newest", BG_DATA, false, false, "the newest copy", {}, {}, nullptr, BR_OBJECT},
    {"nearestone", BG_DATA, false, false, "the player nearest {}", {BV_OBJECT}, {"this"}, nullptr, BR_OBJECT},
    {"distance", BG_DATA, false, false, "distance from {} to {}", {BV_OBJECT, BV_OBJECT}, {"this", "player"}, nullptr, BR_VALUE},
    {"playername", BG_DATA, false, false, "the player's name", {}, {}, nullptr, BR_VALUE},
    {"playerstat", BG_DATA, false, false, "the player's {}", {BV_TEXT}, {"Points"}, nullptr, BR_VALUE},
    {"said", BG_DATA, false, false, "what was said", {}, {}, nullptr, BR_VALUE},
    {"playercount", BG_DATA, false, false, "number of players", {}, {}, nullptr, BR_VALUE},
    {"randomchild", BG_DATA, false, false, "a random thing in {}", {BV_OBJECT}, {"ServerStorage"}, nullptr, BR_OBJECT},

    // Clones, as in Scratch: a clone runs its scripts' "When I start as a clone"
    // (and its other events), not "When the game starts"
    {"clonestart", BG_CONTROL, true, true, "When I start as a clone", {}, {}, nullptr},
    {"clone", BG_CONTROL, false, false, "Create a clone of {}", {BV_OBJECT}, {"this"}, nullptr},
    {"unclone", BG_CONTROL, false, false, "Delete this clone", {}, {}, nullptr},
    {"isclone", BG_LOGIC, false, false, "I am a clone", {}, {}, nullptr, BR_BOOL},

    // Events reach every script in the place
    {"received", BG_SERVICE, true, true, "When event {} is received", {BV_TEXT}, {"swap map"}, nullptr},
    {"send", BG_SERVICE, false, false, "Send event {} with {}", {BV_TEXT, BV_ANY}, {"swap map", ""}, nullptr},
    {"eventvalue", BG_SERVICE, false, false, "the event's value", {}, {}, nullptr, BR_VALUE},
    // The web: on a server only if it allows it (--web-requests)
    {"webpost", BG_SERVICE, false, false, "Send {} to web page {}", {BV_ANY, BV_TEXT}, {"hello", "https://example.com/"},
     nullptr},
    {"webget", BG_SERVICE, false, false, "web page {}", {BV_TEXT}, {"https://example.com/"}, nullptr, BR_VALUE},
    {"field", BG_SERVICE, false, false, "{} in the JSON {}", {BV_TEXT, BV_ANY}, {"name", ""}, nullptr, BR_VALUE},

    // Things kept out of the world until wanted, and what is kept for players
    {"fetch", BG_STORAGE, false, false, "Put a copy of {} into {}", {BV_OBJECT, BV_OBJECT},
     {"ServerStorage", "Workspace"}, nullptr},
    {"stash", BG_STORAGE, false, false, "Move {} into {}", {BV_OBJECT, BV_OBJECT}, {"this", "ServerStorage"}, nullptr},
    {"empty", BG_STORAGE, false, false, "Remove everything inside {}", {BV_OBJECT}, {"this"}, nullptr},
    {"savestat", BG_STORAGE, false, false, "Save the player's {}", {BV_TEXT}, {"Points"}, nullptr},
    {"loadstat", BG_STORAGE, false, false, "Load the player's saved {}", {BV_TEXT}, {"Points"}, nullptr},
    {"savedata", BG_STORAGE, false, false, "Save for the player {} as {}", {BV_TEXT, BV_ANY}, {"level", "1"}, nullptr},
    {"saved", BG_STORAGE, false, false, "the player's saved {}", {BV_TEXT}, {"level"}, nullptr, BR_VALUE},

    {"forall", BG_PLAYER, false, true, "For every player", {}, {}, nullptr},
    {"tpall", BG_PLAYER, false, false, "Send every player to {}", {BV_OBJECT}, {"this"}, nullptr},
    {"tpxyz", BG_PLAYER, false, false, "Send the player to x {} y {} z {}", {BV_NUMBER, BV_NUMBER, BV_NUMBER},
     {"0", "20", "0"}, nullptr},
    {"giveitem", BG_PLAYER, false, false, "Give the player {}", {BV_OBJECT}, {"ServerStorage"}, nullptr},
    {"takeitem", BG_PLAYER, false, false, "Take {} from the player", {BV_TEXT}, {"Tool"}, nullptr},
    {"givescript", BG_PLAYER, false, false, "Put the script {} in the player", {BV_OBJECT}, {"ServerStorage"}, nullptr},

    {"hint", BG_GAME, false, false, "Show {} at the top for {} s", {BV_ANY, BV_NUMBER}, {"Meteors incoming!", "5"}, nullptr},
};
#define BLOCK_KINDS ((int)(sizeof(blockKinds) / sizeof(blockKinds[0])))

struct Block {
    int kind = 0, id = 0;       // id: tells blocks apart while editing
    std::string values[BLOCK_VALUES];
    std::vector<Block> inner[BLOCK_VALUES];     // a reporter in that box (at most one)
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
    for (int v = 0; v < BLOCK_VALUES; v++)
        if (!b.inner[v].empty()) b.inner[v][0] = blockCopy(b.inner[v][0]);
    return b;
}

static int blockKindNamed(const std::string &id) {
    for (int i = 0; i < BLOCK_KINDS; i++) if (id == blockKinds[i].id) return i;
    return -1;
}

// Can that reporter go in this block's box?
static bool blockFits(int kind, int value, int reporter) {
    const BlockKind &k = blockKinds[kind];
    int reports = blockKinds[reporter].reports, type = k.types[value];
    // (what events and "put back" act on is found once, as the script starts)
    if (!reports || k.event || !strcmp(k.id, "restore")) return false;
    if (type == BV_BOOL) return reports == BR_BOOL;
    if (type == BV_OBJECT) return reports == BR_OBJECT && strcmp(k.id, "clicked");
    if (type == BV_NUMBER || type == BV_TEXT || type == BV_ANY) return reports == BR_VALUE || (type == BV_ANY && reports == BR_BOOL);
    return false;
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

static void blockWriteValue(const Block &b, int v, std::string &out) {
    if (b.inner[v].empty()) { out += blockEscape(b.values[v]); return; }
    const Block &r = b.inner[v][0];
    out += "\\(";
    out += blockKinds[r.kind].id;
    for (int k = 0; k < blockValueCount(r.kind); k++) { out += "\\,"; blockWriteValue(r, k, out); }
    out += "\\)";
}

static void blockWrite(const std::vector<Block> &list, int depth, std::string &out) {
    for (size_t i = 0; i < list.size(); i++) {
        const Block &b = list[i];
        char start[24];
        snprintf(start, sizeof(start), "%d\t", depth);
        out += start;
        out += blockKinds[b.kind].id;
        for (int v = 0; v < blockValueCount(b.kind); v++) { out += "\t"; blockWriteValue(b, v, out); }
        out += "\n";
        blockWrite(b.body, depth + 1, out);
    }
}

// One saved value, from `at` to the \, or \) after it
static bool blockReadValue(const std::string &s, size_t &at, Block &b, int v, int depth) {
    if (s.compare(at, 2, "\\(") != 0) {
        size_t start = at;
        while (at < s.size()) {
            if (s[at] != '\\' || at + 1 >= s.size()) { at++; continue; }
            if (s[at + 1] == ',' || s[at + 1] == ')') break;
            at += 2;
        }
        b.values[v] = blockUnescape(s.substr(start, at - start));
        return true;
    }
    size_t start = at += 2;
    while (at < s.size() && s[at] != '\\') at++;
    int kind = blockKindNamed(s.substr(start, at - start));
    if (kind < 0 || !blockKinds[kind].reports || depth > 20) return false;
    Block r = blockMake(kind);
    for (int k = 0; s.compare(at, 2, "\\,") == 0; k++) {
        at += 2;
        if (k >= blockValueCount(kind) || !blockReadValue(s, at, r, k, depth + 1)) return false;
    }
    if (s.compare(at, 2, "\\)") != 0) return false;
    at += 2;
    b.values[v].clear();
    b.inner[v].push_back(r);
    return true;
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
        if (kind < 0 || blockKinds[kind].reports || depth < 0 || depth >= (int)stack.size() || depth > 30) return false;
        stack.resize(depth + 1);
        Block b = blockMake(kind);
        for (int v = 0; v < blockValueCount(kind) && v + 2 < (int)f.size(); v++) {
            size_t from = 0;
            if (!blockReadValue(f[v + 2], from, b, v, 0) || from != f[v + 2].size()) return false;
        }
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

// ---- what is in each box ----

static std::string blockReporter(const Block &r);

static std::string blockObj(const Block &b, int v) {
    return b.inner[v].empty() ? blockObject(b.values[v]) : blockReporter(b.inner[v][0]);
}
static std::string blockNum(const Block &b, int v) {
    return b.inner[v].empty() ? blockNumber(b.values[v]) : "num(" + blockReporter(b.inner[v][0]) + ")";
}
static std::string blockText(const Block &b, int v) {
    return b.inner[v].empty() ? blockQuote(b.values[v]) : "text(" + blockReporter(b.inner[v][0]) + ")";
}
static std::string blockAny(const Block &b, int v) {
    return b.inner[v].empty() ? blockQuote(b.values[v]) : blockReporter(b.inner[v][0]);
}
static std::string blockBool(const Block &b, int v) {
    return b.inner[v].empty() ? std::string("false") : blockReporter(b.inner[v][0]);
}

static std::string blockReporter(const Block &r) {
    const std::string id = blockKinds[r.kind].id;
    const std::string *v = r.values;
    auto call = [&](const char *name, const std::string &a, const std::string &b = std::string()) {
        return std::string(name) + "(" + a + (b.empty() ? "" : ", " + b) + ")";
    };
    if (id == "var") return call("get", "vars", blockQuote(v[0]));
    if (id == "sharedvar") return call("get", "shared", blockQuote(v[0]));
    if (id == "compare") {
        std::string a = blockAny(r, 0), b = blockAny(r, 2);
        if (v[1] == "=") return call("same", a, b);
        if (v[1] == "not") return "(not " + call("same", a, b) + ")";
        if (v[1] == ">") return call("less", b, a);
        if (v[1] == "<") return call("less", a, b);
        if (v[1] == "at least") return "(not " + call("less", a, b) + ")";
        return "(not " + call("less", b, a) + ")";
    }
    if (id == "and" || id == "or") return "(" + blockBool(r, 0) + " " + id + " " + blockBool(r, 1) + ")";
    if (id == "not") return "(not " + blockBool(r, 0) + ")";
    if (id == "contains") return call("contains", blockAny(r, 0), blockAny(r, 1));
    if (id == "exists") return call("exists", blockObj(r, 0));
    if (id == "near") return call("near", blockObj(r, 1), blockNum(r, 0));
    if (id == "living") return call("alive", blockObj(r, 0));
    if (id == "join") return call("join", blockAny(r, 0), blockAny(r, 1));
    if (id == "math") {
        const char *op = v[1] == "-" ? " - " : v[1] == "*" ? " * " : v[1] == "/" ? " / " : v[1] == "mod" ? " % " : " + ";
        return "num(" + blockNum(r, 0) + op + blockNum(r, 2) + ")";
    }
    if (id == "random") return call("random", blockNum(r, 0), blockNum(r, 1));
    if (id == "round") {
        if (v[0] == "floor") return call("math.floor", blockNum(r, 1));
        if (v[0] == "ceiling") return call("math.ceil", blockNum(r, 1));
        if (v[0] == "size") return call("math.abs", blockNum(r, 1));
        return "math.floor(" + blockNum(r, 1) + " + 0.5)";
    }
    if (id == "length") return "string.len(" + call("text", blockAny(r, 0)) + ")";
    if (id == "letter") return call("letter", blockNum(r, 0), blockAny(r, 1));
    if (id == "clock") return "math.floor(time())";
    if (id == "info") return call("info", blockObj(r, 1), blockQuote(v[0]));
    if (id == "parent") return call("parentof", blockObj(r, 0));
    if (id == "child") return call("childof", blockObj(r, 1), blockText(r, 0));
    if (id == "childnumber") return call("childnumber", blockObj(r, 1), blockNum(r, 0));
    if (id == "newest") return "lastcopy";
    if (id == "nearestone") return call("nearestplayer", blockObj(r, 0));
    if (id == "distance") return call("distance", blockObj(r, 0), blockObj(r, 1));
    if (id == "playername") return "(player and player.Name or \"\")";
    if (id == "playerstat") return call("playerstat", "player", blockText(r, 0));
    if (id == "said") return "(said or \"\")";
    if (id == "playercount") return "#game.Players:GetChildren()";
    if (id == "randomchild") return call("randomchild", blockObj(r, 0));
    if (id == "isclone") return "cloned()";
    if (id == "eventvalue") return "(eventvalue or \"\")";
    if (id == "webget") return call("web", blockText(r, 0));
    if (id == "field") return call("field", blockText(r, 0), blockAny(r, 1));
    if (id == "saved") return "(player and player:LoadString(" + blockText(r, 0) + ") or \"\")";
    return "nil";
}

// ---- the statements ----

static void blockLua(const std::vector<Block> &list, int indent, std::string &out, bool loop);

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

static bool blockIsIf(const std::string &id) {
    return id == "if" || id == "chance" || id == "ifvalue" || id == "ifstat" || id == "ifalive" || id == "ifnear";
}

static void blockOne(const Block &b, int n, std::string &out, bool loop) {
    const std::string id = blockKinds[b.kind].id;
    const std::string *v = b.values;
    // Do something with an object, if it is there
    auto with = [&](int value, const std::string &action) {
        blockLine(out, n, "do local t = " + blockObj(b, value) + " if t then " + action + " end end");
    };
    // The same with two
    auto both = [&](int first, int second, const std::string &action) {
        blockLine(out, n, "do local t, to = " + blockObj(b, first) + ", " + blockObj(b, second) + " if t and to then " +
                          action + " end end");
    };
    auto vector = [&](int from) {
        return "Vector3.new(" + blockNum(b, from) + ", " + blockNum(b, from + 1) + ", " + blockNum(b, from + 2) + ")";
    };
    if (id == "wait") blockLine(out, n, "wait(" + blockNum(b, 0) + ")");
    else if (id == "waitrandom")
        blockLine(out, n, "wait(" + blockNum(b, 0) + " + math.random() * (" + blockNum(b, 1) + " - " + blockNum(b, 0) + "))");
    else if (id == "repeat" || id == "forever" || id == "while" || id == "until") {
        if (id == "repeat") blockLine(out, n, "for i = 1, " + blockNum(b, 0) + " do");
        else if (id == "forever") blockLine(out, n, "while true do");
        else if (id == "while") blockLine(out, n, "while " + blockBool(b, 0) + " do");
        else blockLine(out, n, "while not " + blockBool(b, 0) + " do");
        blockLua(b.body, n + 1, out, true);
        // never runs away with the game
        if (id != "repeat" || b.body.empty()) blockLine(out, n + 1, "wait()");
        blockLine(out, n, "end");
    }
    else if (id == "waituntil") blockLine(out, n, "while not " + blockBool(b, 0) + " do wait(0.1) end");
    // (written so that more may follow them in the same block)
    else if (id == "leave") blockLine(out, n, loop ? "do break end" : "do return end");
    else if (id == "stop") blockLine(out, n, "do return end");
    else if (id == "setvar" || id == "setshared")
        blockLine(out, n, std::string(id == "setvar" ? "vars" : "shared") + "[" + blockQuote(v[0]) + "] = " + blockAny(b, 1));
    else if (id == "changevar" || id == "changeshared") {
        std::string at = std::string(id == "changevar" ? "vars" : "shared") + "[" + blockQuote(v[0]) + "]";
        blockLine(out, n, at + " = num(" + at + ") + " + blockNum(b, 1));
    }
    else if (id == "color") with(0, "t.BrickColor = BrickColor.new(" + blockNumber(v[1]) + ")");
    else if (id == "see") with(0, "t.Transparency = " + blockNum(b, 1) + " / 100");
    else if (id == "solid") with(0, std::string("t.CanCollide = ") + (v[1] == "solid" ? "true" : "false"));
    else if (id == "copy") with(0, "lastcopy = putcopy(copy(t), t.Parent)");
    else if (id == "copyat") with(0, "lastcopy = copyat(t, " + vector(1) + ")");
    else if (id == "copyto") both(0, 1, "lastcopy = copyat(t, position(to))");
    else if (id == "removeafter") with(0, "game:GetService(\"Debris\"):AddItem(t, " + blockNum(b, 1) + ")");
    else if (id == "setprop") with(0, "setprop(t, " + blockQuote(v[1]) + ", " + blockAny(b, 2) + ")");
    else if (id == "effect") with(1, "Instance.new(" + blockQuote(v[0]) + ").Parent = t");
    else if (id == "drop") with(0, "lastcopy = drop(t, " + blockNum(b, 1) + ")");
    else if (id == "give")
        blockLine(out, n, "if player then local s = stat(player, " + blockText(b, 1) + ") s.Value = s.Value + " + blockNum(b, 0) + " end");
    else if (id == "setstat")
        blockLine(out, n, "if player then stat(player, " + blockText(b, 0) + ").Value = " + blockNum(b, 1) + " end");
    else if (id == "restore") {
        char number[16];
        snprintf(number, sizeof(number), "%d", (int)(std::find(blockKept.begin(), blockKept.end(), v[0]) - blockKept.begin()) + 1);
        blockLine(out, n, std::string("restore(") + number + ")");
    }
    else if (id == "daytime") blockLine(out, n, "daytime(" + blockNum(b, 0) + ")");
    else if (id == "chase") with(0, "chase(t, " + blockNum(b, 1) + ")");
    else if (id == "walkto") both(0, 1, "walk(t, position(to))");
    else if (id == "wander")
        with(0, "local r = " + blockNum(b, 1) + " walk(t, position(t) + Vector3.new(math.random() * 2 * r - r, 0, math.random() * 2 * r - r))");
    else if (id == "npcjump") with(0, "local h = humanoidOf(t) if h then h.Jump = true end");
    else if (id == "npcspeed") with(0, "local h = humanoidOf(t) if h then h.WalkSpeed = " + blockNum(b, 1) + " end");
    else if (id == "npchealth") with(0, "local h = humanoidOf(t) if h then h.Health = " + blockNum(b, 1) + " end");
    else if (id == "ray") {
        const char *colour = v[0] == "green" ? "28" : v[0] == "blue" ? "23" : v[0] == "yellow" ? "24" : v[0] == "invisible" ? "nil" : "21";
        blockLine(out, n, "ray(" + blockObj(b, 1) + ", " + blockQuote(v[2]) + ", " + blockNum(b, 3) + ", " + colour +
                          ", function(hit, character, humanoid)");
        blockLine(out, n + 1, "local player = character and game.Players:GetPlayerFromCharacter(character)");
        blockLua(b.body, n + 1, out, false);
        blockLine(out, n, "end)");
    }
    else if (id == "hurthit") blockLine(out, n, "if humanoid then humanoid.Health = humanoid.Health - " + blockNum(b, 0) + " end");
    else if (id == "rain")
        with(1, "rain(t, " + blockNumber(v[0]) + ", " + blockNum(b, 2) + ", " + blockNum(b, 3) + ")");
    else if (id == "remove") with(0, "t:Remove()");
    else if (id == "move") with(0, "moveby(t, " + vector(1) + ")");
    else if (id == "glide") with(0, "glide(t, " + vector(1) + ", " + blockNum(b, 4) + ")");
    else if (id == "movein") with(0, "moveby(t, direction(t, " + blockQuote(v[2]) + ") * " + blockNum(b, 1) + ")");
    else if (id == "glidein") with(0, "glide(t, direction(t, " + blockQuote(v[2]) + ") * " + blockNum(b, 1) + ", " + blockNum(b, 3) + ")");
    else if (id == "moveto") with(0, "moveto(t, " + vector(1) + ")");
    else if (id == "glideto") with(0, "glide(t, " + vector(1) + " - cframe(t).p, " + blockNum(b, 4) + ")");
    else if (id == "movewhere") both(0, 1, "moveto(t, position(to))");
    else if (id == "turn") with(0, "place(t, cframe(t) * CFrame.Angles(0, math.rad(" + blockNum(b, 1) + "), 0))");
    else if (id == "turnon") {
        std::string a = "math.rad(" + blockNum(b, 1) + ")";
        with(0, "place(t, cframe(t) * CFrame.Angles(" + (v[2] == "x" ? a + ", 0, 0" : v[2] == "z" ? "0, 0, " + a : "0, " + a + ", 0") + "))");
    }
    else if (id == "rotation")
        with(0, "place(t, CFrame.new(cframe(t).p) * CFrame.Angles(math.rad(" + blockNum(b, 1) + "), math.rad(" + blockNum(b, 2) +
                "), math.rad(" + blockNum(b, 3) + ")))");
    else if (id == "face") both(0, 1, "face(t, position(to))");
    else if (id == "size") with(0, "if t:IsA(\"BasePart\") then t.Size = " + vector(1) + " end");
    else if (id == "anchor") with(1, std::string("t.Anchored = ") + (v[0] == "Anchor" ? "true" : "false"));
    else if (id == "push") with(0, "t.Velocity = " + vector(1));
    else if (id == "break") with(0, "t:BreakJoints()");
    else if (id == "hurt") blockLine(out, n, "if humanoid then humanoid.Health = humanoid.Health - " + blockNum(b, 0) + " end");
    else if (id == "heal") blockLine(out, n, "if humanoid then humanoid.Health = humanoid.Health + " + blockNum(b, 0) + " end");
    else if (id == "speed") blockLine(out, n, "if humanoid then humanoid.WalkSpeed = " + blockNum(b, 0) + " end");
    else if (id == "clone") with(0, "lastcopy = newclone(t)");
    else if (id == "unclone") blockLine(out, n, "if unclone() then return end");
    else if (id == "send") blockLine(out, n, "send(" + blockText(b, 0) + ", " + blockAny(b, 1) + ", player)");
    else if (id == "webpost") blockLine(out, n, "web(" + blockText(b, 1) + ", " + blockText(b, 0) + ")");
    else if (id == "fetch") both(0, 1, "lastcopy = fetch(t, to)");
    else if (id == "stash") both(0, 1, "stash(t, to)");
    else if (id == "empty") with(0, "empty(t)");
    else if (id == "savestat")
        blockLine(out, n, "if player then local name = " + blockText(b, 0) + " player:SaveNumber(name, stat(player, name).Value) end");
    else if (id == "loadstat")
        blockLine(out, n, "if player then local name = " + blockText(b, 0) + " stat(player, name).Value = player:LoadNumber(name) end");
    else if (id == "savedata")
        blockLine(out, n, "if player then player:SaveString(" + blockText(b, 0) + ", text(" + blockAny(b, 1) + ")) end");
    else if (id == "tpall") with(0, "everyone(t)");
    else if (id == "tpxyz") blockLine(out, n, "if character then character:MoveTo(" + vector(0) + ") end");
    else if (id == "giveitem") with(0, "if player then giveitem(player, t) end");
    else if (id == "takeitem") blockLine(out, n, "if player then takeitem(player, " + blockText(b, 0) + ") end");
    else if (id == "givescript") with(0, "if character then givescript(character, t) end");
    else if (id == "hint") blockLine(out, n, "hint(" + blockText(b, 0) + ", " + blockNum(b, 1) + ")");
    else if (id == "forall") {
        blockLine(out, n, "for _, player in ipairs(game.Players:GetChildren()) do");
        blockLine(out, n + 1, "local character = player.Character");
        blockLine(out, n + 1, "local humanoid = character and character:FindFirstChild(\"Humanoid\")");
        blockLua(b.body, n + 1, out, true);
        blockLine(out, n, "end");
    }
    else if (id == "teleport")
        with(0, "if character then character:MoveTo(position(t) + Vector3.new(0, 5, 0)) end");
    else if (id == "message") blockLine(out, n, "message(" + blockText(b, 0) + ", " + blockNum(b, 1) + ")");
    else if (id == "sound") blockLine(out, n, "sound(" + blockQuote(v[0]) + ")");
    else if (id == "explode") with(0, "explode(position(t), " + blockNum(b, 1) + ")");
    else if (id == "setvalue") with(0, "set(t, " + blockAny(b, 1) + ")");
    else if (id == "addvalue") with(1, "t.Value = t.Value + " + blockNum(b, 0));
    else if (id == "print") blockLine(out, n, "print(" + blockText(b, 0) + ")");
}

// An "If" block, with the "Otherwise" blocks that follow it. `at` is left on the
// last of them.
static void blockIf(const std::vector<Block> &list, size_t &at, int n, std::string &out, bool loop) {
    const Block &b = list[at];
    const std::string id = blockKinds[b.kind].id;
    const std::string *v = b.values;
    int in = n;
    if (id == "if" || id == "elseif") blockLine(out, n, "if " + blockBool(b, 0) + " then");
    else if (id == "chance") blockLine(out, n, "if math.random() * 100 < " + blockNum(b, 0) + " then");
    else if (id == "ifstat")
        blockLine(out, n, "if player and stat(player, " + blockText(b, 0) + ").Value >= " + blockNum(b, 1) + " then");
    else if (id == "ifalive") blockLine(out, n, "if alive(" + blockObj(b, 0) + ") then");
    else if (id == "ifvalue") {
        const char *test = v[1] == "not" ? "~=" : v[1] == "more than" ? ">" : v[1] == "less than" ? "<" : "==";
        blockLine(out, n, "if compare(" + blockObj(b, 0) + ", " + blockAny(b, 2) + ", function(a, b) return a " + test +
                          " b end) then");
    } else if (id == "ifnear") {
        // Inside it, the player blocks act on the one who is near
        in = n + 1;
        blockLine(out, n, "do local t = " + blockObj(b, 1));
        blockLine(out, in, "local close = t and nearest(position(t), " + blockNum(b, 0) + ")");
        blockLine(out, in, "if close then");
        blockLine(out, in + 1, "local player = close");
        blockLine(out, in + 1, "local character = player.Character");
        blockLine(out, in + 1, "local humanoid = character:FindFirstChild(\"Humanoid\")");
    }
    blockLua(b.body, in + 1, out, loop);
    while (at + 1 < list.size()) {
        const Block &next = list[at + 1];
        std::string what = blockKinds[next.kind].id;
        if (what != "elseif" && what != "else") break;
        blockLine(out, in, what == "else" ? std::string("else") : "elseif " + blockBool(next, 0) + " then");
        blockLua(next.body, in + 1, out, loop);
        at++;
        if (what == "else") break;
    }
    blockLine(out, in, "end");
    if (id == "ifnear") blockLine(out, n, "end");
}

static void blockLua(const std::vector<Block> &list, int indent, std::string &out, bool loop) {
    for (size_t i = 0; i < list.size(); i++) {
        if (blockKinds[list[i].kind].event) continue;
        std::string id = blockKinds[list[i].kind].id;
        // ("Otherwise, if" on its own is an "If"; "Otherwise" on its own does nothing)
        if (blockIsIf(id) || id == "elseif") blockIf(list, i, indent, out, loop);
        else if (id != "else") blockOne(list[i], indent, out, loop);
    }
}

// ---- helpers: a script gets only those it calls, each after the ones it uses ----

struct BlockHelper { const char *name, *code; };

static const BlockHelper blockHelpers[] = {
    {"find",
     "local function find(...)\n"
     "  local n = game\n"
     "  for _, name in ipairs({...}) do n = n and n:FindFirstChild(name) end\n"
     "  return n\n"
     "end\n"},
    {"num",
     "local function num(v)\n"
     "  if v == true then return 1 end\n"
     "  v = tonumber(v)\n"
     "  if not v or v ~= v or v > 1e9 or v < -1e9 then return 0 end\n"
     "  return v\n"
     "end\n"},
    {"text",
     "local function text(v)\n"
     "  return string.sub(tostring(v), 1, 1000)\n"
     "end\n"},
    {"get",
     "local function get(from, name)\n"
     "  local v = from[name]\n"
     "  if v == nil then return \"\" end\n"
     "  return v\n"
     "end\n"},
    // Numbers are compared as numbers; text as it is written, so that the codes
    // "0012" and "12" differ
    {"same",
     "local function same(a, b)\n"
     "  if type(a) == \"number\" or type(b) == \"number\" then\n"
     "    local x, y = tonumber(a), tonumber(b)\n"
     "    if x and y then return x == y end\n"
     "  end\n"
     "  return tostring(a) == tostring(b)\n"
     "end\n"},
    {"less",
     "local function less(a, b)\n"
     "  local x, y = tonumber(a), tonumber(b)\n"
     "  if x and y then return x < y end\n"
     "  return tostring(a) < tostring(b)\n"
     "end\n"},
    {"contains",
     "local function contains(a, b)\n"
     "  return string.find(string.lower(tostring(a)), string.lower(tostring(b)), 1, true) ~= nil\n"
     "end\n"},
    {"join",
     "local function join(a, b)\n"
     "  return string.sub(tostring(a) .. tostring(b), 1, 1000)\n"
     "end\n"},
    {"letter",
     "local function letter(n, v)\n"
     "  n = math.floor(n)\n"
     "  if n < 1 then return \"\" end\n"
     "  return string.sub(tostring(v), n, n)\n"
     "end\n"},
    {"random",
     "local function random(a, b)\n"
     "  if a > b then a, b = b, a end\n"
     "  if a == math.floor(a) and b == math.floor(b) then return math.random(a, b) end\n"
     "  return a + math.random() * (b - a)\n"
     "end\n"},
    // Every part of a thing
    {"parts",
     "local function parts(t, list)\n"
     "  list = list or {}\n"
     "  if t:IsA(\"BasePart\") then table.insert(list, t) end\n"
     "  for _, inside in ipairs(t:GetChildren()) do parts(inside, list) end\n"
     "  return list\n"
     "end\n"},
    // A part of a thing that has a place: itself, or a character's torso
    {"body",
     "local function body(t)\n"
     "  if t:IsA(\"BasePart\") then return t end\n"
     "  local found = t:FindFirstChild(\"Torso\") or t:FindFirstChild(\"Head\")\n"
     "  if found then return found end\n"
     "  for _, inside in ipairs(t:GetChildren()) do\n"
     "    if inside:IsA(\"BasePart\") then return inside end\n"
     "  end\n"
     "end\n"},
    {"cframe",
     "local function cframe(t)\n"
     "  local part = body(t) or parts(t)[1]\n"
     "  return part and part.CFrame or CFrame.new(0, 0, 0)\n"
     "end\n"},
    {"position",
     "local function position(t)\n"
     "  return cframe(t).p\n"
     "end\n"},
    // Puts a part, or a whole model keeping its shape, somewhere
    {"place",
     "local function place(t, to)\n"
     "  if t:IsA(\"BasePart\") then t.CFrame = to return end\n"
     "  local from, all, kept = cframe(t), parts(t), {}\n"
     "  for i, part in ipairs(all) do kept[i] = from:toObjectSpace(part.CFrame) end\n"
     "  for i, part in ipairs(all) do part.CFrame = to * kept[i] end\n"
     "end\n"},
    {"moveto",
     "local function moveto(t, at)\n"
     "  local c = cframe(t)\n"
     "  place(t, c + (at - c.p))\n"
     "end\n"},
    {"moveby",
     "local function moveby(t, by)\n"
     "  place(t, cframe(t) + by)\n"
     "end\n"},
    {"direction",
     "local function direction(t, way)\n"
     "  if way == \"up\" then return Vector3.new(0, 1, 0) end\n"
     "  if way == \"down\" then return Vector3.new(0, -1, 0) end\n"
     "  local look = cframe(t).lookVector\n"
     "  local flat = Vector3.new(look.x, 0, look.z)\n"
     "  if flat.magnitude < 0.01 then flat = Vector3.new(0, 0, -1) end\n"
     "  flat = flat.unit\n"
     "  if way == \"back\" then return flat * -1 end\n"
     "  if way == \"right\" then return Vector3.new(-flat.z, 0, flat.x) end\n"
     "  if way == \"left\" then return Vector3.new(flat.z, 0, -flat.x) end\n"
     "  return flat\n"
     "end\n"},
    {"face",
     "local function face(t, to)\n"
     "  local from = cframe(t).p\n"
     "  local at = Vector3.new(to.x, from.y, to.z)\n"
     "  if (at - from).magnitude > 0.01 then place(t, CFrame.new(from, at)) end\n"
     "end\n"},
    {"glide",
     "local function glide(t, by, seconds)\n"
     "  local steps = math.max(1, math.floor(seconds * 30))\n"
     "  for i = 1, steps do moveby(t, by * (1 / steps)) wait() end\n"
     "end\n"},
    {"nearest",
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
     "end\n"},
    {"nearestplayer",
     "local function nearestplayer(t)\n"
     "  local p = t and nearest(position(t), 100000)\n"
     "  return p and p.Character:FindFirstChild(\"Torso\")\n"
     "end\n"},
    {"near",
     "local function near(t, range)\n"
     "  return t ~= nil and nearest(position(t), range) ~= nil\n"
     "end\n"},
    // The humanoid of a character, given the character or one of its parts
    {"humanoidOf",
     "local function humanoidOf(t)\n"
     "  return t:FindFirstChild(\"Humanoid\") or (t.Parent and t.Parent:FindFirstChild(\"Humanoid\"))\n"
     "end\n"},
    {"alive",
     "local function alive(t)\n"
     "  local h = t and humanoidOf(t)\n"
     "  return h ~= nil and h.Health > 0\n"
     "end\n"},
    {"walk",
     "local function walk(t, to)\n"
     "  local h = humanoidOf(t)\n"
     "  if h and h.Health > 0 then h:MoveTo(to) end\n"
     "end\n"},
    {"chase",
     "local function chase(t, seconds)\n"
     "  local left = seconds\n"
     "  while left > 0 and alive(t) do\n"
     "    local p = nearest(position(t), 1000)\n"
     "    if p then walk(t, p.Character.Torso.Position) end\n"
     "    left = left - wait(0.2)\n"
     "  end\n"
     "end\n"},
    {"exists",
     "local function exists(t)\n"
     "  return t ~= nil and t.Parent ~= nil\n"
     "end\n"},
    {"parentof",
     "local function parentof(t)\n"
     "  return t and t.Parent\n"
     "end\n"},
    {"childof",
     "local function childof(t, name)\n"
     "  return t and t:FindFirstChild(name)\n"
     "end\n"},
    {"childnumber",
     "local function childnumber(t, n)\n"
     "  return t and t:GetChildren()[math.floor(n)]\n"
     "end\n"},
    {"distance",
     "local function distance(a, b)\n"
     "  if not a or not b then return 0 end\n"
     "  return (position(a) - position(b)).magnitude\n"
     "end\n"},
    {"info",
     "local function info(t, what)\n"
     "  if not t then return \"\" end\n"
     "  if what == \"name\" then return t.Name end\n"
     "  if what == \"class\" then return t.className end\n"
     "  if what == \"number of children\" then return #t:GetChildren() end\n"
     "  if what == \"health\" then\n"
     "    local h = humanoidOf(t)\n"
     "    return h and h.Health or 0\n"
     "  end\n"
     "  if what == \"value\" or what == \"text\" then\n"
     "    local ok, v = pcall(function() if what == \"value\" then return t.Value end return t.Text end)\n"
     "    if ok and v ~= nil then return v end\n"
     "    return \"\"\n"
     "  end\n"
     "  if what == \"x position\" then return position(t).x end\n"
     "  if what == \"y position\" then return position(t).y end\n"
     "  if what == \"z position\" then return position(t).z end\n"
     "  local part = body(t)\n"
     "  if not part then return 0 end\n"
     "  if what == \"x size\" then return part.Size.x end\n"
     "  if what == \"y size\" then return part.Size.y end\n"
     "  if what == \"z size\" then return part.Size.z end\n"
     "  if what == \"see-through %\" then return part.Transparency * 100 end\n"
     "  return part.BrickColor.Number\n"
     "end\n"},
    {"playerstat",
     "local function playerstat(player, name)\n"
     "  local board = player and player:FindFirstChild(\"leaderstats\")\n"
     "  local value = board and board:FindFirstChild(name)\n"
     "  return value and value.Value or 0\n"
     "end\n"},
    {"compare",
     "local function compare(t, v, test)\n"
     "  if not t then return false end\n"
     "  local a = t.Value\n"
     "  if type(a) == \"number\" then return test(a, tonumber(v) or 0) end\n"
     "  return test(tostring(a), tostring(v))\n"
     "end\n"},
    {"set",
     "local function set(t, v)\n"
     "  if type(t.Value) == \"number\" then t.Value = tonumber(v) or 0\n"
     "  elseif type(t.Value) == \"boolean\" then t.Value = v == true or v == \"true\" or v == \"yes\"\n"
     "  else t.Value = tostring(v) end\n"
     "end\n"},
    {"setprop",
     "local function setprop(t, what, v)\n"
     "  local yes = v == true or v == \"true\" or v == \"yes\" or v == 1 or v == \"1\"\n"
     "  if what == \"name\" then t.Name = tostring(v)\n"
     "  elseif what == \"text\" then t.Text = tostring(v)\n"
     "  elseif what == \"see-through %\" then t.Transparency = (tonumber(v) or 0) / 100\n"
     "  elseif what == \"solid\" then t.CanCollide = yes\n"
     "  else t.Anchored = yes end\n"
     "end\n"},
    // Without its scripts, or a copy of this object would make copies of itself without end
    {"copy",
     "local function copy(t)\n"
     "  local c = t:Clone()\n"
     "  for _, inside in ipairs(c:GetChildren()) do\n"
     "    if inside.className == \"Script\" then inside:Remove() end\n"
     "  end\n"
     "  return c\n"
     "end\n"},
    {"inworld",
     "local function inworld(t)\n"
     "  return t ~= nil and (t == workspace or t:IsDescendantOf(workspace))\n"
     "end\n"},
    {"putcopy",
     "local function putcopy(c, parent)\n"
     "  if not inworld(parent) then parent = workspace end\n"
     "  c.Parent = parent\n"
     "  if not c:IsA(\"BasePart\") then c:MakeJoints() end\n"
     "  return c\n"
     "end\n"},
    {"copyat",
     "local function copyat(t, at)\n"
     "  local c = copy(t)\n"
     "  moveto(c, at)\n"
     "  return putcopy(c, t.Parent)\n"
     "end\n"},
    // Copies stay until a block removes them
    {"drop",
     "local function drop(t, height)\n"
     "  if not t:IsA(\"BasePart\") then return end\n"
     "  local c = copy(t)\n"
     "  c.CFrame = t.CFrame + Vector3.new(0, height, 0)\n"
     "  c.Anchored = false\n"
     "  c.Parent = workspace\n"
     "  c.Velocity = Vector3.new(0, -1, 0)\n"
     "  return c\n"
     "end\n"},
    {"stat",
     "local function stat(player, name)\n"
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
     "end\n"},
    // Clones carry a mark; a script in one, or under one, is a clone's
    {"markedclone",
     "local function markedclone()\n"
     "  local at = this\n"
     "  while at and at ~= game do\n"
     "    if at:FindFirstChild(\"IsClone\") then return at end\n"
     "    at = at.Parent\n"
     "  end\n"
     "end\n"},
    {"cloned",
     "local function cloned()\n"
     "  return markedclone() ~= nil\n"
     "end\n"},
    {"unclone",
     "local function unclone()\n"
     "  local clone = markedclone()\n"
     "  if not clone then return false end\n"
     "  clone:Remove()\n"
     "  return true\n"
     "end\n"},
    // (no more than 200 at once, or clones making clones would never end)
    {"newclone",
     "local function newclone(t)\n"
     "  local alive = {}\n"
     "  for _, c in ipairs(shared.clones or {}) do\n"
     "    if c.Parent then table.insert(alive, c) end\n"
     "  end\n"
     "  shared.clones = alive\n"
     "  if #alive >= 200 then return end\n"
     "  local c = t:Clone()\n"
     "  if not c:FindFirstChild(\"IsClone\") then\n"
     "    local mark = Instance.new(\"BoolValue\")\n"
     "    mark.Name = \"IsClone\"\n"
     "    mark.Parent = c\n"
     "  end\n"
     "  table.insert(alive, c)\n"
     "  return putcopy(c, t.Parent)\n"
     "end\n"},
    // Events: every script's listeners are kept where all scripts see them
    {"listen",
     "local function listen(name, run)\n"
     "  local bus = shared.events or {}\n"
     "  shared.events = bus\n"
     "  bus[name] = bus[name] or {}\n"
     "  table.insert(bus[name], {run = run, from = script})\n"
     "end\n"},
    {"send",
     "local function send(name, value, player)\n"
     "  local list = shared.events and shared.events[name]\n"
     "  if not list then return end\n"
     "  for i = #list, 1, -1 do\n"
     "    -- (a script that has been removed no longer hears)\n"
     "    if not list[i].from:IsDescendantOf(game) then table.remove(list, i) end\n"
     "  end\n"
     "  for _, listener in ipairs(list) do\n"
     "    spawn(function() listener.run(value, player) end)\n"
     "  end\n"
     "end\n"},
    {"web",
     "local function web(url, data)\n"
     "  local id = httpStart(url, data)\n"
     "  if not id then return \"\" end\n"
     "  while true do\n"
     "    local done, ok, body = httpPoll(id)\n"
     "    if done then return ok and body or \"\" end\n"
     "    wait(0.1)\n"
     "  end\n"
     "end\n"},
    {"field",
     "local function field(name, json)\n"
     "  local key = '\"' .. string.gsub(name, \"%W\", \"%%%0\") .. '\"%s*:%s*'\n"
     "  json = tostring(json)\n"
     "  return string.match(json, key .. '\"(.-)\"') or string.match(json, key .. \"([^,}%]%s]+)\") or \"\"\n"
     "end\n"},
    {"fetch",
     "local function fetch(t, to)\n"
     "  local c = t:Clone()\n"
     "  if not c then return end\n"
     "  c.Parent = to\n"
     "  if inworld(to) and not c:IsA(\"BasePart\") then c:MakeJoints() end\n"
     "  return c\n"
     "end\n"},
    {"stash",
     "local function stash(t, to)\n"
     "  t.Parent = to\n"
     "  if inworld(to) and not t:IsA(\"BasePart\") then t:MakeJoints() end\n"
     "end\n"},
    {"empty",
     "local function empty(t)\n"
     "  for _, c in ipairs(t:GetChildren()) do\n"
     "    -- (never the players, nor the camera)\n"
     "    if not c:FindFirstChild(\"Humanoid\") and c.className ~= \"Camera\" and c ~= script then c:Remove() end\n"
     "  end\n"
     "end\n"},
    {"randomchild",
     "local function randomchild(t)\n"
     "  local all = t and t:GetChildren()\n"
     "  if all and #all > 0 then return all[math.random(#all)] end\n"
     "end\n"},
    // Everyone, spread over the top of a part
    {"everyone",
     "local function everyone(t)\n"
     "  local at, size = position(t), Vector3.new(0, 0, 0)\n"
     "  if t:IsA(\"BasePart\") then size = t.Size end\n"
     "  for _, p in ipairs(game.Players:GetChildren()) do\n"
     "    local c = p.Character\n"
     "    if c then\n"
     "      c:MoveTo(at + Vector3.new((math.random() - 0.5) * size.x * 0.7, size.y / 2 + 4,\n"
     "                                (math.random() - 0.5) * size.z * 0.7))\n"
     "    end\n"
     "  end\n"
     "end\n"},
    // A tool, or every tool in a folder
    {"giveitem",
     "local function giveitem(player, item)\n"
     "  local bag = player:FindFirstChild(\"Backpack\")\n"
     "  if not bag then return end\n"
     "  local all = {item}\n"
     "  if item.className ~= \"Tool\" and item.className ~= \"HopperBin\" then all = item:GetChildren() end\n"
     "  for _, t in ipairs(all) do\n"
     "    if t.className == \"Tool\" or t.className == \"HopperBin\" then t:Clone().Parent = bag end\n"
     "  end\n"
     "end\n"},
    {"takeitem",
     "local function takeitem(player, name)\n"
     "  for _, holder in ipairs({player:FindFirstChild(\"Backpack\"), player.Character}) do\n"
     "    local item = holder and holder:FindFirstChild(name)\n"
     "    if item then item:Remove() end\n"
     "  end\n"
     "end\n"},
    {"givescript",
     "local function givescript(character, from)\n"
     "  if from.className ~= \"Script\" then return end\n"
     "  local c = from:Clone()\n"
     "  c.Disabled = false\n"
     "  c.Parent = character\n"
     "end\n"},
    {"hint",
     "local function hint(words, seconds)\n"
     "  local h = Instance.new(\"Hint\")\n"
     "  h.Text = words\n"
     "  h.Parent = workspace\n"
     "  game:GetService(\"Debris\"):AddItem(h, seconds)\n"
     "end\n"},
    {"ray",
     "local function ray(from, aim, range, colour, found)\n"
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
     "end\n"},
    // Drops are moved by the script and look below them with a ray, which costs
    // a phone much less than falling parts would
    {"rain",
     "local function rain(over, colour, seconds, damage)\n"
     "  local clouds = Instance.new(\"Model\")\n"
     "  clouds.Name = \"Rain\"\n"
     "  clouds.Parent = workspace\n"
     "  local x, z, top = 40, 40, 0\n"
     "  if over:IsA(\"BasePart\") then x, z, top = over.Size.x, over.Size.z, over.Size.y / 2 end\n"
     "  local middle = over:IsA(\"BasePart\") and over.Position or Vector3.new(0, 0, 0)\n"
     "  local function fall()\n"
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
     "    spawn(fall)\n"
     "    left = left - wait(0.15)\n"
     "  end\n"
     "  game:GetService(\"Debris\"):AddItem(clouds, 5)\n"
     "end\n"},
    {"daytime",
     "local function daytime(hour)\n"
     "  local light = game:FindFirstChild(\"Lighting\")\n"
     "  if light then light:SetMinutesAfterMidnight(hour * 60) end\n"
     "end\n"},
    {"keep",
     "local kept = {}\n"
     "local function keep(n, t)\n"
     "  if t then kept[n] = {as = t:Clone(), parent = t.Parent, now = t} end\n"
     "end\n"},
    {"restore",
     "local function restore(n)\n"
     "  local k = kept[n]\n"
     "  if not k then return end\n"
     "  local new = k.as:Clone()\n"
     "  if k.now then k.now:Remove() end\n"
     "  k.now = new\n"
     "  new.Parent = k.parent\n"
     "  new:MakeJoints()\n"
     "end\n"},
    {"message",
     "local function message(words, seconds)\n"
     "  local m = Instance.new(\"Message\")\n"
     "  m.Text = words\n"
     "  m.Parent = workspace\n"
     "  game:GetService(\"Debris\"):AddItem(m, seconds)\n"
     "end\n"},
    {"sound",
     "local function sound(name)\n"
     "  local s = Instance.new(\"Sound\")\n"
     "  s.SoundId = \"rbxasset://sounds/\" .. name .. \".wav\"\n"
     "  s.Parent = workspace\n"
     "  s:Play()\n"
     "  game:GetService(\"Debris\"):AddItem(s, 5)\n"
     "end\n"},
    {"explode",
     "local function explode(at, size)\n"
     "  local e = Instance.new(\"Explosion\")\n"
     "  e.Position = at\n"
     "  e.BlastRadius = size\n"
     "  e.Parent = workspace\n"
     "end\n"},
};
#define BLOCK_HELPERS ((int)(sizeof(blockHelpers) / sizeof(blockHelpers[0])))

// Is the function called in this code? (Not a method or a library's of that name.)
static bool blockCalls(const std::string &code, const char *name) {
    std::string call = std::string(name) + "(";
    for (size_t at = code.find(call); at != std::string::npos; at = code.find(call, at + 1)) {
        char before = at ? code[at - 1] : ' ';
        if (!isalnum((unsigned char)before) && before != '_' && before != '.' && before != ':') return true;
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
    std::string code;
    for (size_t i = 0; i < blockKept.size(); i++) {
        char number[16];
        snprintf(number, sizeof(number), "%d", (int)i + 1);
        code += std::string("keep(") + number + ", " + blockObject(blockKept[i]) + ")\n";
    }
    for (size_t i = 0; i < list.size(); i++) {
        const Block &b = list[i];
        const std::string id = blockKinds[b.kind].id;
        if (!blockKinds[b.kind].event) continue;
        code += "\n";
        if (id == "start") {
            code += "if not cloned() then spawn(function()\n  local player, character, humanoid\n";
            blockLua(b.body, 1, code, false);
            code += "end) end\n";
        } else if (id == "clonestart") {
            code += "if cloned() then spawn(function()\n  local player, character, humanoid\n";
            blockLua(b.body, 1, code, false);
            code += "end) end\n";
        } else if (id == "received") {
            code += "listen(" + blockQuote(b.values[0]) + ", function(eventvalue, player)\n"
                    "  local character = player and player.Character\n"
                    "  local humanoid = character and character:FindFirstChild(\"Humanoid\")\n";
            blockLua(b.body, 1, code, false);
            code += "end)\n";
        } else if (id == "every") {
            // (a function of its own, so "stop here" ends this turn only)
            code += "spawn(function()\n  local player, character, humanoid\n  local function turn()\n";
            blockLua(b.body, 2, code, false);
            code += "  end\n  while true do\n    wait(" + blockNum(b, 0) + ")\n    turn()\n  end\nend)\n";
        } else if (id == "touched") {
            // One at a time for each character, or one step would run it many times
            code += "do\n  local busy = {}\n  local t = " + blockObject(b.values[0]) + "\n"
                    "  if t then t.Touched:connect(function(hit)\n"
                    "    local character = hit and hit.Parent\n"
                    "    local humanoid = character and character:FindFirstChild(\"Humanoid\")\n"
                    "    if not humanoid or humanoid.Health <= 0 or busy[character] then return end\n"
                    "    busy[character] = true\n"
                    "    local player = game.Players:GetPlayerFromCharacter(character)\n"
                    "    local function run()\n";
            blockLua(b.body, 3, code, false);
            code += "    end\n    run()\n    wait(0.5)\n    busy[character] = nil\n  end) end\nend\n";
        } else if (id == "joins") {
            code += "do\n  local function joined(player)\n"
                    "    local character = player.Character\n"
                    "    local humanoid = character and character:FindFirstChild(\"Humanoid\")\n";
            blockLua(b.body, 2, code, false);
            code += "  end\n  game.Players.ChildAdded:connect(joined)\n"
                    "  for _, player in ipairs(game.Players:GetChildren()) do spawn(function() joined(player) end) end\n"
                    "end\n";
        } else if (id == "chat") {
            code += "do\n  local function listen(player)\n"
                    "    player.Chatted:connect(function(said)\n"
                    "      local character = player.Character\n"
                    "      local humanoid = character and character:FindFirstChild(\"Humanoid\")\n";
            // (nothing in the box: whatever is said)
            if (!b.inner[0].empty() || !b.values[0].empty())
                code += "      if string.lower(said) ~= string.lower(" + blockText(b, 0) + ") then return end\n";
            blockLua(b.body, 3, code, false);
            code += "    end)\n  end\n  game.Players.ChildAdded:connect(listen)\n"
                    "  for _, player in ipairs(game.Players:GetChildren()) do listen(player) end\n"
                    "end\n";
        } else if (id == "clicked") {
            code += "do\n  local t = " + blockObject(b.values[0]) + "\n"
                    "  if t then t.MouseButton1Click:connect(function()\n"
                    "    local player = t\n"
                    "    while player and player.className ~= \"Player\" do player = player.Parent end\n"
                    "    local character = player and player.Character\n"
                    "    local humanoid = character and character:FindFirstChild(\"Humanoid\")\n";
            blockLua(b.body, 2, code, false);
            code += "  end) end\nend\n";
        }
    }
    // Only the helpers needed: working backwards, as each uses ones before it
    std::string needed = code, helpers;
    std::vector<char> use(BLOCK_HELPERS, 0);
    for (int i = BLOCK_HELPERS - 1; i >= 0; i--) {
        use[i] = blockCalls(needed, blockHelpers[i].name);
        // ("restore" needs the list "keep" fills)
        if (use[i]) needed += blockHelpers[i].code;
    }
    for (int i = 0; i < BLOCK_HELPERS; i++) if (use[i]) helpers += blockHelpers[i].code;
    if (code.find("vars") != std::string::npos) out += "local vars = {}\n";
    if (code.find("lastcopy") != std::string::npos) out += "local lastcopy\n";
    return out + helpers + code;
}

#endif // _EDITOR_BLOCKS_H_
