/*
    Tools (2008+) and HopperBins: each player's Backpack, holding one in the
    hand, and the mouse its scripts listen to. A tap on the world is the mouse's
    click. Included by game.h.

    Solo, and on the server for each player, StarterPack is copied to the
    Backpack with every new character. The toolbar is part of the player's
    screen GUI (guiwire.h), so it works the same online.
*/

#ifndef _GAME_TOOLS_H_
#define _GAME_TOOLS_H_

struct HeldPart { Part *part; LCFrame from; bool anchored, collides; };

struct HeldTool {
    Node *player = nullptr, *tool = nullptr;
    MouseNode *mouse = nullptr;
    std::vector<HeldPart> parts;        // a Tool's, as they are from its Handle
    JointNode *grip = nullptr;          // "RightGrip", which sword scripts look for
    float release = 0;                  // until the click ends
};

static std::vector<HeldTool> gameHeld;

static HeldTool *gameHolding(Node *player) {
    for (size_t i = 0; i < gameHeld.size(); i++) if (gameHeld[i].player == player) return &gameHeld[i];
    return nullptr;
}

// Which of the 2006 building tools a HopperBin is, if any
static int gameBinTool(const Node *n) {
    const HopperNode *h = dynamic_cast<const HopperNode*>(n);
    if (!h) return TOOL_NONE;
    if (h->command == "Hammer" || h->binType == 4) return TOOL_HAMMER;
    if (h->command == "Clone" || h->binType == 3) return TOOL_CLONE;
    if (h->command == "GameTool" || h->command == "Grab" || h->binType == 1 || h->binType == 2) return TOOL_MOVE;
    return TOOL_NONE;
}

static bool gameIsTool(const Node *n) { return !strcmp(n->type, "Tool") || !strcmp(n->type, "HopperBin"); }

static Node *gameCharacterOf(Node *player) {
    PlayerNode *p = dynamic_cast<PlayerNode*>(player);
    return p ? p->character : nullptr;
}

// Put away what a player holds.
static void gameUnequip(Node *player) {
    HeldTool *h = gameHolding(player);
    if (!h) return;
    HeldTool was = *h;
    gameHeld.erase(gameHeld.begin() + (h - &gameHeld[0]));
    if (was.release > 0) {
        fireEvent(was.mouse, EV_BUTTON1_UP, nullptr);
        fireEvent(was.tool, EV_DEACTIVATED, nullptr);
    }
    bool bin = !strcmp(was.tool->type, "HopperBin");
    fireEventWith(was.tool, bin ? EV_DESELECTED : EV_UNEQUIPPED, [](lua_State *) {});
    if (was.grip) setParent(was.grip, nullptr);
    for (size_t i = 0; i < was.parts.size(); i++) {
        was.parts[i].part->held = false;
        was.parts[i].part->anchored = was.parts[i].anchored;
        was.parts[i].part->canCollide = was.parts[i].collides;
    }
    Node *pack = findChildNamed(player, "Backpack");
    if (!bin && pack && was.tool->parent) setParent(was.tool, pack);
}

static void gameEquip(Node *player, Node *tool) {
    gameUnequip(player);
    Node *character = gameCharacterOf(player);
    HumanoidNode *humanoid = character ? dynamic_cast<HumanoidNode*>(findChildOfType(character, "Humanoid")) : nullptr;
    if (!character || !humanoid || humanoid->health <= 0) return;
    HeldTool h;
    h.player = player;
    h.tool = tool;
    h.mouse = new MouseNode;
    snprintf(h.mouse->name, sizeof(h.mouse->name), "Mouse");
    snprintf(h.mouse->type, sizeof(h.mouse->type), "Mouse");
    h.mouse->parent = nullptr;
    if (!strcmp(tool->type, "Tool")) {
        Part *handle = dynamic_cast<Part*>(findChildNamed(tool, "Handle"));
        if (handle) {
            std::vector<Part*> parts;
            physicsCollectParts(tool, parts);
            LCFrame base;
            partToCFrame(handle, base);
            for (size_t i = 0; i < parts.size(); i++) {
                HeldPart p;
                p.part = parts[i];
                LCFrame at;
                partToCFrame(p.part, at);
                p.from = cframeMul(cframeInverse(base), at);
                p.anchored = p.part->anchored;
                p.collides = p.part->canCollide;
                p.part->anchored = true;
                p.part->canCollide = false;
                p.part->held = true;
                h.parts.push_back(p);
            }
        }
        gameHeld.push_back(h);
        setParent(tool, character);
        Node *arm = findChildNamed(character, "Right Arm");
        if (handle && arm) {
            JointNode *grip = new JointNode;
            snprintf(grip->name, sizeof(grip->name), "RightGrip");
            snprintf(grip->type, sizeof(grip->type), "Weld");
            grip->parent = nullptr;
            grip->part0 = arm;
            grip->part1 = handle;
            grip->SetParent(arm);          // not applied: the tool is posed each step
            if (HeldTool *held = gameHolding(player)) held->grip = grip;
        }
        fireEvent(tool, EV_EQUIPPED, h.mouse);
    } else {
        gameHeld.push_back(h);
        fireEvent(tool, EV_SELECTED, h.mouse);
    }
}

// A tap on a toolbar button
static void gameToggleTool(Node *player, Node *tool) {
    HeldTool *h = gameHolding(player);
    if (h && h->tool == tool) gameUnequip(player);
    else if (tool->parent == findChildNamed(player, "Backpack")) gameEquip(player, tool);
}

// StarterPack, copied afresh for a new character
static void gameGiveTools(Node *player) {
    gameUnequip(player);
    Node *pack = findChildNamed(player, "Backpack");
    if (!pack) return;
    while (!pack->children.empty()) setParent(pack->children.back(), nullptr);
    static const char *const from[2] = {"StarterPack", "Hopper"};   // (2006 places have a Hopper)
    for (int k = 0; k < 2; k++) {
        Node *starter = findChildOfType(scripts.game, from[k]);
        for (size_t i = 0; starter && i < starter->children.size(); i++) {
            Node *copy = cloneTree(starter->children[i]);
            copy->parent = nullptr;
            setParent(copy, pack);
        }
    }
}

// Each step: the held tool goes where the hand is, for a character standing at
// `feet`; and a click that was started ends.
static void gamePoseHeld(Node *player, V3 feet, float yaw, float dt) {
    HeldTool *h = gameHolding(player);
    if (!h) return;
    Node *character = gameCharacterOf(player);
    HumanoidNode *humanoid = character ? dynamic_cast<HumanoidNode*>(findChildOfType(character, "Humanoid")) : nullptr;
    // A script took it away, or the character died or is new
    bool bin = !strcmp(h->tool->type, "HopperBin");
    if (!humanoid || humanoid->health <= 0 || h->tool->parent != (bin ? findChildNamed(player, "Backpack") : character)) {
        gameUnequip(player);
        return;
    }
    if (h->release > 0 && (h->release -= dt) <= 0) {
        MouseNode *mouse = h->mouse;
        Node *tool = h->tool;
        fireEvent(mouse, EV_BUTTON1_UP, nullptr);
        fireEventWith(tool, EV_DEACTIVATED, [](lua_State *) {});
        h = gameHolding(player);
        if (!h) return;
    }
    if (h->parts.empty()) return;
    // The hand of an arm held out in front, and the tool's grip in it
    float a = yaw * (float)M_PI / 180.0f, c = cosf(a), s = sinf(a);
    LCFrame hand = cframeIdentity();
    hand.r[0][0] = -c; hand.r[0][2] = -s; hand.r[2][0] = s; hand.r[2][2] = -c;     // as the torso is turned
    const float x = -1.5f, y = 3.5f, z = 1.5f;
    hand.p[0] = feet.x + c * x + s * z; hand.p[1] = feet.y + y; hand.p[2] = feet.z - s * x + c * z;
    ToolNode *t = dynamic_cast<ToolNode*>(h->tool);
    LCFrame grip = cframeIdentity();
    if (t) jointToCFrame(t->grip, grip);
    if (h->tool->loose) {           // a script holds it differently
        std::map<std::string, LooseValue>::const_iterator it;
        const char *names[4] = {"GripPos", "GripRight", "GripUp", "GripForward"};
        for (int i = 0; i < 4; i++) {
            if ((it = h->tool->loose->find(names[i])) == h->tool->loose->end() || it->second.kind != LOOSE_VECTOR3) continue;
            for (int k = 0; k < 3; k++) {
                if (i == 0) grip.p[k] = it->second.v[k];
                else grip.r[k][i - 1] = i == 3 ? -it->second.v[k] : it->second.v[k];
            }
        }
    }
    LCFrame handle = cframeMul(hand, cframeInverse(grip));
    for (size_t i = 0; i < h->parts.size(); i++) {
        Part *p = h->parts[i].part;
        CFrame before = p->cf;
        cframeToPart(cframeMul(handle, h->parts[i].from), p);
        p->velocity.x = p->velocity.y = p->velocity.z = 0;
        if (memcmp(&before, &p->cf, sizeof(CFrame))) markDirty(p, "held");
    }
}

// A click on the world with a tool in hand, along a ray from the camera.
static void gameClickTool(Node *player, V3 from, V3 dir) {
    HeldTool *h = gameHolding(player);
    if (!h || h->release > 0) return;
    Node *character = gameCharacterOf(player);
    // The nearest part along the ray that isn't the player's own
    scriptBoxesAt = -1;
    float best = 1000;
    Part *hit = nullptr;
    const std::vector<ScriptPartBox> &boxes = scriptPartBoxes();
    for (size_t i = 0; i < boxes.size(); i++) {
        Part *p = boxes[i].part;
        if (p->transparency >= 1.0f || (character && gameInside(p, character))) continue;
        CollideShape shape;
        collideShapeFromPart(shape, p, p->cf);
        float d = collideRayShape(shape, from, dir, best);
        if (d >= 0 && d < best) { best = d; hit = p; }
    }
    V3 at = v3add(from, v3mul(dir, best));
    MouseNode *mouse = h->mouse;
    mouse->target = hit;
    // Mouse.Hit: where, facing the way the click went
    LCFrame to = cframeIdentity();
    V3 look = v3norm(dir), right = v3norm(v3cross(look, v3(0, 1, 0))), up = v3cross(right, look);
    float m[12] = {at.x, at.y, at.z, right.x, up.x, -look.x, right.y, up.y, -look.y, right.z, up.z, -look.z};
    memcpy(mouse->hit, m, sizeof(m));
    if (character)
        if (HumanoidNode *hum = dynamic_cast<HumanoidNode*>(findChildOfType(character, "Humanoid"))) {
            hum->target[0] = at.x; hum->target[1] = at.y; hum->target[2] = at.z;
        }
    Node *tool = h->tool;
    h->release = 0.15f;
    fireEvent(mouse, EV_BUTTON1_DOWN, nullptr);
    fireEventWith(tool, EV_ACTIVATED, [](lua_State *) {});
}

// The toolbar: one button for each tool, along the bottom of the screen
static void gameToolbar(Node *player, std::vector<GuiElem> &out) {
    Node *pack = findChildNamed(player, "Backpack");
    HeldTool *h = gameHolding(player);
    std::vector<Node*> tools;
    if (h && strcmp(h->tool->type, "HopperBin")) tools.push_back(h->tool);
    for (size_t i = 0; pack && i < pack->children.size() && tools.size() < 10; i++)
        if (gameIsTool(pack->children[i])) tools.push_back(pack->children[i]);
    if (tools.empty() || out.size() + tools.size() > GUI_MAX_ELEMENTS) return;
    // (kept in the order they were first listed, so equipping doesn't shuffle them)
    std::sort(tools.begin(), tools.end(), [](Node *a, Node *b) {
        int c = strcmp(a->name, b->name);
        return c ? c < 0 : a < b;
    });
    float w = fminf(78.0f, 420.0f / tools.size());
    for (size_t i = 0; i < tools.size(); i++) {
        bool on = h && h->tool == tools[i];
        const HopperNode *bin = dynamic_cast<const HopperNode*>(tools[i]);
        const char *label = bin && !strcmp(bin->name, "HopperBin") && !bin->command.empty() ? bin->command.c_str() : tools[i]->name;
        if (!strcmp(label, "GameTool")) label = "Move";
        GuiElem e = guiBox(-1, (i - tools.size() * 0.5f) * (w + 4), -58, w, 50, label, gameBinTool(tools[i]));
        e.kind = on ? GUI_TOOL_ON : GUI_TOOL;
        e.pos[0] = 0.5f;
        e.pos[2] = 1;
        e.back[0] = on ? 40 : 20; e.back[1] = on ? 110 : 20; e.back[2] = on ? 200 : 20;
        e.back[3] = on ? 220 : 150;
        e.fontSize = 12;
        e.node = tools[i];
        out.push_back(e);
    }
}

#endif // _GAME_TOOLS_H_
