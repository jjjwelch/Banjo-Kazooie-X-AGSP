#pragma once
// native_draw.h -- the console's own way of drawing the game's display lists (bk.ini native=1), in place of Fast3D's per-triangle path.
//
// Fast3D's path writes three whole vertices for each triangle (position, texture coordinates, clamp limits, fog and every combiner colour:
// 44 to 80 bytes each) and hands each run of triangles to the driver by itself, which copies them again. Here a vertex is 28 bytes, written once
// however many triangles share it, everything that is the same for a whole draw (texture scale and offset, clamp limits, colours, fog) is a
// constant of the shaders, and a frame's vertices and indices go to the driver in one piece. The draws are noted down while the list is read
// and made at the end (NativeSubmit), or before anything that must come after them: another framebuffer, a copy, a read, a texture that
// changes while a noted draw still needs it, or a draw of Fast3D's own path (what this one doesn't do goes there).
#include <stdint.h>
#include <string.h>

namespace Fast {
struct LoadedVertex;
struct NativeProgram;

struct NativeVtx {
    float x, y, z, w, u, v;
    uint32_t c; // shade r g b, and its alpha or the fog's factor
};
static_assert(sizeof(NativeVtx) == 28);

// all that a draw depends on; two draws one after the other with the same are one draw. Compared as bytes: no gaps
struct NativeState {
    NativeProgram* prg;
    uint32_t tex[2];
    uint8_t texMode[2]; // filter (bit 4), cms (bits 0-1), cmt (bits 2-3)
    uint8_t depth;      // 1 test, 2 write, 4 decal
    uint8_t blend;      // 1 blend, 2 the picture is upside down (y negated)
    int16_t vp[4], sc[4];
    float st[2][4];     // texture coordinate = (u, v) * xy + zw
    float cl[2][4];     // its limits: least s t, most s t
    float in[4][4];     // the combiner's constant colours
    float fog[4];
    float gray[4];
};
static_assert(sizeof(NativeState) == 4 + 8 + 4 + 16 + 32 + 32 + 64 + 16 + 16);

struct NativeDraw {
    static constexpr uint32_t kMaxVerts = 60000, kMaxIndices = 3 * 24000;
    NativeVtx* verts;
    uint16_t* idx;
    uint32_t nv, ni;
    uint32_t gen;  // of the buffer the vertices are in: a vertex whose `ngen` is another isn't in it yet
    int on;        // -1: bk.ini not read yet
    uint32_t cullFront, cullBack; // the microcode's geometry mode bits
};
extern NativeDraw gNat;

void NativeInit();                          // reads bk.ini, once
void NativeSetState(const NativeState& s);  // the triangles after this are drawn so
void NativeSubmit();                        // make the draws noted so far
void NativeRoom();                          // the buffer is full: submit, and go on in the same state

// what a triangle's state asks of the program besides the combiner's own id: what each input is (NK_*, two bits for input j's rgb at 4 * j and
// two for its alpha above them), and whether the fog's factor is the vertex's (NK_FOG). null: this combiner needs Fast3D's path. A set not met
// before gets the program that takes its 0s and 1s as constants, if that is there (`kinds` comes back as the program's), and its own from the
// next start on: no compile in the middle of play
enum : unsigned { NK_CONST = 0, NK_SHADE = 1, NK_ZERO = 2, NK_ONE = 3, NK_FOG = 1u << 16 };
NativeProgram* NativeProgramFor(struct ShaderProgram* prg, unsigned& kinds);
} // namespace Fast
