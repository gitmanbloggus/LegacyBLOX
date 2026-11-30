/*
    OpenBLOX nodes
*/

#ifndef _NODES_H_
#define _NODES_H_


void render_cube_transform(float x, float y, float z, float rx, float ry, float rz, float sx, float sy, float sz, int color); 

class vec3 {
    public:
        float x, y, z;
}; typedef vec3 Vector3;
void set_vec3(vec3* vector3, float x, float y, float z) {
    vector3->x = x;
    vector3->y = y;
    vector3->z = z;
}

#include <cmath>

class CFrame {
    public:
        float X,Y,Z,R00,R01,R02,R10,R11,R12,R20,R21,R22;

    vec3 toEulerAngles()
    {
        vec3 ret;
       
        // Extract angles assuming YXZ rotation order
        float sy = -R20;
    
        if (fabs(sy) < 1.0f) // Standard case
        {
            ret.x = atan2(R21, R22) * (180.0 / M_PI);   // Roll
            ret.y = asin(sy)        * (180.0 / M_PI);   // Pitch
            ret.z = atan2(R10, R00) * (180.0 / M_PI);   // Yaw
        }
        else // Gimbal lock case
        {
            ret.x = 0; // Roll is undefined, set to zero
            ret.y = ((sy > 0) ? M_PI / 2 : -M_PI / 2) * (180.0 / M_PI); // ±90 degrees
            ret.z = atan2(-R01, R11)                  * (180.0 / M_PI); // Yaw
        }

        return ret; 
    }

    vec3 position()
    {
        vec3 ret;

        ret.x = X;
        ret.y = Y;
        ret.z = Z;

        return ret;
    }

};
typedef CFrame CoordinateFrame;

void render_cf(CFrame cf, vec3 size, int color, float transparency, int shape);

#include <memory>
#include <vector>
#include <string>
#include <map>

// One property as it was in the place file, kept when the editor loads a place,
// so that saving loses nothing the engine doesn't understand.
struct RawProp {
    std::string name, xml;
};

// A property a script has set that the engine has no field for.
enum LooseKind { LOOSE_NIL, LOOSE_NUMBER, LOOSE_BOOL, LOOSE_STRING, LOOSE_VECTOR3, LOOSE_CFRAME, LOOSE_BRICKCOLOR, LOOSE_INSTANCE };
struct LooseValue {
    int kind = LOOSE_NIL;
    double v[12] = {0};         // a number or vector; a CFrame's position, then rotation rows
    std::string s;
    class Node *object = nullptr;
};

// Base Node
class Node {
public:
    virtual ~Node() {}
    std::shared_ptr<const std::vector<RawProp> > raw;
    std::shared_ptr<std::map<std::string, LooseValue> > loose;
    std::string referent;           // how Ref properties in the file point here
    char name[64];
    char type[32];
    Node* parent;
    std::vector<Node*> children;

    bool locked = false;
    bool anchored = true;
    bool raycastAble = true; // Blockland Specific, ROBLOX Levels will ignore this
    bool canCollide = true;
    bool visible = true;
    signed char scriptKind = -1;    // the script runtime's cached class (see nodeKind in script.h)

    void SetParent(Node *newParent)
    {
        parent = newParent;
        newParent->children.push_back(this);
    }

    // Move to another parent (nullptr: out of the tree), leaving the old
    // parent's child list. Used by scripts (Instance.Parent).
    void Reparent(Node *newParent)
    {
        if (parent) {
            for (size_t i = 0; i < parent->children.size(); i++)
                if (parent->children[i] == this) { parent->children.erase(parent->children.begin() + i); break; }
        }
        parent = nullptr;
        if (newParent) SetParent(newParent);
    }

    // A copy of this object alone (no children, no parent); Clone() adds the children.
    virtual Node *cloneSelf() const { return new Node(*this); }
};

typedef std::vector<std::pair<const Node*, Node*> > CloneMap;
static Node *cloneInto(const Node *n, CloneMap &made) {
    Node *c = n->cloneSelf();
    c->parent = nullptr;
    c->children.clear();
    made.push_back(std::make_pair(n, c));
    for (size_t i = 0; i < n->children.size(); i++) cloneInto(n->children[i], made)->SetParent(c);
    return c;
}
static void cloneRelink(const CloneMap &made);          // below, after the classes that point

// Copy an object and everything under it (Instance:Clone()). References among
// the copied objects point at the copies.
static Node *cloneTree(const Node *n) {
    CloneMap made;
    Node *c = cloneInto(n, made);
    cloneRelink(made);
    return c;
}

// Surface types (RBX::SurfaceType) and face order (RBX::NormalId)
enum SurfaceKind { SURF_SMOOTH = 0, SURF_GLUE, SURF_WELD, SURF_STUDS, SURF_INLET, SURF_SPAWN_OLD,
                   SURF_ROTATE, SURF_ROTATE_V, SURF_ROTATE_P };
enum FaceId { FACE_RIGHT = 0, FACE_TOP, FACE_BACK, FACE_LEFT, FACE_BOTTOM, FACE_FRONT };  // +X +Y +Z -X -Y -Z

// Part shapes: Part.shape tokens, then the wedge classes
enum PartShape { SHAPE_BALL = 0, SHAPE_BLOCK = 1, SHAPE_CYLINDER = 2, SHAPE_WEDGE = 3, SHAPE_CORNERWEDGE = 4 };

// Part
class Part : public Node {
public:
    Node *cloneSelf() const override { return new Part(*this); }
    int color = 194;
    float transparency = 0;
    int shape = SHAPE_BLOCK;
    int partMode = 0; // 0 = ROBLOX, 1 = BlockLand
    vec3 scale = {4, 1.2f, 2};
    CFrame cf = {0,0,0, 1,0,0, 0,1,0, 0,0,1};
    unsigned char surface[6] = {SURF_SMOOTH, SURF_STUDS, SURF_SMOOTH, SURF_SMOOTH, SURF_INLET, SURF_SMOOTH};
    bool simulated = false;     // moved by the physics each frame (not baked into the static world)
    bool scriptDynamic = false; // being changed by scripts: drawn live until they settle
    double scriptChangedAt = 0; // script clock time of the last change
    bool truss = false;         // TrussPart: drawn as a lattice, can be climbed
    int pushed = 0;             // physics steps for which a script's push gives it priority
    bool held = false;          // part of a tool in someone's hand
    vec3 velocity = {0, 0, 0};  // anchored: a conveyor (2006 rivers); else the speed its body starts with

    void render() {
        render_cf(cf, scale, color, transparency, shape);
    }
};

// Decal: an image on one face of the parent part
class Decal : public Node {
public:
    Node *cloneSelf() const override { return new Decal(*this); }
    int face = FACE_FRONT;
    float transparency = 0;
    char texture[256] = "";
};

// Lighting service. 2008+ places use Ambient/Brightness/TimeOfDay; 2006-2007
// places use the "V9" top/bottom ambient and spot light colours.
class LightingNode : public Node {
public:
    Node *cloneSelf() const override { return new LightingNode(*this); }
    float ambient[3] = {0.5f, 0.5f, 0.5f};
    float topAmbient[3] = {0.82f, 0.80f, 0.78f};
    float bottomAmbient[3] = {0.48f, 0.46f, 0.44f};
    float spotLight[3] = {0.75f, 0.75f, 0.75f};
    float brightness = 1.0f;
    float timeOfDay = 14.0f;        // hours
    float latitude = 41.73f;        // GeographicLatitude
    bool v9 = false;                // has the old-style colours only
    bool hasAmbient = false;
};

// SpotLight, PointLight, DirectionalLight: in a part, shining out of one face
enum LightKind { LIGHT_SPOT, LIGHT_POINT, LIGHT_DIRECTIONAL };
class LightNode : public Node {
public:
    Node *cloneSelf() const override { return new LightNode(*this); }
    int kind = LIGHT_SPOT;
    float color[3] = {1, 1, 1};
    float brightness = 1, range = 60, angle = 45;
    int face = 5;               // Front
    bool enabled = true;
};

// SpecialMesh / CylinderMesh / BlockMesh: change how the parent part looks (not how it collides)
enum MeshKind { MESH_HEAD = 0, MESH_TORSO, MESH_WEDGE, MESH_SPHERE, MESH_CYLINDER, MESH_FILE, MESH_BRICK,
                MESH_CYLINDER_Y = 100 };    // CylinderMesh
class Mesh : public Node {
public:
    Node *cloneSelf() const override { return new Mesh(*this); }
    int meshType = MESH_BRICK;
    vec3 meshScale = {1, 1, 1};
    vec3 offset = {0, 0, 0};
};

// SpawnLocation
class SpawnLocation : public Part {
public:
    Node *cloneSelf() const override { return new SpawnLocation(*this); }
    int teamColor = 194;            // BrickColor "Medium stone grey"
    bool neutral = true;
    int forcefieldDuration = 10;    // seconds
};

// HopperBin: a 2006 building tool in StarterPack ("Hammer", "Clone", "GameTool")
class HopperNode : public Node {
public:
    Node *cloneSelf() const override { return new HopperNode(*this); }
    std::string command;
    int binType = 0;            // 0: scripted; 1-4: the building tools
};

// Tool: carried in the Backpack, held in the hand
class ToolNode : public Node {
public:
    Node *cloneSelf() const override { return new ToolNode(*this); }
    // Where the hand is, from the Handle: X Y Z, then the rotation's rows
    float grip[12] = {0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1};
};

// The mouse a held tool's scripts listen to
class MouseNode : public Node {
public:
    Node *cloneSelf() const override { return new MouseNode(*this); }
    float hit[12] = {0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1};
    Node *target = nullptr;
    std::string icon;
};

// Explosion: goes off when it enters Workspace
class ExplosionNode : public Node {
public:
    Node *cloneSelf() const override { return new ExplosionNode(*this); }
    float pos[3] = {0, 0, 0};
    float radius = 4;
    float pressure = 500000;
};

// Shitty world render function, will be slow, but will hopefully work if shit doesn't break.
void renderWorld(Node *world) {
    for (int i = 0; i < world->children.size(); i++) {
        Node* node = world->children[i];
        
        // Attempt Cast.
        Part* part = dynamic_cast<Part*>(node);
        if (part != nullptr) {
            //printf("Render part\n");
            part->render(); // Part exists, render (TODO: Make optimized.)
        }

        renderWorld(node);
    }
}


// Script / LocalScript: Lua source run by the script runtime (CoreEngine/Script)
class ScriptNode : public Node {
public:
    Node *cloneSelf() const override { ScriptNode *s = new ScriptNode(*this); s->started = false; return s; }
    std::string source;
    bool started = false;
    bool disabled = false;
    bool isLocal = false;       // LocalScript
};

// Message (centre of the screen) and Hint (top of the screen)
class TextNode : public Node {
public:
    Node *cloneSelf() const override { return new TextNode(*this); }
    std::string text;
};

// IntValue, NumberValue, StringValue, BoolValue, ObjectValue, ...
enum ValueKind { VALUE_NUMBER, VALUE_STRING, VALUE_BOOL, VALUE_OBJECT, VALUE_VECTOR3, VALUE_BRICKCOLOR };
class ValueNode : public Node {
public:
    Node *cloneSelf() const override { return new ValueNode(*this); }
    int kind = VALUE_NUMBER;
    bool integer = false;       // IntValue rounds
    double number = 0;
    std::string str;
    Node *object = nullptr;
    float vector[3] = {0, 0, 0};
};

// Sound: played by scripts (Sound:Play())
class SoundNode : public Node {
public:
    Node *cloneSelf() const override { return new SoundNode(*this); }
    std::string soundId;
    float volume = 0.5f;
    bool looped = false;
};

// ScreenGui and what it holds (2009+): drawn over the game for its player
enum GuiNodeKind { GUI_SCREEN, GUI_FRAME, GUI_LABEL, GUI_BUTTON, GUI_IMAGE, GUI_IMAGEBUTTON, GUI_TEXTBOX, GUI_BOARD, GUI_TOOL, GUI_TOOL_ON };
enum GuiAlign { GUI_LEFT, GUI_RIGHT, GUI_CENTRE };
class GuiNode : public Node {
public:
    Node *cloneSelf() const override { return new GuiNode(*this); }
    int kind = GUI_FRAME;
    float pos[4] = {0, 0, 0, 0}, size[4] = {0, 0, 0, 0};    // x scale, x offset, y scale, y offset
    float back[3] = {0.64f, 0.64f, 0.65f}, ink[3] = {0.1f, 0.1f, 0.1f};
    float backTransparency = 0, textTransparency = 0;
    int fontSize = 12, align = GUI_CENTRE;                  // pixels
    std::string text, image;
};

// Weld, Snap, Motor: holds two parts together
class JointNode : public Node {
public:
    Node *cloneSelf() const override { return new JointNode(*this); }
    Node *part0 = nullptr, *part1 = nullptr;
    // Where the joint is from each part: X Y Z, then the rotation's rows
    float c0[12] = {0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1}, c1[12] = {0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1};
};

class HumanoidNode : public Node {
public:
    Node *cloneSelf() const override {
        HumanoidNode *h = new HumanoidNode(*this);
        h->walking = h->jump = h->afoot = h->grounded = false;
        return h;
    }
    float health = 100, maxHealth = 100, walkSpeed = 16;
    // Walking, for characters scripts move (Game/npc.h)
    float walkTo[3] = {0, 0, 0}, foot = 3, fall = 0;
    float target[3] = {0, 0, 0};            // TargetPoint: where its player last clicked
    bool walking = false, jump = false, afoot = false, grounded = false;
};

class PlayerNode : public Node {
public:
    Node *cloneSelf() const override { return new PlayerNode(*this); }
    Node *character = nullptr;
    int userId = 1;
    std::map<std::string, std::string> data;   // Player:SaveNumber/SaveString (kept per session for now)
};

static void cloneRelink(const CloneMap &made) {
    std::vector<Node**> refs;
    for (size_t i = 0; i < made.size(); i++) {
        if (JointNode *j = dynamic_cast<JointNode*>(made[i].second)) { refs.push_back(&j->part0); refs.push_back(&j->part1); }
        if (ValueNode *v = dynamic_cast<ValueNode*>(made[i].second))
            if (v->kind == VALUE_OBJECT) refs.push_back(&v->object);
    }
    if (refs.empty()) return;
    std::map<const Node*, Node*> to(made.begin(), made.end());
    for (size_t i = 0; i < refs.size(); i++) {
        std::map<const Node*, Node*>::const_iterator it = to.find(*refs[i]);
        if (it != to.end()) *refs[i] = it->second;
    }
}

#endif // _NODES_H_

