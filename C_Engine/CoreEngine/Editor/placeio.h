/*
    Saving places (XML .rbxl) for the editor.

    A place loaded with xsKeepProperties keeps the text of every property. On
    saving, the properties the editor can change are written from the objects;
    everything else goes back out as it came in, so nothing is lost. Objects
    made in the editor get a full set of the usual properties.
*/

#ifndef _PLACEIO_H_
#define _PLACEIO_H_

#include <map>
#include <set>
#include <stdio.h>
#include <string.h>
#include <string>

// Properties changed in the editor that are written from the object (the rest
// of a loaded object's properties go back out as they came in)
static std::set<std::pair<const Node*, std::string> > placeEdited;
static std::string placeOther(Node *n, const std::string &name);        // classes.h
static void placeNewNames(Node *n, std::vector<std::string> &names);

struct PlaceWriter {
    FILE *f;
    int nextReferent = 0;
    std::set<std::string> used;         // referents taken
};

static std::string placeText(const std::string &s) {
    std::string r;
    xs_escape(r, s);
    return r;
}

static std::string placeWhole(long v) {     // (old Android C++ has no std::to_string)
    char buf[24];
    snprintf(buf, sizeof(buf), "%ld", v);
    return buf;
}

static std::string placeNumber(float v) {
    char buf[32];
    snprintf(buf, sizeof(buf), "%.9g", v);      // exactly a float
    return buf;
}

static std::string placeProp(const char *type, const std::string &name, const std::string &value) {
    return "<" + std::string(type) + " name=\"" + placeText(name) + "\">" + value + "</" + type + ">";
}

static std::string placeVector(const std::string &name, const vec3 &v) {
    return placeProp("Vector3", name, "<X>" + placeNumber(v.x) + "</X><Y>" + placeNumber(v.y) + "</Y><Z>" + placeNumber(v.z) + "</Z>");
}

static std::string placeCFrame(const std::string &name, const CFrame &cf) {
    static const char *parts[12] = {"X", "Y", "Z", "R00", "R01", "R02", "R10", "R11", "R12", "R20", "R21", "R22"};
    const float *v = &cf.X;
    std::string s;
    for (int i = 0; i < 12; i++) s += std::string("<") + parts[i] + ">" + placeNumber(v[i]) + "</" + parts[i] + ">";
    return placeProp("CoordinateFrame", name, s);
}

static const char *const placeSurfaces[6] = {"RightSurface", "TopSurface", "BackSurface", "LeftSurface", "BottomSurface",
                                             "FrontSurface"};

// What each object is called in the file being written
static std::map<const Node*, std::string> placeReferents;

static void placeName(PlaceWriter &w, Node *n) {
    std::string referent = n->referent;
    // A copy carries its original's referent: give it its own
    if (referent.empty() || w.used.count(referent)) {
        do referent = "LB" + placeWhole(w.nextReferent++);
        while (w.used.count(referent));
    }
    w.used.insert(referent);
    placeReferents[n] = referent;
    for (size_t i = 0; i < n->children.size(); i++) placeName(w, n->children[i]);
}

// A reference is written as the target is called now (a copied weld's parts are
// the copies); one to nothing that is saved stays as the file had it.
static std::string placeRef(const std::string &name, const Node *target) {
    std::map<const Node*, std::string>::const_iterator it = placeReferents.find(target);
    return it == placeReferents.end() ? std::string() : placeProp("Ref", name, placeText(it->second));
}

// The property written from the object, or empty to keep what the file had.
static std::string placeCurrent(Node *n, const std::string &name) {
    // (a name or script text left alone goes out exactly as it came, whatever
    // characters it holds)
    if (name == "Name") {
        if (n->raw && !placeEdited.count(std::make_pair((const Node*)n, name))) return std::string();
        return placeProp("string", name, placeText(n->name));
    }
    if (Part *p = dynamic_cast<Part*>(n)) {
        if (name == "size") return placeVector(name, p->scale);
        if (name == "CFrame" || name == "CoordinateFrame") return placeCFrame(name, p->cf);
        if (name == "Velocity") return placeVector(name, p->velocity);
        if (name == "BrickColor") return placeProp("int", name, placeWhole(p->color));
        if (name == "shape") return placeProp("token", name, placeWhole(p->shape));
        if (name == "Locked") return placeProp("bool", name, p->locked ? "true" : "false");
        if (name == "Anchored") return placeProp("bool", name, p->anchored ? "true" : "false");
        if (name == "CanCollide") return placeProp("bool", name, p->canCollide ? "true" : "false");
        if (name == "Transparency") return placeProp("float", name, placeNumber(p->transparency));
        for (int i = 0; i < 6; i++)
            if (name == placeSurfaces[i]) return placeProp("token", name, placeWhole(p->surface[i]));
    }
    if (JointNode *j = dynamic_cast<JointNode*>(n))
        if (name == "Part0" || name == "Part1") return placeRef(name, name[4] == '0' ? j->part0 : j->part1);
    if (ValueNode *v = dynamic_cast<ValueNode*>(n))
        if (v->kind == VALUE_OBJECT && name == "Value") return placeRef(name, v->object);
    std::string other = placeOther(n, name);
    if (!other.empty()) return other;
    if (ScriptNode *s = dynamic_cast<ScriptNode*>(n))
        if (name == "Source" && (!n->raw || placeEdited.count(std::make_pair((const Node*)n, name))))
            return placeProp("ProtectedString", name, placeText(s->source));
    return std::string();
}

// The properties a new object of this kind is written with.
static std::vector<std::string> placeNewProperties(Node *n) {
    std::vector<std::string> names(1, "Name");
    if (Part *p = dynamic_cast<Part*>(n)) {
        const char *always[] = {"Anchored", "BrickColor", "CFrame", "CanCollide", "Locked", "Transparency", "Velocity", "size"};
        for (size_t i = 0; i < sizeof(always) / sizeof(always[0]); i++) names.push_back(always[i]);
        for (int i = 0; i < 6; i++) names.push_back(placeSurfaces[i]);
        if (p->shape <= SHAPE_CYLINDER) names.push_back("shape");
    }
    if (dynamic_cast<ScriptNode*>(n)) { names.push_back("Disabled"); names.push_back("Source"); }
    if (dynamic_cast<TextNode*>(n)) names.push_back("Text");
    placeNewNames(n, names);
    return names;
}

static void placeItem(PlaceWriter &w, Node *n, int depth) {
    std::string pad(depth, '\t'), referent = placeReferents[n];
    fprintf(w.f, "%s<Item class=\"%s\" referent=\"%s\">\n%s\t<Properties>\n", pad.c_str(), placeText(n->type).c_str(),
            placeText(referent).c_str(), pad.c_str());
    if (n->raw) {
        for (size_t i = 0; i < n->raw->size(); i++) {
            const RawProp &r = (*n->raw)[i];
            std::string now = placeCurrent(n, r.name);
            fprintf(w.f, "%s\t\t%s\n", pad.c_str(), now.empty() ? r.xml.c_str() : now.c_str());
        }
        // Changed properties the file didn't have
        for (std::set<std::pair<const Node*, std::string> >::const_iterator e = placeEdited.lower_bound(std::make_pair((const Node*)n, std::string()));
             e != placeEdited.end() && e->first == n; ++e) {
            bool had = false;
            for (size_t i = 0; i < n->raw->size() && !had; i++) had = (*n->raw)[i].name == e->second;
            if (!had) fprintf(w.f, "%s\t\t%s\n", pad.c_str(), placeCurrent(n, e->second).c_str());
        }
    } else {
        std::vector<std::string> names = placeNewProperties(n);
        for (size_t i = 0; i < names.size(); i++)
            fprintf(w.f, "%s\t\t%s\n", pad.c_str(), placeCurrent(n, names[i]).c_str());
    }
    fprintf(w.f, "%s\t</Properties>\n", pad.c_str());
    for (size_t i = 0; i < n->children.size(); i++) placeItem(w, n->children[i], depth + 1);
    fprintf(w.f, "%s</Item>\n", pad.c_str());
}

// Write the data model to path, replacing it only once the whole file is written.
static bool placeSave(Node *dataModel, const std::string &path) {
    std::string temporary = path + ".saving";
    FILE *f = fopen(temporary.c_str(), "wb");
    if (!f) return false;
    PlaceWriter w;
    w.f = f;
    fprintf(f, "<roblox xmlns:xmime=\"http://www.w3.org/2005/05/xmlmime\" "
               "xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\" "
               "xsi:noNamespaceSchemaLocation=\"http://www.roblox.com/roblox.xsd\" version=\"4\">\n"
               "\t<External>null</External>\n\t<External>nil</External>\n");
    placeReferents.clear();
    for (size_t i = 0; i < dataModel->children.size(); i++) placeName(w, dataModel->children[i]);
    for (size_t i = 0; i < dataModel->children.size(); i++) placeItem(w, dataModel->children[i], 1);
    placeReferents.clear();
    fprintf(f, "</roblox>\n");
    bool ok = !ferror(f);
    ok = fclose(f) == 0 && ok;
    if (ok) ok = rename(temporary.c_str(), path.c_str()) == 0;
    if (!ok) remove(temporary.c_str());
    return ok;
}

#endif // _PLACEIO_H_
