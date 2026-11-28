// Debug: dump the loaded tree (OB_DUMP=path). Used to compare loaders.
#include <stdlib.h>
static void obDumpNode(FILE *o, Node *n, int depth) {
    Part *p = dynamic_cast<Part*>(n);
    fprintf(o, "%d %s", depth, p ? (dynamic_cast<SpawnLocation*>(n) ? "Spawn" : "Part") : "Node");
    if (p) fprintf(o, " sz=%g,%g,%g c=%d sh=%d tr=%g lk=%d an=%d cf=%g,%g,%g,%g,%g,%g,%g,%g,%g,%g,%g,%g",
        p->scale.x, p->scale.y, p->scale.z, p->color, p->shape, p->transparency, p->locked, p->anchored,
        p->cf.X, p->cf.Y, p->cf.Z, p->cf.R00, p->cf.R01, p->cf.R02, p->cf.R10, p->cf.R11, p->cf.R12, p->cf.R20, p->cf.R21, p->cf.R22);
    fprintf(o, " kids=%zu\n", n->children.size());
    for (size_t i = 0; i < n->children.size(); i++) obDumpNode(o, n->children[i], depth + 1);
}
static void obDumpIfAsked(Node *dm) {
    const char *path = getenv("OB_DUMP");
    if (!path || !dm) return;
    FILE *o = fopen(path, "w"); obDumpNode(o, dm, 0); fclose(o);
    exit(0);
}
