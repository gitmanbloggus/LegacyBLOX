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

#include <vector>

// Base Node
class Node {
public:
    virtual ~Node() {}
    char name[64];
    char type[32];
    Node* parent;
    std::vector<Node*> children;

    bool locked = false;
    bool anchored = true;
    bool raycastAble = true; // Blockland Specific, ROBLOX Levels will ignore this
    bool canCollide = true;
    bool visible = true;

    void SetParent(Node *newParent)
    {
        parent = newParent;
        newParent->children.push_back(this);
    }
};

// Surface types (RBX::SurfaceType) and face order (RBX::NormalId)
enum SurfaceKind { SURF_SMOOTH = 0, SURF_GLUE, SURF_WELD, SURF_STUDS, SURF_INLET, SURF_SPAWN_OLD,
                   SURF_ROTATE, SURF_ROTATE_V, SURF_ROTATE_P };
enum FaceId { FACE_RIGHT = 0, FACE_TOP, FACE_BACK, FACE_LEFT, FACE_BOTTOM, FACE_FRONT };  // +X +Y +Z -X -Y -Z

// Part shapes: Part.shape tokens, then the wedge classes
enum PartShape { SHAPE_BALL = 0, SHAPE_BLOCK = 1, SHAPE_CYLINDER = 2, SHAPE_WEDGE = 3, SHAPE_CORNERWEDGE = 4 };

// Part
class Part : public Node {
public:
    int color = 194;
    float transparency = 0;
    int shape = SHAPE_BLOCK;
    int partMode = 0; // 0 = ROBLOX, 1 = BlockLand
    vec3 scale = {4, 1.2f, 2};
    CFrame cf = {0,0,0, 1,0,0, 0,1,0, 0,0,1};
    unsigned char surface[6] = {SURF_SMOOTH, SURF_STUDS, SURF_SMOOTH, SURF_SMOOTH, SURF_INLET, SURF_SMOOTH};
    bool simulated = false;     // moved by the physics each frame (not baked into the static world)

    void render() {
        render_cf(cf, scale, color, transparency, shape);
    }
};

// Decal: an image on one face of the parent part
class Decal : public Node {
public:
    int face = FACE_FRONT;
    float transparency = 0;
    char texture[256] = "";
};

// Lighting service. 2008+ places use Ambient/Brightness/TimeOfDay; 2006-2007
// places use the "V9" top/bottom ambient and spot light colours.
class LightingNode : public Node {
public:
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

// SpecialMesh / CylinderMesh / BlockMesh: change how the parent part looks (not how it collides)
enum MeshKind { MESH_HEAD = 0, MESH_TORSO, MESH_WEDGE, MESH_SPHERE, MESH_CYLINDER, MESH_FILE, MESH_BRICK,
                MESH_CYLINDER_Y = 100 };    // CylinderMesh
class Mesh : public Node {
public:
    int meshType = MESH_BRICK;
    vec3 meshScale = {1, 1, 1};
    vec3 offset = {0, 0, 0};
};

// SpawnLocation
class SpawnLocation : public Part {
public:
    int teamColor = 194;            // BrickColor "Medium stone grey"
    bool neutral = true;
    int forcefieldDuration = 10;    // seconds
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

#endif // _NODES_H_

