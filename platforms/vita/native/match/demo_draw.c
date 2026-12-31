#include "gx_decoder.h"
#include "notice.h"
#include "texture_decoder.h"
#include <arm_neon.h>
#include <melee/cm/camera.h>
#include <melee/cm/types.h>
#include <melee/ft/fighter.h>
#include <melee/ft/ftdata.h>
#include <melee/ft/ftcommon.h>
#include <melee/ft/ftlib.h>
#include <melee/ft/ftparts.h>
#include <melee/ft/types.h>
#ifdef STOCK_CALLBACKS
#include <melee/ef/forward.h>
#include <melee/gm/gmscene.h>
#include <melee/gm/gmvs.h>
#include <melee/gm/gmresultplayer.h>
#include <melee/gm/types.h>
#include <melee/ft/ftdevice.h>
#include <melee/if/if_2F6E.h>
#include <melee/if/ifall.h>
#include <melee/if/ifstatus.h>
#include <melee/if/ifmagnify.h>
#include <melee/if/ifnametag.h>
#include <melee/lb/lb_00B0.h>
#include <melee/if/types.h>
#include <melee/it/kinds/itlinkhookshot.h>
#include <melee/it/types.h>
#include <sysdolphin/baselib/displayfunc.h>
#endif
#include <melee/gr/grdatfiles.h>
#include <melee/gr/grcastle.h>
#include <melee/gr/grizumi.h>
#include <melee/gr/grpstadium.h>
#include <melee/gr/ground.h>
#include <melee/gr/types.h>
#include <melee/it/forward.h>
#include <melee/lb/forward.h>
#include <melee/lb/lb_00F9.h>
#include <melee/lb/lbarchive.h>
#include <melee/gm/gm_1601.h>
#include <melee/pl/player.h>
#include <melee/sc/types.h>
#include <sysdolphin/baselib/cobj.h>
#include <sysdolphin/baselib/wobj.h>
#include <melee/mp/mplib.h>
#include <melee/mp/types.h>
#include <sysdolphin/baselib/aobj.h>
#include <sysdolphin/baselib/archive.h>
#include <sysdolphin/baselib/dobj.h>
#include <sysdolphin/baselib/fog.h>
#include <sysdolphin/baselib/gobj.h>
#include <sysdolphin/baselib/sobjlib.h>
#include <sysdolphin/baselib/gobjplink.h>
#include <sysdolphin/baselib/jobj.h>
#include <sysdolphin/baselib/lobj.h>
#include <sysdolphin/baselib/mobj.h>
#include <sysdolphin/baselib/mtx.h>
#include <sysdolphin/baselib/pobj.h>
#include <sysdolphin/baselib/particle.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#ifdef MANUAL_VS_HARDWARE
#include <psp2/kernel/cpu.h>
#include <psp2/kernel/threadmgr.h>
#endif
#include <sysdolphin/baselib/tobj.h>
#include <dolphin/os.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <vita2d.h>

#define CHECK(x) do { if (!(x)) OSPanic(__FILE__, __LINE__, #x); } while (0)
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

extern vita2d_texture* demo_texture(HSD_TObjDesc*);
extern vita2d_texture* demo_inverse_ia4(HSD_TObjDesc*);
extern vita2d_texture* demo_fire_mask(HSD_TObjDesc*);
extern vita2d_texture* demo_hud_intensity(HSD_TObj*);
extern void demo_hud_blend(const float*, const vita2d_texture_vertex*, unsigned, vita2d_texture*, GXColor, u8);
extern void demo_submit(const float*, const void*, unsigned, vita2d_texture*, GXColor, bool, bool);
extern void demo_indexed(const float*, const void*, unsigned, vita2d_texture*, GXColor, bool, bool, const u16*, struct IndexedRun*);
extern void demo_points(const float*, const void*, unsigned, unsigned);
extern void demo_intensity_ramp(const float*, const void*, unsigned, HSD_TObj*, u8);
extern void demo_layer(const float*, const void*, unsigned, vita2d_texture*, unsigned, u8);
extern void demo_cutout(const float*, const void*, unsigned, vita2d_texture*, const vita2d_color_vertex*);
#ifdef VITA_STADIUM_FAST
extern void demo_stage_tinted(const float*, const vita2d_texture_vertex*, unsigned, vita2d_texture*,
                              GXColor, const vita2d_color_vertex*, u8, const HSD_TObj*, const vita2d_color_vertex*);
#endif
extern void demo_additive_jet(const float*, const void*, unsigned, vita2d_texture*, const vita2d_color_vertex*);
extern HSD_AnimJoint* vita_demo_tracks(UnkArchiveStruct*, int, unsigned, unsigned);
extern HSD_TexAnim* vita_water_tracks(UnkArchiveStruct*, int);
extern HSD_TexAnim* vita_stock_tracks(HSD_Archive*, SceneDesc*, DynamicModelDesc**);
extern HSD_MatAnimJoint* vita_stadium_tracks(UnkArchiveStruct*, int, unsigned, unsigned);
extern HSD_Particle* hsd_804D0908[16];
extern void vita_particle_colors(HSD_Particle*, GXColor*, GXColor*);
extern void demo_sprite(const float*, const vita2d_texture_vertex*, unsigned, vita2d_texture*, bool, GXColor);
extern s16 grGb_803E4048[][2];
extern HSD_Joint* vita_item_model(int kind, HSD_Archive** archive);
extern void demo_emboss(const float*, const vita2d_texture_vertex*, const void*, unsigned,
                        vita2d_texture*, GXColor);
extern int draw_overlay(uint64_t now);
extern void reset_overlay(void);

// The archive loader relocates pointers. Leave shared display descriptors untouched.
static float number(float value)
{
    u32 bits;
    memcpy(&bits, &value, 4);
    bits = __builtin_bswap32(bits);
    memcpy(&value, &bits, 4);
    return value;
}

static Vec3 vector(Vec3 v)
{
    return (Vec3){number(v.x), number(v.y), number(v.z)};
}

static inline Vec3 unit(Vec3 v)
{
    float length2 = v.x*v.x + v.y*v.y + v.z*v.z;
    if (!(length2 > 1e-16f) || !isfinite(length2)) return (Vec3){0};
    float k = 1.f / sqrtf(length2);
    return (Vec3){v.x*k, v.y*k, v.z*k};
}

static inline Vec3 direction(Mtx matrix, const float v[3])
{
    return unit((Vec3){
        matrix[0][0]*v[0] + matrix[0][1]*v[1] + matrix[0][2]*v[2],
        matrix[1][0]*v[0] + matrix[1][1]*v[1] + matrix[1][2]*v[2],
        matrix[2][0]*v[0] + matrix[2][1]*v[1] + matrix[2][2]*v[2]});
}

static float dot(Vec3 a, Vec3 b)
{
    return a.x*b.x + a.y*b.y + a.z*b.z;
}

static HSD_LObj* diffuse_light(void)
{
    HSD_GObj* object = menu_active == ResultsPanel ? HSD_GObjGXLinkHead[0] : Ground_801C498C();
    if (menu_active == ResultsPanel)
        while (object && object->classifier != 0xB) object = object->next_gx;
    HSD_LObj* selected = NULL;
    for (HSD_LObj* l = object ? object->hsd_obj : NULL; l; l = l->next) {
        if ((l->flags & (LOBJ_HIDDEN | LOBJ_DIFFUSE)) != LOBJ_DIFFUSE ||
            (l->flags & LOBJ_TYPE_MASK) == LOBJ_AMBIENT || !l->position) continue;
        if (!selected || l->priority < selected->priority) selected = l;
    }
    return selected;
}

static Vec3 toward_light(HSD_LObj* light, Vec3 world)
{
    Vec3 position = light->position->pos;
    if ((light->flags & LOBJ_TYPE_MASK) == LOBJ_INFINITE)
        world = light->interest ? light->interest->pos : (Vec3){0};
    return unit((Vec3){position.x-world.x, position.y-world.y, position.z-world.z});
}

typedef struct {
    Vec3 position;
    Vec3 color;
    float falloff; // Shared with the shader: negative for linear, positive for quadratic.
    bool infinite;
    float distance;
} PointLight;

static PointLight points[8];
static unsigned light_count;
#ifdef VITA_REGULAR_ENDING
static const PointLight* ending_spot;
static Vec3 spot_axis;
static float spot_cos;
#endif
static GXColor ambient;

static void setup_lighting_from(HSD_GObj* object);

static void setup_lighting(bool fighters)
{
    HSD_GObj* object;
    if (menu_active == ResultsPanel || menu_active == ClassicPanel) {
        object = HSD_GObjGXLinkHead[0];
        while (object && object->classifier != 0xB) object = object->next_gx;
    } else if (fighters) {
        // ftCo_8009F4A4 registers map_plit on GX link 4 before the fighter pass.
        object = HSD_GObjPLinkHead[HSD_GOBJ_PLINK_LIGHT];
        while (object && object->classifier != 12) object = object->next;
    } else {
        object = Ground_801C498C();
    }
    setup_lighting_from(object);
    if (fighters && menu_active != ResultsPanel && menu_active != ClassicPanel &&
        stage_info.grkind == Gr_Kind_PStadium) CHECK(light_count == 2);
}

static void setup_lighting_from(HSD_GObj* object)
{
    CHECK(object);
    light_count = 0;
#ifdef VITA_REGULAR_ENDING
    ending_spot = NULL;
#endif
    ambient = (GXColor){0};
    for (HSD_LObj* l = object->hsd_obj; l; l = l->next) {
        if ((l->flags & (LOBJ_HIDDEN | LOBJ_DIFFUSE)) != LOBJ_DIFFUSE) continue;
        if ((l->flags & LOBJ_TYPE_MASK) == LOBJ_AMBIENT) {
            ambient = l->color;
            continue;
        }
        CHECK(l->position && light_count < COUNT(points));
        Vec3 color = {l->color.r, l->color.g, l->color.b};
        if ((l->flags & LOBJ_TYPE_MASK) == LOBJ_INFINITE) {
            Vec3 dir = toward_light(l, (Vec3){0});
            points[light_count++] = (PointLight){dir, color, 0, true, sqrtf(dot(dir, dir))};
            continue;
        }
#ifdef VITA_REGULAR_ENDING
        if ((l->flags & LOBJ_TYPE_MASK) == LOBJ_SPOT) {
            const HSD_LightSpot* s = &l->u.spot;
            CHECK(menu_active == ClassicPanel && !ending_spot && l->interest &&
                  s->spot_func == GX_SP_COS2 && s->dist_func == GX_DA_STEEP &&
                  s->cutoff > 0 && s->cutoff <= 90 && s->ref_dist > 0 &&
                  s->ref_br > 0 && s->ref_br <= 1);
            ending_spot = &points[light_count];
            spot_axis = toward_light(l, l->interest->pos);
            spot_cos = cosf(s->cutoff * 0.017453292f);
            float falloff = (1 - s->ref_br) / (s->ref_br * s->ref_dist * s->ref_dist);
            points[light_count++] = (PointLight){l->position->pos, color, falloff, false, 0};
            continue;
        }
#endif
        CHECK((l->flags & LOBJ_TYPE_MASK) == LOBJ_POINT);
        bool linear = l->u.point.dist_func == GX_DA_GENTLE;
        CHECK(linear || l->u.point.dist_func == GX_DA_STEEP);
        float d = l->u.point.ref_dist, b = l->u.point.ref_br;
        CHECK(d > 0 && b > 0 && b <= 1);
        float falloff = linear ? -(1-b)/(b*d) : (1-b)/(b*d*d);
        points[light_count++] = (PointLight){l->position->pos, color, falloff, false, 0};
    }
    CHECK(light_count);
}

static Vec3 ambient_color(GXColor a)
{
    return (Vec3){a.r * ambient.r / 255.f, a.g * ambient.g / 255.f, a.b * ambient.b / 255.f};
}

static inline Vec3 lit_rgb(Vec3 a, Vec3 v, Vec3 normal)
{
    float r = a.x, g = a.y, b = a.z;
    for (unsigned i = 0; i < light_count; ++i) {
        PointLight* l = &points[i];
        Vec3 delta = l->infinite ? l->position :
            (Vec3){l->position.x-v.x, l->position.y-v.y, l->position.z-v.z};
        float cosine = dot(normal, delta);
        if (cosine <= 0) continue;
        float divisor = l->distance;
        if (!l->infinite) {
            float d2 = dot(delta, delta);
            float d = sqrtf(d2);
#ifdef VITA_REGULAR_ENDING
            if (l == ending_spot) {
                float c = dot(spot_axis, delta) / d;
                if (c <= spot_cos) continue;
                cosine *= c * (c - spot_cos) / (1 - spot_cos);
            }
#endif
            divisor = d * (1 + l->falloff * (l->falloff < 0 ? -d : d2));
        }
        float k = cosine / divisor;
        r += k*l->color.x;
        g += k*l->color.y;
        b += k*l->color.z;
    }
    return (Vec3){r < 255 ? r : 255, g < 255 ? g : 255, b < 255 ? b : 255};
}

static inline unsigned modulate_rgb(Vec3 rgb, GXColor base)
{
    return RGBA8((unsigned)(base.r*rgb.x/255), (unsigned)(base.g*rgb.y/255),
                 (unsigned)(base.b*rgb.z/255), base.a);
}

static unsigned illumination(Vec3 a, Vec3 v, Vec3 normal, GXColor base)
{
    return modulate_rgb(lit_rgb(a, v, normal), base);
}

typedef struct {
    HSD_Joint* desc;
    HSD_JObj* pose;
    Mtx world, skin;
} Bone;

typedef struct {
    MtxPtr source;
    float weight;
} FighterInfluence;

typedef struct {
    unsigned count, end[10];
    FighterInfluence terms[];
} FighterPalette;

typedef struct {
    HSD_TObj layer[2];
    vita2d_texture* detail;
} Water;

#ifdef VITA_STADIUM_FAST
struct RigidBox {
    float lo[3], hi[3];
    bool valid;
};
#endif

typedef struct {
    unsigned first, count;
    unsigned element_count;
    u16* elements;
#ifdef VITA_STADIUM_FAST
    struct RigidBox box;
#endif
    struct CachedGeometry* geometry;
    struct Kept* kept;
    HSD_TObj* surface_owner;
    bool standard_surface;
    float surface_in[9];
    int surface_wrap[3];
    Mtx surface_mtx;
    Bone* bone;
    HSD_EnvelopeList* envelopes;
    HSD_Joint* skin_joint;
    FighterPalette* palette;
    struct melee_vita_basis* basis;
    u8* texture_slots;
    float (*normals)[3];
    bool points;
    bool monitor;
    vita2d_texture* emboss;
    float (*bump_uv)[2];
    vita2d_texture* reflection;
    unsigned layer_op;
    bool highlight;
    float reflection_mix;
    Vec2 reflection_scale, reflection_offset;
    vita2d_texture* texture;
    unsigned color;
    bool vertex_color;
    bool opaque_texture;
    bool blend_diffuse;
    bool intensity_ramp;
    unsigned blend_mode;
    Water* water;
    vita2d_texture* decal;
    float (*decal_uv)[2];
    bool alpha_mask;
    bool cull_back;
    bool shaded_cutout;
    u8 alpha_min;
    bool tower_halo;
    HSD_TObj* background_uv;
    HSD_MObjDesc* material;
    HSD_MObj* animated_material;
    HSD_DObj* live_draw;
    unsigned draw_index;
} Batch;

struct CachedGeometry {
    u16* elements;
    void* vertices;
    vita2d_color_vertex* shade;
    Mtx world;
    float uv[2][4];
    unsigned color;
    unsigned submitted;
    bool ready;
};
static unsigned ground_frame;

// A rigid ground batch that is not indexed keeps its finished stream until
// its matrix, texture matrix, color or lights change (tune cached bit 32).
struct KeptKey {
    Mtx world;
    float uv[2][4];
    float lights[COUNT(points)][9];
    unsigned count, color, ambient, material;
};
struct Kept {
    void* vertices;
    u16* elements;
    vita2d_color_vertex* shade;
    vita2d_texture_vertex *height, *shifted;
    float* lit;  // position, uv and light in one 28-byte vertex, for one-draw batches
    struct KeptKey key, seen;
    unsigned seen_frame;
    bool ready;
};
static unsigned present_serial;
#ifdef VITA_STADIUM_FAST
// The frame pool is slow to write a field at a time and slower to read back.
// Ground streams that change are built here, then copied to the pool at once.
static u8 ground_scratch[1536 * 1024] __attribute__((aligned(16)));
// Per-batch timers (g_*, f_pre, f_cpu, skinned t_vert) only run with tune aux bit 64.
static inline uint64_t batch_clock(void)
{
    return (tune.aux & 64) ? sceKernelGetProcessTimeWide() : 0;
}
#endif

typedef struct {
    Bone bones[665]; // All map groups share one model; GrPu has 665 joints.
    unsigned count, first, end, draws;
    bool hidden[124];
    bool item;
    bool live;
    bool ground;
    Fighter* fighter;
    HSD_Archive* archive;
} DisplayModel;

static DisplayModel models[9];
static Batch batches[1152];
#ifdef VITA_STADIUM_FAST
// Fountain's mirror and main camera share one fighter pose per presentation.
// Only the CPU matrices survive between draws, not the GPU uniform buffers.
static Mtx mirror_bones[2048], mirror_turns[2048];
static unsigned mirror_used;
static struct MirrorPose { unsigned first, count; } mirror_pose[COUNT(batches)];
static struct {
    unsigned capacity, peak, fogged, eligible, draws, outside, culled, clear_vertices;
    unsigned neon_batches, split_batches;
} stage_stats;
extern void demo_fog(const float*, const void*, unsigned, const u16*, vita2d_texture*, GXColor,
                     const float*, GXColor, float, float);
#endif
typedef struct {
    void* vertices;
    vita2d_texture_vertex *detail, *shifted, *reflection;
    vita2d_color_vertex* shade;
} FighterGeometry;
static FighterGeometry zoom_geometry[COUNT(batches)];
static bool preparing_zoom, reuse_zoom;
static unsigned mirror_bytes;
static unsigned basis_used;
static unsigned normal_used;
static HSD_Joint* stars;
static bool drawing_rings;
// Big Blue's opening groups plus four complete Game & Watch costumes.
static float positions[111471 + 4 * 40350][3], coords[COUNT(positions)][2];
static u8 indices[COUNT(positions)];
static u8 repeat_distance[COUNT(positions)];
static uint32_t colors[COUNT(positions)];
static const u8* records[65535];
static unsigned used, vertices;
static float projection[16];
static Mtx camera_view, mirror_view;
static int player_count;
static unsigned background_end;
static unsigned reflection_start;
static HSD_ImageDesc* live_image;
static vita2d_texture* live_target;
static vita2d_texture* cloak_target;
static bool cloak_capture, cloak_ready;
static vita2d_color_vertex* cloak_stars;
static unsigned cloak_star_count;
static Batch* cloak_star_batch;
static vita2d_texture* previous_target;
static bool previous_ready;
static const void* cloud_image;
static vita2d_texture* clouds[4];
static unsigned cloud_count;
static HSD_MObj panels[3];
static HSD_Material panel_colors[3];
static unsigned panel_count;
static float reflected[16];
static struct {
    unsigned first, end;
    HSD_JObj* root;
    int id;
} animated[8];
static Water water[2];
static float decal_coords[1024][2];
static unsigned decal_used;
static unsigned animated_count;
static Ground castle_ground[8];
static Mtx inverse_bind[COUNT(models[0].bones)];
static HSD_Fog* fog;
#ifdef STOCK_CALLBACKS
static Ground* ground_owner;
static HSD_JObj* ground_joint;
static bool ground_offscreen;
static bool drawing_target_water;
static unsigned point_width;
static vita2d_texture* stadium_text;
static vita2d_texture* stadium_zoom;
static vita2d_texture* stadium_zoom_next;
static vita2d_texture* stadium_feed;
static vita2d_texture* magnified[6];
static HSD_ImageDesc* magnified_desc[6];
static vita2d_texture* writing;
extern bool stock_ground_overlay(HSD_MObj*);
#endif

static void extent(HSD_Archive* a, const void* p, size_t size)
{
    size_t offset = (uintptr_t)p - (uintptr_t)a->data;
    CHECK(size <= a->header.data_size && offset <= a->header.data_size - size);
}

static u32 desc_word(u32 value, bool native)
{
    return native ? value : __builtin_bswap32(value);
}

static vita2d_texture* texture(HSD_Archive* a, HSD_TObjDesc* source, bool native)
{
    extent(a, source, sizeof(*source));
    if (native) {
        vita2d_texture* result = demo_texture(source);
        CHECK(result);
        return result;
    }
    HSD_TObjDesc tex = *source;
    extent(a, tex.imagedesc, sizeof(*tex.imagedesc));
    HSD_ImageDesc im = *tex.imagedesc;
    im.width = __builtin_bswap16(im.width);
    im.height = __builtin_bswap16(im.height);
    im.format = __builtin_bswap32(im.format);
    CHECK(im.width && im.height && im.width <= 512 && im.height <= 512);
    unsigned bytes;
    CHECK(melee_vita_texture_storage_size(im.width, im.height, im.format, &bytes));
    extent(a, im.image_ptr, bytes);
    tex.imagedesc = &im;
    tex.wrap_s = __builtin_bswap32(tex.wrap_s);
    tex.wrap_t = __builtin_bswap32(tex.wrap_t);
    HSD_TlutDesc lut;
    if (tex.tlutdesc) {
        extent(a, tex.tlutdesc, sizeof(lut));
        lut = *tex.tlutdesc;
        lut.fmt = __builtin_bswap32(lut.fmt);
        lut.n_entries = __builtin_bswap16(lut.n_entries);
        extent(a, lut.lut, lut.n_entries * 2);
        tex.tlutdesc = &lut;
    }
    vita2d_texture* result = demo_texture(&tex);
    CHECK(result);
    return result;
}

// On these clamped quads the vertex tint depends only on V. Apply it to
// the source, not to the sky behind transparent texels in a second pass.
static void cloud_gradient(Batch* b)
{
    CHECK(b->vertex_color && b->count == 6 && cloud_count < COUNT(clouds));
    unsigned edge[2] = {0};
    for (unsigned i = b->first; i < b->first + b->count; ++i) {
        float v = coords[i][1];
        CHECK(v == 0 || v == 1);
        CHECK(!edge[(int)v] || edge[(int)v] == colors[i]);
        edge[(int)v] = colors[i];
    }
    unsigned w = vita2d_texture_get_width(b->texture), h = vita2d_texture_get_height(b->texture);
    CHECK(edge[0] && edge[1] && w == 512 && h == 48);
    vita2d_texture* result = clouds[cloud_count++] = vita2d_create_empty_texture(w, h);
    CHECK(result);
    result->gxm_rtgt = NULL;
    result->depth_UID = 0;
    const u8* src = vita2d_texture_get_datap(b->texture);
    u8* dst = vita2d_texture_get_datap(result);
    for (unsigned y = 0; y < h; ++y) {
        for (unsigned c = 0; c < 4; ++c) {
            unsigned top = (edge[0] >> (8*c)) & 255, bottom = (edge[1] >> (8*c)) & 255;
            unsigned tint = (top*(2*h-2*y-1) + bottom*(2*y+1) + h) / (2*h);
            for (unsigned x = c; x < w*4; x += 4) dst[x] = (src[x]*tint + 127)/255;
        }
        src += vita2d_texture_get_stride(b->texture);
        dst += vita2d_texture_get_stride(result);
    }
    vita2d_texture_set_filters(result, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
    b->texture = result;
    b->vertex_color = false;
}

static Vec2 texture_scale(HSD_TObjDesc* t, bool native)
{
    Vec3 scale = native ? t->scale : vector(t->scale);
    CHECK(t->repeat_s && t->repeat_t && scale.x && scale.y &&
          !t->rotate.x && !t->rotate.y && !t->rotate.z);
    return (Vec2){t->repeat_s / scale.x, t->repeat_t / scale.y};
}

static void transform_uv(HSD_TObjDesc* t, float (*uv)[2], unsigned count, bool native)
{
    Vec2 scale = texture_scale(t, native);
    Vec3 move = native ? t->translate : vector(t->translate);
    for (unsigned j = 0; j < count; ++j) {
        uv[j][0] = (uv[j][0] - move.x) * scale.x;
        uv[j][1] = (uv[j][1] - move.y) * scale.y;
    }
}

static bool trophy_tussle(void)
{
    return stage_info.grkind == Gr_Kind_Figure1 || stage_info.grkind == Gr_Kind_Figure2 ||
           stage_info.grkind == Gr_Kind_Figure3;
}

static bool trophy_streams(void)
{
#ifdef VITA_ADVENTURE_BENCHMARK
    extern bool trophy_candidate;
    return trophy_candidate && trophy_tussle();
#else
    return stage_info.grkind == Gr_Kind_Figure1 || stage_info.grkind == Gr_Kind_Figure2;
#endif
}

static void prepare_surface(HSD_Archive* a, Batch* b, HSD_PObjDesc* p,
                            HSD_TObjDesc* base, const u8** source, bool item, bool native)
{
    if (!base) return;
    unsigned flags = desc_word(base->blend_flags, native);
    HSD_TObjDesc* layer = base->next;
    if (layer) extent(a, layer, sizeof(*layer));
    unsigned detail = layer ? desc_word(layer->blend_flags, native) : 0;
    bool bump = detail & TEX_BUMP;
    bool reflected = (flags & TEX_COORD_MASK) == TEX_COORD_REFLECTION;
    HSD_TObjDesc* overlay = bump && layer ? layer->next : layer;
    if (overlay) extent(a, overlay, sizeof(*overlay));
    unsigned overlay_flags = overlay ? desc_word(overlay->blend_flags, native) : 0;
    bool second = (overlay_flags & TEX_COORD_MASK) == TEX_COORD_REFLECTION;
    b->highlight = item && (overlay_flags & TEX_COORD_MASK) == TEX_COORD_HILIGHT;
    bool castle = !item && stage_info.grkind == Gr_Kind_Castle;
    bool water_layers = native && !item && overlay && overlay->src == GX_TG_TEX1 && !overlay->next &&
        ((stage_info.grkind == Gr_Kind_GreatBay && (flags & TEX_COLORMAP_MASK) == TEX_COLORMAP_BLEND &&
          (overlay_flags & TEX_COLORMAP_MASK) == TEX_COLORMAP_MODULATE) ||
         (stage_info.grkind == Gr_Kind_Kongo && (overlay_flags & TEX_COLORMAP_MASK) == TEX_COLORMAP_BLEND &&
          base->imagedesc->image_ptr == overlay->imagedesc->image_ptr));
    bool vortex = native && !item && trophy_tussle() && overlay && !overlay->next &&
                  base->imagedesc->format == GX_TF_RGB5A3 && overlay->src == GX_TG_TEX1;
    bool live_layers = vortex || water_layers || (native && !item && stage_info.grkind == Gr_Kind_Zebes &&
                       (overlay || (b->bone->desc->flags & JOBJ_BILLBOARD_FIELD)));
    if (item || castle || stage_info.grkind == Gr_Kind_Zebes || water_layers || vortex) {
        CHECK(!(flags & TEX_BUMP) && (reflected || !(flags & TEX_COORD_MASK)));
        CHECK(!overlay || (!overlay->next && !(overlay_flags & TEX_BUMP)));
        CHECK(!bump || !overlay || second);
        if (overlay && !second && !b->highlight) {
            CHECK(!(overlay_flags & TEX_COORD_MASK) && desc_word(overlay->src, native) == GX_TG_TEX1);
            b->decal = texture(a, overlay, native);
            b->decal_uv = malloc(b->count * sizeof(*b->decal_uv));
            CHECK(b->decal_uv && !melee_vita_gx_tex1((const u8*)p, a->data, a->header.data_size,
                                                     source, b->count, b->decal_uv, native));
            if ((!castle || background_end) && !live_layers)
                transform_uv(overlay, b->decal_uv, b->count, native);
            b->layer_op = overlay_flags & TEX_COLORMAP_MASK;
            b->reflection_mix = b->layer_op == TEX_COLORMAP_BLEND ?
                (native ? overlay->blending : number(overlay->blending)) : 1;
            CHECK(b->reflection_mix >= 0 && b->reflection_mix <= 1);
        }
    }
    if ((item || (castle && background_end) || bump ||
         (stage_info.grkind == Gr_Kind_Izumi && !models[0].ground) ||
         (stage_info.grkind == Gr_Kind_Zebes && !live_layers) || stage_info.grkind == Gr_Kind_Story) && !reflected)
        transform_uv(base, coords + b->first, b->count, native);
    if (!bump && !reflected && !second && !b->highlight) return;
    CHECK(b->count <= COUNT(positions) - basis_used);
    b->basis = malloc(b->count * sizeof(*b->basis));
    CHECK(b->basis);
    int vectors = melee_vita_gx_basis((const u8*)p, a->data, a->header.data_size,
                                      source, b->count, b->basis, native);
    if (b->envelopes || b->skin_joint) {
        b->texture_slots = malloc(b->count);
        CHECK(b->texture_slots);
        int result = melee_vita_gx_texture_slots((const u8*)p, a->data, a->header.data_size,
                                                 source, b->count, b->texture_slots, native);
        CHECK(result >= 0);
        if (!result) {
            free(b->texture_slots);
            b->texture_slots = NULL;
        }
    }
    if (bump) {
        CHECK(vectors == 3 && desc_word(layer->src, native) == GX_TG_TEX1);
        b->emboss = texture(a, layer, native);
        b->bump_uv = malloc(b->count * sizeof(*b->bump_uv));
        CHECK(b->bump_uv);
        CHECK(!melee_vita_gx_tex1((const u8*)p, a->data, a->header.data_size,
                                   source, b->count, b->bump_uv, native));
        transform_uv(layer, b->bump_uv, b->count, native);
    }
    if (reflected || second || b->highlight) {
        // Reflection uses the first normal in either XYZ or a full NBT basis.
        CHECK(vectors == 3 || (!bump && vectors == 1));
        HSD_TObjDesc* t = reflected ? base : overlay;
        b->reflection_scale = texture_scale(t, native);
        Vec3 move = native ? t->translate : vector(t->translate);
        b->reflection_offset = (Vec2){move.x, move.y};
        if (!reflected) {
            b->layer_op = overlay_flags & TEX_COLORMAP_MASK;
            b->reflection_mix = b->layer_op == TEX_COLORMAP_BLEND ?
                (native ? t->blending : number(t->blending)) : 1;
            CHECK(b->reflection_mix >= 0 && b->reflection_mix <= 1);
            b->reflection = texture(a, t, native);
        }
    }
    basis_used += b->count;
}

// Keep triangle order and split vertices at matrix, color, UV and normal seams.
static void index_mesh(Batch* b)
{
    unsigned capacity = 1;
    while (capacity < 2 * b->count) capacity *= 2;
    u16* table = calloc(capacity, sizeof(*table));
    b->elements = malloc(b->count * sizeof(*b->elements));
    CHECK(table && b->elements);
    b->element_count = b->count;
    b->count = 0;
    for (unsigned j = 0; j < b->element_count; ++j) {
        unsigned src = b->first + j;
        unsigned hash = indices[src];
        for (unsigned n = 0; n < 3; ++n) {
            unsigned bits;
            memcpy(&bits, &positions[src][n], sizeof(bits));
            hash = (hash ^ bits) * 16777619u;
        }
        unsigned h = (hash ^ (hash >> 16)) & (capacity - 1);
        while (table[h]) {
            unsigned k = table[h] - 1, dst = b->first + k;
            if (indices[src] == indices[dst] &&
                (!b->vertex_color || colors[src] == colors[dst]) &&
                !memcmp(positions[src], positions[dst], sizeof(positions[src])) &&
                !memcmp(coords[src], coords[dst], sizeof(coords[src])) &&
                (!b->decal || !memcmp(b->decal_uv[j], b->decal_uv[k], sizeof(*b->decal_uv))) &&
                (!b->normals || !memcmp(b->normals[j], b->normals[k], sizeof(*b->normals))))
                break;
            h = (h + 1) & (capacity - 1);
        }
        if (!table[h]) {
            unsigned dst = b->first + b->count;
            if (src != dst) {
                memcpy(positions[dst], positions[src], sizeof(positions[src]));
                memcpy(coords[dst], coords[src], sizeof(coords[src]));
                if (b->decal) memcpy(b->decal_uv[b->count], b->decal_uv[j], sizeof(*b->decal_uv));
                indices[dst] = indices[src];
                if (b->vertex_color) colors[dst] = colors[src];
                if (b->normals) memcpy(b->normals[b->count], b->normals[j], sizeof(*b->normals));
            }
            table[h] = ++b->count;
        }
        b->elements[j] = table[h] - 1;
    }
    free(table);
    memset(repeat_distance + b->first, 0, b->count);
}

static void mesh(DisplayModel* model, Bone* bone, HSD_DObjDesc* draw)
{
    HSD_Archive* a = model->archive;
    HSD_MObjDesc* m = draw->mobjdesc;
    extent(a, m, sizeof(*m));
    extent(a, m->mat, sizeof(*m->mat));
    GXColor c = m->mat->diffuse;
    bool native = model->live || model->ground;
    float alpha = native ? m->mat->alpha : number(m->mat->alpha);
    unsigned blend = m->texdesc ? desc_word(m->texdesc->blend_flags, native) : 0;
    CHECK(alpha >= 0 && alpha <= 1);
    bool alpha_mask = false;
    if (!alpha && !model->fighter && !model->item && stage_info.grkind == Gr_Kind_Castle &&
        m->texdesc) {
        unsigned op = blend & TEX_ALPHAMAP_MASK;
        if (op == TEX_ALPHAMAP_BLEND) alpha = native ? m->texdesc->blending : number(m->texdesc->blending);
        if (op == TEX_ALPHAMAP_ALPHA_MASK) {
            alpha_mask = true;
            alpha = 1;
        }
    }
    if (!alpha && !model->ground) return;
    vita2d_texture* image = NULL;
    for (HSD_TObjDesc* t = m->texdesc; live_image && t; t = t->next) {
        extent(a, t, sizeof(*t));
        if (t->imagedesc == live_image) {
            image = live_target;
            break;
        }
    }
    if (!image && m->texdesc) {
        image = texture(a, m->texdesc, native);
    }
    bool stage = !model->fighter && !model->item;
    bool fountain = stage && stage_info.grkind == Gr_Kind_Izumi;
    bool castle = stage && stage_info.grkind == Gr_Kind_Castle;
    unsigned mode = desc_word(m->rendermode, native);
    if (stage && !native) {
        // Ground already converted the shadow receivers and set RENDER_SHADOW.
        UnkStageDat* map = grDatFiles_GetArchive()->unk4;
        for (int i = 0; i < map->unk2C; ++i) {
            if (map->unk28[i] == m) {
                mode = m->rendermode;
                break;
            }
        }
    }
    bool multiply = image && (blend & TEX_COLORMAP_MASK) == TEX_COLORMAP_MODULATE;
    HSD_TObjDesc* decal = NULL;
    if (stage && stage_info.grkind == Gr_Kind_PStadium && multiply && image != live_target &&
        m->texdesc->next) {
        HSD_TObjDesc* t = m->texdesc->next;
        extent(a, t, sizeof(*t));
        if (desc_word(t->src, native) == GX_TG_TEX1 &&
            (desc_word(t->blend_flags, native) & TEX_COLORMAP_MASK) == TEX_COLORMAP_ALPHA_MASK)
            decal = t;
    }
    for (HSD_PObjDesc* p = draw->pobjdesc; p; p = p->next) {
        extent(a, p, sizeof(*p));
        CHECK(used < COUNT(batches));
        Batch* b = &batches[used++];
        *b = (Batch){0};
        b->bone = bone;
        if (stage)
            for (HSD_DObjDesc* d = bone->desc->u.dobjdesc; d != draw; d = d->next)
                ++b->draw_index;
        if (model->live) {
            b->live_draw = model->fighter->dobj_list.data[model->draws];
            CHECK(b->live_draw);
        }
        b->material = m;
        b->alpha_mask = alpha_mask;
        b->texture = image;
        if (fountain && model->ground && m->texdesc && m->texdesc->tev &&
            m->texdesc->imagedesc->format == GX_TF_I8) {
            // The halos share Shrine7 with the sky circles; only the halo tracks start gold.
            GXColor low = m->texdesc->tev->tev0;
            b->tower_halo = low.r == 255 && low.g == 255 && !low.b;
        }
        b->monitor = stage && previous_target && image == live_target;
        bool hand = model->live && (model->fighter->kind == Ft_Kind_MasterH ||
                                    model->fighter->kind == Ft_Kind_CrezyH);
        b->blend_mode = !model->fighter || hand ? mode & RENDER_BLENDING : 0;
        // The cuff has separate dark inner and bright outer meshes. Drawing
        // their reverse faces puts the lining on top of the glove.
        b->cull_back = hand && b->blend_mode && (p->flags & POBJ_CULLBACK);
#ifdef VITA_STADIUM_FAST
        if (model->ground && image && image != live_target && b->blend_mode == RENDER_XLU &&
            (blend & TEX_ALPHAMAP_MASK) && !m->texdesc->next && !fountain && !castle && !previous_target
            && (tune.aux & 65536)
            && (stage_info.grkind == Gr_Kind_Inishie1 || stage_info.grkind == Gr_Kind_Inishie2 ||
                stage_info.grkind == Gr_Kind_Yorster || stage_info.grkind == Gr_Kind_OldYoshi ||
                stage_info.grkind == Gr_Kind_Zebes || stage_info.grkind == Gr_Kind_Kongo ||
                stage_info.grkind == Gr_Kind_Onett || stage_info.grkind == Gr_Kind_Garden)
        ) {
            // HSD defaults to alpha > 0. Some sprites explicitly require a higher lower bound.
            const HSD_PEDesc* pe = m->pedesc;
            if (!pe || (pe->alpha_op == GX_AOP_AND && pe->alpha_comp0 == GX_GREATER &&
                        pe->alpha_comp1 == GX_GREATER && !pe->ref0 && !pe->ref1))
                b->alpha_min = 1;
            else if (pe->alpha_op == GX_AOP_AND && pe->alpha_comp0 == GX_GEQUAL &&
                     pe->alpha_comp1 == GX_LEQUAL && pe->ref1 == 255)
                b->alpha_min = pe->ref0;
        }
#endif
        // Intensity textures also decode intensity into alpha. Only use it
        // for coverage if the material actually selects texture alpha.
        b->opaque_texture = !model->fighter &&
            image && image != live_target && alpha == 1 && !m->pedesc &&
            !(mode & RENDER_XLU) &&
            (blend & TEX_ALPHAMAP_MASK) == TEX_ALPHAMAP_NONE;
        // Final Destination mixes the noise texture into a dark material.
        // A texture-only copy loses the base color on both floor sections.
        b->blend_diffuse = model->ground && stage_info.grkind == Gr_Kind_Last &&
            b->opaque_texture && !(mode & (RENDER_VERTEX | RENDER_DIFFUSE)) &&
            (blend & TEX_COLORMAP_MASK) == TEX_COLORMAP_BLEND && !m->texdesc->next;
        b->color = image && (!multiply || (mode & RENDER_VERTEX)) ? RGBA8(255,255,255,(unsigned)(255*alpha)) :
                           RGBA8(c.r,c.g,c.b,(unsigned)(255*alpha));
        unsigned type = (native ? p->flags : __builtin_bswap16(p->flags)) & 0x3000;
        CHECK(type == POBJ_ENVELOPE || (type == POBJ_SKIN && (!p->u.joint || (stage && native))));
        b->skin_joint = type == POBJ_SKIN ? p->u.joint : NULL;
        b->envelopes = type == POBJ_ENVELOPE ? p->u.envelope_p : NULL;
        b->first = vertices;
        CHECK(vertices < COUNT(positions));
        unsigned capacity = COUNT(positions) - vertices;
        if (capacity > COUNT(records)) capacity = COUNT(records);
        b->points = fountain && bone->desc == stars;
        int error = b->points ?
            melee_vita_gx_extract_points((const u8*)p, a->data, a->header.data_size,
                positions[vertices], records, capacity, &b->count, native) :
            native ?
            melee_vita_gx_native_mesh((const u8*)p, a->data, a->header.data_size,
                positions[vertices], coords[vertices], indices + vertices, records, capacity, &b->count) :
            melee_vita_gx_extract_mesh((const u8*)p, a->data, a->header.data_size,
                positions[vertices], coords[vertices], indices + vertices, records, capacity, &b->count);
        if (error) OSPanic(__FILE__, __LINE__, "demo display list %d", error);
        CHECK(b->count && b->count <= 65535);
        if (!model->fighter && image && image != live_target)
            prepare_surface(a, b, p, m->texdesc, records, model->item, native);
        if (castle && b->basis && !b->reflection && !b->emboss) {
            b->layer_op = TEX_COLORMAP_BLEND;
            b->reflection = b->texture;
            b->reflection_mix = native ? m->texdesc->blending : number(m->texdesc->blending);
            CHECK(b->reflection_mix >= 0 && b->reflection_mix <= 1);
            b->texture = NULL;
            b->color = RGBA8(c.r,c.g,c.b,255);
        }
        if (model->live && (mode & RENDER_DIFFUSE)) {
            b->normals = malloc(b->count * sizeof(*b->normals));
            CHECK(b->normals && !melee_vita_gx_native_normals(
                (const u8*)p, a->data, a->header.data_size, b->normals, b->count));
        } else if (stage && (mode & RENDER_DIFFUSE) && stage_info.grkind != Gr_Kind_PStadium) {
            b->normals = malloc(b->count * sizeof(*b->normals));
            CHECK(b->normals);
            normal_used += b->count;
            for (unsigned j = 0; j < b->count;) {
                unsigned n = b->count - j;
                struct melee_vita_basis scratch[64];
                if (n > COUNT(scratch)) n = COUNT(scratch);
                if (!b->basis)
                    CHECK(melee_vita_gx_basis((const u8*)p, a->data, a->header.data_size,
                                              records + j, n, scratch, native) == 1);
                for (unsigned k = 0; k < n; ++k)
                    memcpy(b->normals[j+k], b->basis ? b->basis[j+k].normal : scratch[k].normal,
                           sizeof(*b->normals));
                j += n;
            }
        }
        if (model->live && model->fighter->kind == Ft_Kind_Yoshi && m->texdesc && m->texdesc->next) {
            HSD_TObjDesc* layer = m->texdesc->next;
            CHECK(!layer->next && layer->src == GX_TG_TEX1 && layer->tlutdesc &&
                  (layer->blend_flags & TEX_COLORMAP_MASK) == TEX_COLORMAP_ALPHA_MASK);
            b->decal = demo_texture(layer);
            b->layer_op = TEX_COLORMAP_ALPHA_MASK;
            b->reflection_mix = 1;
            b->decal_uv = malloc(b->count * sizeof(*b->decal_uv));
            CHECK(b->decal && b->decal_uv && !melee_vita_gx_native_tex1(
                (const u8*)p, a->data, a->header.data_size, b->decal_uv, b->count));
        } else if (decal) {
            CHECK(b->count <= COUNT(decal_coords) - decal_used);
            b->decal = texture(a, decal, native);
            b->decal_uv = decal_coords + decal_used;
            decal_used += b->count;
            CHECK(!melee_vita_gx_tex1((const u8*)p, a->data, a->header.data_size,
                                       records, b->count, b->decal_uv, native));
            transform_uv(decal, b->decal_uv, b->count, native);
        }
        b->vertex_color = stage && (mode & RENDER_VERTEX) && (!image || multiply);
#ifdef VITA_STADIUM_FAST
        if (model->ground && stage_info.grkind == Gr_Kind_Garden && image &&
            (b->blend_mode & RENDER_XLU) && !m->pedesc && !m->texdesc->next &&
            (blend & TEX_COLORMAP_MASK) == TEX_COLORMAP_BLEND &&
            (blend & TEX_ALPHAMAP_MASK) == TEX_ALPHAMAP_BLEND &&
            m->texdesc->imagedesc->format == GX_TF_I4) {
            const HSD_TObjTevDesc* tev = m->texdesc->tev;
            // The clouds and cabin shadows both use I4 for coverage, not raw RGB.
            b->intensity_ramp = tev && tev->color_a == TOBJ_TEV_CC_TEX0_RGB &&
                tev->color_b == TOBJ_TEV_CC_KONST_RGB && tev->color_c == GX_CC_TEXC &&
                tev->color_d == GX_CC_ZERO && tev->alpha_a == GX_CA_ZERO &&
                tev->alpha_b == GX_CA_ZERO && tev->alpha_c == GX_CA_ZERO && tev->alpha_d == GX_CA_TEXA;
            if (b->intensity_ramp) b->alpha_min = 0;
        }
#endif
        if (fountain && b->normals && image && (mode & RENDER_XLU) &&
            (blend & TEX_ALPHAMAP_MASK) == TEX_ALPHAMAP_REPLACE)
            b->shaded_cutout = true;
        if (b->vertex_color) {
            int decoded = melee_vita_gx_direct_colors((const u8*)p, a->data, a->header.data_size,
                                                       records, b->count, colors + vertices, native);
            CHECK(decoded == 1);
#ifdef VITA_STADIUM_FAST
            // HSD takes alpha from the raster color for these translucent layers.
            // The separate RGB multiply pass loses that coverage.
            if (model->ground && (tune.aux & 65536) && image && !m->texdesc->next &&
                !m->pedesc && b->blend_mode == RENDER_BLENDING &&
                (stage_info.grkind == Gr_Kind_RCruise || stage_info.grkind == Gr_Kind_Greens ||
                 stage_info.grkind == Gr_Kind_Zebes || stage_info.grkind == Gr_Kind_TMario ||
                 (stage_info.grkind == Gr_Kind_Garden && m->texdesc->imagedesc->format == GX_TF_IA8 &&
                  (blend & TEX_ALPHAMAP_MASK) == TEX_ALPHAMAP_MODULATE)) &&
                ((blend & TEX_ALPHAMAP_MASK) == TEX_ALPHAMAP_MODULATE ||
                 (blend & TEX_ALPHAMAP_MASK) == TEX_ALPHAMAP_NONE)) {
                b->alpha_min = 1;
                b->color = 0xffffffffu;
            }
#endif
            bool star_belt = model->ground && stage_info.grkind == Gr_Kind_Last &&
                m->pedesc && m->pedesc->dst_factor == GX_BL_ONE;
            b->shaded_cutout = (castle || fountain || star_belt) && image && (mode & RENDER_XLU) &&
                (blend & TEX_ALPHAMAP_MASK) == TEX_ALPHAMAP_MODULATE;
            unsigned k = 1;
            while (k < b->count && colors[vertices+k] == colors[vertices]) ++k;
            if (k == b->count && !fountain && !star_belt && !b->alpha_min) {
                unsigned color = colors[vertices];
                b->color = (color & 0xffffff) | ((unsigned)((color >> 24) * alpha) << 24);
                b->vertex_color = false;
            }
        }
        if (stage && cloud_image && image && m->texdesc->imagedesc->image_ptr == cloud_image) {
            CHECK(!m->texdesc->wrap_s && !m->texdesc->wrap_t);
            cloud_gradient(b);
        }
        bool stadium = model->ground && stage_info.grkind == Gr_Kind_PStadium &&
                       !b->monitor && !b->water && !b->reflection && !b->emboss &&
                       !b->texture_slots && !b->shaded_cutout && b->count >= 12;
#ifdef VITA_STADIUM_FAST
        if (model->ground && (tune.aux & (256 | 1024))) {
            struct RigidBox* box = &b->box;
            box->valid = !b->envelopes && !b->skin_joint && !b->points && !b->monitor;
            for (unsigned k = 0; box->valid && k < b->count; ++k) {
                if (indices[b->first+k]) box->valid = false;
                for (unsigned a = 0; a < 3; ++a) {
                    float x = positions[b->first+k][a];
                    if (!isfinite(x)) box->valid = false;
                    if (!k || x < box->lo[a]) box->lo[a] = x;
                    if (!k || x > box->hi[a]) box->hi[a] = x;
                }
            }
        }
        // Bit 64 indexes the rigid ground of the other stages as well, so
        // consecutive batches share bindings and repeated vertices are built once.
        if ((tune.cached & 64) && model->ground && !b->alpha_min && !b->blend_diffuse &&
            stage_info.grkind != Gr_Kind_PStadium &&
            !b->monitor && !b->water && !b->reflection && !b->emboss && !b->texture_slots &&
            !b->shaded_cutout && b->count >= 12 && !(m->texdesc && m->texdesc->tev))
            stadium = true;
#endif
        bool indexed_decal = b->decal && model->live && model->fighter->kind == Ft_Kind_Yoshi &&
                             b->layer_op == TEX_COLORMAP_ALPHA_MASK && trophy_streams();
        if ((stadium || (model->live && !b->vertex_color)) && (!b->decal || indexed_decal) && !b->basis && !b->points) {
            index_mesh(b);
            vertices += b->count;
            continue;
        }
        // Expanded strips, fans and quads share records with the preceding triangle.
        for (unsigned j = 0; j < b->count; ++j) {
            unsigned back = 0;
            if (!b->points && j >= 3 && j % 3 != 2) {
                unsigned prev = j - j % 3 - 3;
                for (unsigned n = prev; n < prev + 3; ++n)
                    if (records[n] == records[j]) {
                        back = j - n;
                        break;
                    }
            }
            repeat_distance[vertices + j] = back;
        }
        vertices += b->count;
    }
}

static void hierarchy(DisplayModel* model, HSD_Joint* j, Mtx parent, unsigned* part)
{
    Fighter* fp = model->fighter;
    for (; j; j = j->next) {
#ifdef VITA_REGULAR_ENDING
        if (!(model->count % 8)) AUDIO_PUMP();
#endif
        extent(model->archive, j, sizeof(*j));
        CHECK(model->count < COUNT(model->bones));
        Bone* bone = &model->bones[model->count++];
        bone->desc = j;
        unsigned flags = desc_word(j->flags, fp || model->ground);
        CHECK(!(flags & (JOBJ_INSTANCE | JOBJ_PTCL)));
        if (flags & JOBJ_SPLINE)
            CHECK(model == models && !model->item);
        if (fp) {
            while (*part < ftPartsTable[fp->kind]->parts_num && ftParts_8007506C(fp->kind, *part))
                ++*part;
            CHECK(*part < ftPartsTable[fp->kind]->parts_num);
            FighterBone* part_bone = &fp->parts[(*part)++];
            bone->pose = model->live ? part_bone->joint : part_bone->x4_jobj2;
            CHECK(bone->pose);
        } else {
            Vec3 s = model->ground ? j->scale : vector(j->scale);
            Vec3 r = model->ground ? j->rotation : vector(j->rotation);
            Vec3 t = model->ground ? j->position : vector(j->position);
            Mtx local;
            HSD_MtxSRT(local, &s, &r, &t, NULL);
            C_MTXConcat(parent, local, bone->world);
            if (j->mtx) {
                extent(model->archive, j->mtx, sizeof(Mtx));
                MtxPtr bind = inverse_bind[model->count-1];
                for (int k = 0; k < 12; ++k)
                    bind[k/4][k%4] = number(((float*)j->mtx)[k]);
                C_MTXConcat(bone->world, bind, bone->skin);
            }
        }
        for (HSD_DObjDesc* d = flags & JOBJ_SPLINE ? NULL : j->u.dobjdesc; d; d = d->next) {
            extent(model->archive, d, sizeof(*d));
            CHECK(!fp || model->draws < COUNT(model->hidden));
            if ((model->live || model->ground || !(flags & JOBJ_HIDDEN) || (model == models && !model->item &&
                 (stage_info.grkind == Gr_Kind_Castle || stage_info.grkind == Gr_Kind_Zebes))) &&
                (!fp || !model->hidden[model->draws]))
                mesh(model, bone, d);
            ++model->draws;
        }
        hierarchy(model, j->child, bone->world, part);
    }
}

// The bounded demo uses the first normal costume variant, not
// accessory, damage or transformation variants.
static void visibility(DisplayModel* model, unsigned row)
{
    Fighter* fp = model->fighter;
    FtPartsDesc* desc = &fp->ft_data->x8->x0;
    unsigned n = desc->model_num;
    CHECK(n <= 11);
    if (!n) return;
    FtPartsVisLookup* table = desc->vis_table[fp->costume_id][row];
    if (!table) table = desc->vis_table[0][row];
    if (!table) return;
    for (unsigned i = 0; i < n; ++i) {
        unsigned variants = __builtin_bswap32(table[i].x0);
        CHECK(variants <= 124);
        for (unsigned j = 0; j < variants; ++j) {
            TempS* group = &table[i].x4[j];
            unsigned count = __builtin_bswap32(group->x0);
            CHECK(count <= COUNT(model->hidden));
            for (unsigned k = 0; k < count; ++k) {
                CHECK(group->x4[k] < COUNT(model->hidden));
                model->hidden[group->x4[k]] = row != 0 || j != 0;
            }
        }
    }
}

static HSD_JObj* joint_pose(HSD_Joint* j)
{
    HSD_JObj* pose = HSD_JObjAlloc();
    CHECK(pose);
    pose->flags |= __builtin_bswap32(j->flags) | JOBJ_MTX_DIRTY;
    if (pose->flags & JOBJ_SPLINE) pose->u.spline = j->u.spline;
    pose->scale = vector(j->scale);
    pose->translate = vector(j->position);
    Vec3 r = vector(j->rotation);
    memcpy(&pose->rotate, &r, sizeof(r));
    return pose;
}

static HSD_JObj* stage_pose(HSD_Joint* j, unsigned* index, HSD_JObj* parent)
{
    HSD_JObj* root = NULL;
    for (; j; j = j->next) {
        Bone* bone = &models[0].bones[(*index)++];
        CHECK(bone->desc == j);
        HSD_JObj* pose = bone->pose = joint_pose(j);
        if (parent) HSD_JObjAddChild(parent, pose);
        else {
            CHECK(!root);
            root = pose;
        }
        stage_pose(j->child, index, pose);
    }
    return root;
}

static void bind_panels(HSD_MatAnimJoint* node, unsigned* index, unsigned start)
{
    for (; node; node = node->next) {
        Bone* bone = &models[0].bones[(*index)++];
        HSD_DObjDesc* draw = bone->desc->u.dobjdesc;
        for (HSD_MatAnim* mat = node->matanim; mat; mat = mat->next, draw = draw->next) {
            CHECK(draw);
            if (!mat->aobjdesc) continue;
            CHECK(panel_count < COUNT(panels) && !mat->texanim);
            HSD_MObj* panel = &panels[panel_count];
            panel->mat = &panel_colors[panel_count++];
            HSD_MObjAddAnim(panel, mat);
            CHECK(panel->aobj);
            HSD_AObjSetFlags(panel->aobj, AOBJ_LOOP);
            HSD_MObjReqAnim(panel, 0);
            unsigned found = 0;
            for (unsigned i = start; i < used; ++i) {
                if (batches[i].bone == bone && batches[i].material == draw->mobjdesc) {
                    batches[i].animated_material = panel;
                    ++found;
                }
            }
            CHECK(found);
        }
        CHECK(!draw);
        bind_panels(node->child, index, start);
    }
}

// Decode the display lists before HSD converts their shared descriptors in place.
void demo_background(UnkArchiveStruct* map, int id)
{
    CHECK(!used && !models[0].count && id < map->unk4->unkC);
    models[0].archive = map->unk0;
    Mtx identity = {{1,0,0,0},{0,1,0,0},{0,0,1,0}};
    hierarchy(models, map->unk4->unk8[id].joint, identity, NULL);
    background_end = used;
}

static void bind_background(HSD_JObj* tree, unsigned* index, unsigned* batch)
{
    for (; tree; tree = tree->next) {
        CHECK(*index < models[0].count);
        Bone* bone = &models[0].bones[(*index)++];
        bone->pose = tree;
        for (HSD_DObj* d = tree->u.dobj; d; d = d->next) {
            CHECK(*batch < background_end && batches[*batch].bone == bone);
            Batch* b = &batches[(*batch)++];
            HSD_TObj* t = d->mobj->tobj;
            CHECK(t && t->imagedesc == b->material->texdesc->imagedesc);
            b->background_uv = t;
        }
        bind_background(tree->child, index, batch);
    }
}

#ifdef STOCK_CALLBACKS
static uint64_t prepared_groups;
static struct GroundMesh {
    HSD_Archive* archive;
    HSD_Joint* root;
    unsigned bone, end_bone, first, end;
    SceUID block;
    void* mapped;
    struct CachedGeometry* geometry;
    SceUID kept_block;
    void* kept_mapped;
    struct Kept* kept;
} ground_meshes[128];
#ifdef VITA_STADIUM_FAST
static unsigned short next_ground_bone[COUNT(batches)];
_Static_assert(COUNT(batches) <= 65535, "ground batch offset");

static void index_ground_bones(unsigned first, unsigned end)
{
    while (first < end) {
        unsigned next = first + 1;
        while (next < end && batches[next].bone == batches[first].bone) ++next;
        next_ground_bone[first] = next;
        first = next;
    }
}
#endif
static struct GroundMesh fighter_indices;
static unsigned ground_count;
// Stadium loads one temporary form at a time into the same DAT buffer.
static struct {
    HSD_Archive* archive;
    unsigned meshes, bones, draws, batches, vertices, normals, decals, basis;
} stadium_form;

static unsigned geometry_layout(struct GroundMesh* mesh, u8* base)
{
    unsigned bytes = 0;
    for (unsigned i = mesh->first; i < mesh->end; ++i) {
        Batch* b = &batches[i];
        if (!b->elements) continue;
        struct CachedGeometry* g = &mesh->geometry[i - mesh->first];
        if (base) {
            b->geometry = g;
            g->elements = (u16*)(base + bytes);
            memcpy(g->elements, b->elements, b->element_count * sizeof(u16));
        }
        bytes += OSRoundUp32B(b->element_count * sizeof(u16));
        if (mesh == &fighter_indices || b->envelopes || b->skin_joint || b->normals || b->basis || b->background_uv || b->monitor ||
            b->water || b->decal || b->emboss || b->reflection || b->points) continue;
        if (base) g->vertices = base + bytes;
        bytes += OSRoundUp32B(b->count * (b->texture ? sizeof(vita2d_texture_vertex) :
                                                       sizeof(vita2d_color_vertex)));
        if (b->texture && b->vertex_color) {
            if (base) g->shade = (vita2d_color_vertex*)(base + bytes);
            bytes += OSRoundUp32B(b->count * sizeof(vita2d_color_vertex));
        }
    }
    return bytes;
}

static void cache_geometry(struct GroundMesh* mesh)
{
    if (mesh->first == mesh->end) return;
    mesh->geometry = calloc(mesh->end - mesh->first, sizeof(*mesh->geometry));
    CHECK(mesh->geometry);
    unsigned bytes = (geometry_layout(mesh, NULL) + 4095u) & ~4095u;
    if (!bytes) return;
    mesh->block = sceKernelAllocMemBlock("Model geometry", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE,
                                         bytes, NULL);
    if (mesh->block < 0) {
        OSReport("Model geometry allocation %u failed: %x; using frame pool\n", bytes, mesh->block);
        return;
    }
    CHECK(!sceKernelGetMemBlockBase(mesh->block, &mesh->mapped));
    int result = sceGxmMapMemory(mesh->mapped, bytes, SCE_GXM_MEMORY_ATTRIB_READ);
    if (result < 0) {
        CHECK(!sceKernelFreeMemBlock(mesh->block));
        mesh->mapped = NULL;
        OSReport("Model geometry map failed: %x; using frame pool\n", result);
        return;
    }
    geometry_layout(mesh, mesh->mapped);
}

#ifdef VITA_STADIUM_FAST
static unsigned kept_layout(struct GroundMesh* mesh, u8* base)
{
    unsigned bytes = 0;
    for (unsigned i = mesh->first; i < mesh->end; ++i) {
        Batch* b = &batches[i];
        if (base) b->kept = NULL;
        bool emboss = false;
#ifdef VITA_ADVENTURE_BENCHMARK
        emboss = b->emboss && b->basis && b->texture && b->normals && !b->elements &&
                 stage_info.grkind == Gr_Kind_Figure3 && trophy_streams();
#endif
        if (!b->count || b->envelopes || b->skin_joint || ((b->basis || b->emboss) && !emboss) ||
            b->background_uv || b->monitor || b->water || b->decal || b->reflection ||
            b->texture_slots || b->highlight) continue;
        struct Kept* k = &mesh->kept[i - mesh->first];
        if (b->elements) {
            if (base) {
                k->elements = (u16*)(base + bytes);
                memcpy(k->elements, b->elements, b->element_count * sizeof(u16));
            }
            bytes += OSRoundUp32B(b->element_count * sizeof(u16));
        }
        if (base) {
            b->kept = k;
            k->vertices = base + bytes;
        }
        bytes += OSRoundUp32B(b->count * (b->texture ? sizeof(vita2d_texture_vertex) :
                                                       sizeof(vita2d_color_vertex)));
        if (b->texture && (b->vertex_color || b->normals)) {
            if (base) k->shade = (vita2d_color_vertex*)(base + bytes);
            bytes += OSRoundUp32B(b->count * sizeof(vita2d_color_vertex));
            // An unblended texture and its light multiply are one product (tune cached bit 131072).
            if (emboss) {
                unsigned size = OSRoundUp32B(b->count * sizeof(*k->height));
                if (base) {
                    k->height = (vita2d_texture_vertex*)(base + bytes);
                    k->shifted = (vita2d_texture_vertex*)(base + bytes + size);
                }
                bytes += 2 * size;
            } else if (b->opaque_texture && !b->shaded_cutout && !b->points && !b->elements) {
                if (base) k->lit = (float*)(base + bytes);
                bytes += OSRoundUp32B(b->count * 28);
            }
        }
    }
    return bytes;
}

static void keep_streams(struct GroundMesh* mesh)
{
    if (mesh->first == mesh->end) return;
    mesh->kept = calloc(mesh->end - mesh->first, sizeof(*mesh->kept));
    CHECK(mesh->kept);
    unsigned bytes = (kept_layout(mesh, NULL) + 4095u) & ~4095u;
    if (bytes) {
        mesh->kept_block = sceKernelAllocMemBlock("Ground streams", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW,
                                                  bytes, NULL);
        if (mesh->kept_block >= 0) {
            CHECK(!sceKernelGetMemBlockBase(mesh->kept_block, &mesh->kept_mapped));
            if (sceGxmMapMemory(mesh->kept_mapped, bytes, SCE_GXM_MEMORY_ATTRIB_READ) >= 0) {
                kept_layout(mesh, mesh->kept_mapped);
                return;
            }
            CHECK(!sceKernelFreeMemBlock(mesh->kept_block));
            mesh->kept_mapped = NULL;
        }
        OSReport("Ground streams %u unavailable; using frame pool\n", bytes);
    }
    free(mesh->kept);
    mesh->kept = NULL;
}
#endif

static void release_geometry(struct GroundMesh* mesh)
{
    for (unsigned i = mesh->first; i < mesh->end; ++i) {
        batches[i].geometry = NULL;
        batches[i].kept = NULL;
    }
    if (mesh->kept_mapped) {
        CHECK(!sceGxmUnmapMemory(mesh->kept_mapped));
        CHECK(!sceKernelFreeMemBlock(mesh->kept_block));
    }
    free(mesh->kept);
    if (mesh->mapped) {
        CHECK(!sceGxmUnmapMemory(mesh->mapped));
        CHECK(!sceKernelFreeMemBlock(mesh->block));
    }
    free(mesh->geometry);
    *mesh = (struct GroundMesh){0};
}

static void release_ground_meshes(unsigned first)
{
    // The caller fences the entire retiring range before any address can be reused.
    while (ground_count > first) release_geometry(&ground_meshes[--ground_count]);
}

// Sudden Death can reuse converted ground. Only the vertex payload stays big-endian.
#ifdef VITA_STADIUM_FAST
#define StadiumWidth ((unsigned)tune.w)
#define StadiumHeight ((unsigned)tune.h)
#elif defined(VITA_STADIUM_480)
enum { StadiumWidth = 848, StadiumHeight = 480 };
#else
enum { StadiumWidth = 960, StadiumHeight = 544 };
#endif

#if defined(VITA_STADIUM_FAST) && !defined(VITA_STADIUM_BENCHMARK)
static void select_stage_renderer(void)
{
    tune.cached = tune.aux = 0;
    if (!manual_vs) return;
    // The control in the stage survey already used the fighter and ground caches.
    tune.cached = 507447;
    tune.aux = 3;
    if (stage_info.grkind == Gr_Kind_RCruise || stage_info.grkind == Gr_Kind_Greens ||
        stage_info.grkind == Gr_Kind_Zebes || stage_info.grkind == Gr_Kind_Kongo ||
        stage_info.grkind == Gr_Kind_Garden || stage_info.grkind == Gr_Kind_TMario)
        tune.aux |= 65536;
    switch (stage_info.grkind) {
    case Gr_Kind_Figure1:
    case Gr_Kind_Figure2:
    case Gr_Kind_Figure3:
        tune.cached |= 64;
#ifdef VITA_ADVENTURE_BENCHMARK
        tune.aux |= 64;
#endif
        break;
    case Gr_Kind_Yorster:
        tune.aux |= 512 | 1024;
        // fall through
    case Gr_Kind_Inishie1:
    case Gr_Kind_Inishie2:
    case Gr_Kind_OldYoshi:
    case Gr_Kind_Onett:
        tune.aux |= 65536;
        break;
    case Gr_Kind_Venom:
        tune.aux |= 4096;
        // fall through
    case Gr_Kind_Kraid:
    case Gr_Kind_RCruise:
    case Gr_Kind_MuteCity:
    case Gr_Kind_Corneria:
    case Gr_Kind_Garden:
    case Gr_Kind_FigureGet:
    case Gr_Kind_Last:
        tune.aux |= 8192;
        // fall through
    case Gr_Kind_Castle:
    case Gr_Kind_Kongo:
    case Gr_Kind_Zebes:
    case Gr_Kind_GreatBay:
    case Gr_Kind_Greens:
    // Big Blue's extra fog pass regressed the slowest four-player window.
    case Gr_Kind_BigBlue:
    case Gr_Kind_Fourside:
    case Gr_Kind_Icemt:
    case Gr_Kind_Flatzone:
        tune.cached = 507511;
        tune.aux |= 2 | 512 | 1024;
        break;
    default:
        break;
    }
    char line[96];
    snprintf(line, sizeof(line), "STAGE renderer ground=%d cached=%d aux=%d",
             stage_info.grkind, tune.cached, tune.aux);
    bench_note(line);
}
#endif

void stock_ground_mesh(UnkArchiveStruct* map, int id, HSD_Joint* root)
{
    DisplayModel* m = &models[0];
    for (unsigned i = 0; i < ground_count; ++i)
        if (ground_meshes[i].archive == map->unk0 && ground_meshes[i].root == root) return;
    if (!ground_count) {
#if defined(VITA_STADIUM_FAST) && !defined(VITA_STADIUM_BENCHMARK)
        select_stage_renderer();
#endif
        m->ground = true;
        m->archive = map->unk0;
        if (stage_info.grkind == Gr_Kind_Izumi || stage_info.grkind == Gr_Kind_PStadium) {
            bool mirror = stage_info.grkind == Gr_Kind_Izumi;
            live_image = HSD_ArchiveGetPublicAddress(map->unk0, mirror ?
                "GrdIzumi_cd_wt_GrdIzumiDummy1_1_image_desc" :
                "GrdPStadiumBG_OVDummy_mat6962_GrdPStadiumDummy_0_image_desc");
            CHECK(live_image);
            live_target = vita2d_create_empty_texture_rendertarget(mirror ? 80 : StadiumWidth, mirror ? 60 : StadiumHeight,
                                                                   SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR);
            CHECK(live_target);
            vita2d_texture_set_filters(live_target, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
        }
        if (stage_info.grkind == Gr_Kind_PStadium) {
            previous_target = vita2d_create_empty_texture_rendertarget(StadiumWidth, StadiumHeight, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR);
            CHECK(previous_target);
            vita2d_texture_set_filters(previous_target, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
            cloud_image = HSD_ArchiveGetPublicAddress(map->unk0, "GrdPStadiumCloud_I8_image");
            CHECK(cloud_image);
        }
    }
    CHECK(ground_count < COUNT(ground_meshes));
    if (map != grDatFiles_GetArchive()) {
        CHECK(stage_info.grkind == Gr_Kind_PStadium && map->unk8 == 1);
        if (!stadium_form.archive)
            stadium_form = (typeof(stadium_form)){map->unk0, ground_count, m->count, m->draws,
                                                   used, vertices, normal_used, decal_used, basis_used};
        CHECK(stadium_form.archive == map->unk0);
    } else {
        CHECK(!stadium_form.archive && m->archive == map->unk0);
    }
    if (id == -1) stars = root;
    else if ((unsigned)id < 64) prepared_groups |= 1ULL << id;
    struct GroundMesh* mesh = &ground_meshes[ground_count++];
    *mesh = (struct GroundMesh){ .archive = map->unk0, .root = root, .first = used, .bone = m->count };
    Mtx identity;
    C_MTXIdentity(identity);
    HSD_Archive* saved = m->archive;
    m->archive = mesh->archive;
    hierarchy(m, root, identity, NULL);
    m->archive = saved;
    mesh->end_bone = m->count;
    mesh->end = used;
    if ((stage_info.grkind == Gr_Kind_PStadium && id == 2) ||
        stage_info.grkind == Gr_Kind_FigureGet) {
        for (unsigned i = mesh->first + 1; i < used; ++i) {
            Batch next = batches[i];
            unsigned j = i;
            while (j > mesh->first && batches[j-1].blend_mode > next.blend_mode) {
                batches[j] = batches[j-1];
                --j;
            }
            batches[j] = next;
        }
    }
#ifdef VITA_STADIUM_FAST
    index_ground_bones(mesh->first, mesh->end);
    // Stadium's ground is indexed. Bit 32 keeps the other stages' rigid streams.
    if (stage_info.grkind == Gr_Kind_PStadium) cache_geometry(mesh);
    else if (tune.cached & 32) keep_streams(mesh);
#else
    if (stage_info.grkind == Gr_Kind_PStadium) cache_geometry(mesh);
#endif
}
#endif

static void stage_object(UnkArchiveStruct* map, int id, Mtx transform)
{
    CHECK((unsigned)id < COUNT(stage_info.map_gobjs) && id < map->unk4->unkC && !stage_info.map_gobjs[id]);
    struct UnkStageDat_x8_t* obj = &map->unk4->unk8[id];
    unsigned first = models[0].count;
    unsigned start = used;
    unsigned draws = models[0].draws;
    hierarchy(&models[0], obj->joint, transform, NULL);
    if (stage_info.grkind == Gr_Kind_PStadium && (id == 2 || id == 5)) {
        unsigned index = first;
        bind_panels(vita_stadium_tracks(map, id, models[0].count-first, models[0].draws-draws),
                    &index, start);
        CHECK(index == models[0].count);
    }
    if (stage_info.grkind == Gr_Kind_PStadium && id == 1) {
        // grStadium_801D1EF8: display mode 0 selects bit 0x40 (joint 2).
        for (unsigned i = start; i < used; ++i) {
            unsigned joint = batches[i].bone - &models[0].bones[first];
            if (joint >= 3 && joint <= 9) batches[i].count = 0;
        }
    }
    bool bay = stage_info.grkind == Gr_Kind_GreatBay;
    bool stadium = stage_info.grkind == Gr_Kind_PStadium && id == 5;
    bool castle = stage_info.grkind == Gr_Kind_Castle;
    bool story = stage_info.grkind == Gr_Kind_Story;
    bool zebes = stage_info.grkind == Gr_Kind_Zebes;
    if (stage_info.grkind != Gr_Kind_Izumi && !bay && !stadium && !castle && !story && !zebes) return;
    if (bay && (id == 3 || id == 4)) {
        Water* w = &water[id-3];
        HSD_TexAnim* keys = vita_water_tracks(map, id);
        HSD_TObjDesc* t = obj->joint->child->u.dobjdesc->mobjdesc->texdesc;
        CHECK(used > start && batches[used-1].bone->desc == obj->joint->child);
        for (int i = 0; i < 2; ++i, t = t->next) {
            extent(map->unk0, t, sizeof(*t));
            HSD_TObj* layer = &w->layer[i];
            layer->id = __builtin_bswap32(t->id);
            layer->translate = vector(t->translate);
            layer->scale = vector(t->scale);
            layer->repeat_s = t->repeat_s;
            layer->repeat_t = t->repeat_t;
            CHECK(layer->scale.x && layer->scale.y);
            HSD_TObjAddAnim(layer, keys);
            CHECK(layer->aobj);
            HSD_AObjReqAnim(layer->aobj, 0);
            HSD_AObjSetFlags(layer->aobj, AOBJ_LOOP);
            if (i) w->detail = texture(map->unk0, t, false);
        }
        batches[used-1].water = w;
    }
    unsigned index = first;
    // Build the pose before converting a path referenced by the joint tracks.
    unsigned joints = models[0].count - first;
    bool mirror = stage_info.grkind == Gr_Kind_Izumi && id == 2;
    if (!obj->anims && !stadium && !castle && !zebes && !mirror) return;
    HSD_JObj* root = stage_pose(obj->joint, &index, NULL);
    CHECK(root && index == models[0].count && animated_count < COUNT(animated));
    HSD_AnimJoint* tracks = zebes && id == 4 ? NULL : vita_demo_tracks(map, id, joints, 0);
    if (tracks) {
        HSD_JObjAddAnimAll(root, tracks, NULL, NULL);
        if (story && id == 3) {
            HSD_AnimJoint* alt = vita_demo_tracks(map, id, joints, 1);
            CHECK(alt && joints > 5);
            extent(map->unk0, alt, joints * sizeof(*alt));
            HSD_JObjAddAnimAll(models[0].bones[first+5].pose, alt+5, NULL, NULL);
        }
        HSD_JObjReqAnimAll(root, 0);
    }
    if (bay && id == 9) {
        // grGreatBay_801F5A00 holds the moon at frame zero until its fall timer expires.
        HSD_JObjAnimAll(root);
        HSD_JObjRemoveAnimAll(root);
    }
    if (tracks && obj->anim_loops && obj->anim_loops[0]) {
        for (unsigned i = first; i < index; ++i) {
            HSD_AObj* a = models[0].bones[i].pose->aobj;
            if (a) HSD_AObjSetFlags(a, AOBJ_LOOP);
        }
    }
    animated[animated_count].first = first;
    animated[animated_count].end = index;
    HSD_JObj* wrapper = HSD_JObjAlloc();
    CHECK(wrapper);
    Vec3 scale = {transform[0][0],transform[1][1],transform[2][2]};
    Vec3 pos = {transform[0][3],transform[1][3],transform[2][3]};
    HSD_JObjSetScale(wrapper, &scale);
    HSD_JObjSetTranslate(wrapper, &pos);
    HSD_JObjAddChild(wrapper, root);
    animated[animated_count].root = wrapper;
    animated[animated_count].id = id;
    ++animated_count;
    if ((bay && id <= 2) || stadium || (story && id == 2) || (zebes && (id == 6 || id == 7)))
        CHECK(Ground_InitMapColl(wrapper, id));
    if (stadium) mpJointListAdd(4);
}

HSD_GObj* demo_castle_object(int id)
{
    CHECK(stage_info.grkind == Gr_Kind_Castle && animated_count < COUNT(castle_ground));
    Mtx scale;
    float s = stage_info.param->y;
    C_MTXScale(scale, s, s, s);
    unsigned n = animated_count;
    stage_object(grDatFiles_GetArchive(), id, scale);
    CHECK(animated_count == n + 1);
    HSD_GObj* object = GObj_Create(HSD_GOBJ_CLASS_STAGE, HSD_GOBJ_PLINK_GROUND, 0);
    CHECK(object);
    Ground* gp = &castle_ground[n];
    *gp = (Ground){0};
    gp->map_id = id;
    object->user_data = gp;
    object->hsd_obj = animated[n].root;
    stage_info.map_gobjs[id] = object;
    return object;
}

GXColor demo_panel_color(unsigned index)
{
    CHECK(index < panel_count);
    return panel_colors[index].diffuse;
}

static void castle_tick(void)
{
    grCastle_801CDC44(stage_info.map_gobjs[6]);
    grCastle_801CF868(stage_info.map_gobjs[3]);
    for (int i = 18; i <= 20; ++i) grCastle_801CF308(stage_info.map_gobjs[i]);
    const int platforms[] = {5, 7, 17};
    for (unsigned i = 0; i < COUNT(platforms); ++i)
        grCastle_801CEF04(stage_info.map_gobjs[platforms[i]]);
}

static void stage_matrices(void)
{
    bool castle = stage_info.grkind == Gr_Kind_Castle;
    if (castle) {
        HSD_JObjAnimAll(stage_info.map_gobjs[4]->hsd_obj);
        for (unsigned i = 0; i < animated[0].first; ++i) {
            Bone* bone = &models[0].bones[i];
            HSD_JObjSetupMatrix(bone->pose);
            C_MTXCopy(bone->pose->mtx, bone->world);
        }
    }
    for (unsigned i = 0; i < panel_count; ++i) HSD_MObjAnim(&panels[i]);
    HSD_JObj* zebes_anchor = NULL;
    Bone* platforms = NULL;
    for (unsigned n = 0; n < animated_count; ++n) {
        unsigned joints = animated[n].end - animated[n].first;
        if (stage_info.grkind == Gr_Kind_Zebes && animated[n].id == 6) {
            CHECK(joints > 14);
            zebes_anchor = models[0].bones[animated[n].first+14].pose;
        }
        if (stage_info.grkind == Gr_Kind_Zebes && animated[n].id == 4) {
            // grZebes_801D95B8 follows joint 14 of terrain group 6.
            CHECK(zebes_anchor);
            HSD_JObjSetTranslate(animated[n].root, &zebes_anchor->translate);
        }
        if (stage_info.grkind == Gr_Kind_Izumi && animated[n].id == 3) {
            CHECK(joints >= 3);
            platforms = &models[0].bones[animated[n].first+1];
        }
        if (stage_info.grkind == Gr_Kind_Izumi && animated[n].id == 2) {
            // grIzumi_801CC0D4 copies the two platform translations into
            // their reflection-only counterparts above the water line.
            CHECK(platforms && joints >= 4);
            for (unsigned i = 0; i < 2; ++i) {
                HSD_JObj* source = platforms[i].pose;
                HSD_JObj* target = models[0].bones[animated[n].first+2+i].pose;
                HSD_JObjSetTranslate(target, &source->translate);
                if (source->translate.y < 0) HSD_JObjSetFlagsAll(target, JOBJ_HIDDEN);
                else HSD_JObjClearFlagsAll(target, JOBJ_HIDDEN);
            }
        }
        if (!castle) HSD_JObjAnimAll(models[0].bones[animated[n].first].pose);
        for (unsigned i = animated[n].first; i < animated[n].end; ++i) {
            Bone* bone = &models[0].bones[i];
            HSD_JObjSetupMatrix(bone->pose);
            C_MTXCopy(bone->pose->mtx, bone->world);
            if (bone->desc->mtx) C_MTXConcat(bone->world, inverse_bind[i], bone->skin);
        }

        if (stage_info.grkind == Gr_Kind_Story && animated[n].id == 2) {
            struct UnkStageDat_x8_t* obj = &grDatFiles_GetArchive()->unk4->unk8[2];
            for (int i = 0; i < obj->unk24; ++i) mpLib_80055E9C(obj->unk20[i].x);
        }
        if (stage_info.grkind != Gr_Kind_GreatBay) continue;
        if (animated[n].id == 2) mpLib_80055E9C(0);
        if (animated[n].id == 1) {
            for (int i = 1; i <= 4; ++i) mpLib_80055E9C(i);
            // grGreatBay_801F660C binds the shell outline to seven moving joints.
            for (int i = 0; i < 7; ++i) {
                unsigned index = animated[n].first + grGb_803E4048[i][1];
                CHECK(index < animated[n].end);
                MtxPtr m = models[0].bones[index].world;
                mpVtxSetPos(grGb_803E4048[i][0], m[0][3], m[1][3]);
            }
            mpLib_80055E24(2);
        }
    }
    if (stage_info.grkind == Gr_Kind_GreatBay)
        for (int i = 0; i < 2; ++i)
            for (int j = 0; j < 2; ++j) HSD_TObjAnim(&water[i].layer[j]);
}

void demo_animate_stage(void)
{
#ifdef STOCK_CALLBACKS
    HSD_GObj* fog_object = Ground_801C1E84();
    fog = fog_object ? fog_object->hsd_obj : NULL;
#else
    if (stage_info.grkind == Gr_Kind_Castle) castle_tick();
    stage_matrices();
#endif
}

static float view_projection[16];

static void project_view(float* matrix, Mtx view, float fov, float aspect,
                         float near_z, float far_z)
{
    if (matrix == projection) memcpy(camera_view, view, sizeof(camera_view));
    float sy = 1 / tanf(MTXDegToRad(fov * .5f));
    if (matrix == projection) {
        // HSD billboard positions are already in view space.
        view_projection[0] = sy / aspect;
        view_projection[5] = sy;
        view_projection[10] = -far_z / (far_z - near_z);
        view_projection[11] = -1;
        view_projection[14] = near_z * view_projection[10];
    }
    for (int i = 0; i < 4; ++i) {
        matrix[i*4] = view[0][i] * sy / aspect;
        matrix[i*4+1] = view[1][i] * sy;
        matrix[i*4+3] = -view[2][i];
        matrix[i*4+2] = (matrix[i*4+3] - (i == 3 ? near_z : 0)) * far_z / (far_z - near_z);
    }
}

static void perspective(float* matrix, Vec3 eye, Vec3 interest, float fov, float aspect)
{
    Mtx view;
    Vec3 up = {0, 1, 0};
    C_MTXLookAt(view, &eye, &up, &interest);
    project_view(matrix, view, fov, aspect, .1f, 16384);
}

#ifdef STOCK_CALLBACKS
// Vita gameplay widens screen projections, not the authored camera or copies.
static const float screen_scale = (960.f / 544.f) / (73.f / 60.f);

static void match_camera(HSD_GObj** fighters)
{
    HSD_GObj* gobj = Camera_80030A50();
    CHECK(gobj && gobj->hsd_obj);
    Camera_8002A4AC(gobj);
    HSD_CObj* cobj = gobj->hsd_obj;
    float fov = HSD_CObjGetFov(cobj), aspect = HSD_CObjGetAspect(cobj);
    float near_z = HSD_CObjGetNear(cobj), far_z = HSD_CObjGetFar(cobj);
    CHECK(fov > 0 && fov < 180 && aspect > 0 && near_z > 0 && far_z > near_z);
    Mtx view;
    HSD_CObjGetViewingMtx(cobj, view);
#if defined(VITA_STADIUM_FAST) && defined(VITA_STADIUM_480_CHECK)
    if (tune.aux & 1048576) {
        Vec3 eye = {0, 60, 320}, focus = {0, 60, 0}, up = {0, 1, 0};
        if (tune.aux & 33554432) {
            eye.y = focus.y = 12;
            eye.z = 240;
        }
        C_MTXLookAt(view, &eye, &up, &focus);
        fov = 44;
    }
    extern unsigned fixed_camera_tick(void);
    unsigned freeze = fixed_camera_tick();
    if (freeze) {
        static Mtx fixed;
        static float fixed_fov;
        unsigned tick = gmVs_GetSceneController()->state.frame_count;
        if (tick <= freeze) {
            C_MTXCopy(view, fixed);
            fixed_fov = fov;
        } else {
            C_MTXCopy(fixed, view);
            fov = fixed_fov;
        }
    }
#endif
    project_view(projection, view, fov, aspect * screen_scale, near_z, far_z);
    // Native drawing bypasses ftDrawCommon's visibility update. The magnifier
    // needs the main screen's widened projection, not a stage or inset camera.
    HSD_CObjSetAspect(cobj, aspect * screen_scale);
    CHECK(HSD_CObjSetCurrent(cobj));
    // Native presentation bypasses the camera render callback that moves the
    // stage fog planes with the eye when the camera zooms out.
    Ground_801C4FAC(cobj);
    HSD_GObj* fog_object = Ground_801C1E18() ? Ground_801C1E84() : NULL;
    fog = fog_object ? fog_object->hsd_obj : NULL;
    for (int i = 0; i < player_count; ++i) {
        Fighter* fp = fighters[i]->user_data;
        if (!fp->is_sleeping) ftLib_UpdateScreenVisibility(fighters[i]);
    }
    HSD_CObjEndCurrent();
    HSD_CObjSetAspect(cobj, aspect);
    if (stage_info.grkind == Gr_Kind_Izumi) {
        Vec3 eye, interest, up = {0, 1, 0};
        HSD_CObjGetEyePosition(cobj, &eye);
        HSD_CObjGetInterest(cobj, &interest);
        eye.y = -eye.y;
        interest.y = -interest.y;
        C_MTXLookAt(view, &eye, &up, &interest);
        project_view(reflected, view, fov, aspect, near_z, far_z);
    }
}
#endif

static void camera(const Vec3* spawns, int count)
{
    CameraBounds bounds = {1e6f, 1e6f, -1e6f, -1e6f, count, 0};
    for (int i = 1; i <= count; ++i) {
        if (!spawns && models[i].fighter->is_sleeping) continue;
        Vec3 p = spawns ? spawns[i-1] : models[i].fighter->cur_pos;
        bounds.x_min = fminf(bounds.x_min, p.x - 24);
        bounds.x_max = fmaxf(bounds.x_max, p.x + 24);
        bounds.y_min = fminf(bounds.y_min, p.y - 32);
        bounds.y_max = fmaxf(bounds.y_max, p.y + 32);
    }
    if (bounds.x_min > bounds.x_max) return;
    CameraTransformState state = {0};
    state.fov = Ground_801C20D0();
    CHECK(state.fov > 0 && state.fov < 180);
    Camera_80029CF8(&bounds, &state);
    CHECK(state.target_position.z > 0);
    perspective(projection, state.target_position, state.target_interest, state.fov, 960.f/544);
    if (stage_info.grkind == Gr_Kind_Izumi) {
        state.target_position.y *= -1;
        state.target_interest.y *= -1;
        perspective(reflected, state.target_position, state.target_interest, state.fov, 960.f/544);
    }
}

static struct {
    HSD_Archive* archive;
    bool preloaded;
    float projection[16];
    int count, fighters, slots[4];
    bool stocks;
    vita2d_texture* image[4];
    vita2d_texture_vertex quads[4][5][6];
    unsigned pass;
} hud;

static void prepare_stock_hud(HSD_Archive* archive)
{
    if (archive) hud.archive = archive;
    else {
        hud.preloaded = lbArchive_80016F80(&hud.archive, "IfAll");
        hud.count = 2;
        hud.slots[1] = 1;
        hud.stocks = true;
    }
    HSD_Archive* a = hud.archive;
    CHECK(a);
    SceneDesc* scene = HSD_ArchiveGetPublicAddress(a, "ScInfDmg_scene_data");
    DynamicModelDesc** stock = HSD_ArchiveGetPublicAddress(a, "Stc_scemdls");
#ifdef STOCK_CALLBACKS
    CHECK(scene && stock && *stock);
    HSD_JObj* timer_layout = joint_pose(scene->models[0]->joint);
    HSD_Joint* timer_anchor = scene->models[0]->joint->child;
    for (int i = 1; i < 13; ++i) {
        extent(a, timer_anchor, sizeof(*timer_anchor));
        timer_anchor = timer_anchor->next;
    }
    extent(a, timer_anchor, sizeof(*timer_anchor));
    HSD_JObj* timer_point = joint_pose(timer_anchor);
    HSD_JObjAddChild(timer_layout, timer_point);
    lb_8000B1CC(timer_point, NULL, ifAll_GetTimerPosition());
    HSD_JObjRemoveAll(timer_layout);
    HSD_TexAnim* keys = (*stock)->matanims[0]->child->matanim->texanim;
#else
    HSD_TexAnim* keys = vita_stock_tracks(a, scene, stock);
#endif
    HSD_CameraDescPerspective* cam = (HSD_CameraDescPerspective*)scene->cameras[0].desc;
    // lb_80013B14 adjusts the authored HUD camera before display.
    float aspect = cam->aspect == 1.18f ? 1.2173333f : cam->aspect;
    perspective(hud.projection, cam->eyepos->pos, cam->interest->pos, cam->fov, aspect);
    // ifAll_802F343C chooses the anchor row by player count, not port.
    int first = hud.count == 1 ? 9 : hud.count == 2 ? 11 : hud.count == 3 ? 8 : 2;
    HSD_Joint* anchor = scene->models[0]->joint->child;
    for (int n = 1; n < first; ++n) {
        extent(a, anchor, sizeof(*anchor));
        anchor = anchor->next;
    }
    HSD_TObj* anim = HSD_TObjAlloc();
    CHECK(anim);
    anim->id = keys->id;
    HSD_TObjAddAnim(anim, keys);
    CHECK(anim->aobj);
    for (int slot = 0; slot < hud.count; ++slot) {
        extent(a, anchor, sizeof(*anchor));
        HSD_JObj* layout = joint_pose(scene->models[0]->joint);
        HSD_JObj* point = joint_pose(anchor);
        HSD_JObjAddChild(layout, point);
        HSD_JObjSetupMatrix(point);
        HSD_JObj* root = joint_pose(stock[0]->joint);
        root->translate = (Vec3){point->mtx[0][3], point->mtx[1][3], point->mtx[2][3]};
#ifdef STOCK_CALLBACKS
        *ifAll_GetPlayerHUDPosition(hud.slots[slot]) = root->translate;
#endif
        HSD_JObjRemoveAll(layout);
        anchor = anchor->next;
        HSD_TObjReqAnimAll(anim, gm_80168BF8(hud.slots[slot]));
        HSD_AObjSetRate(anim->aobj, 0);
        HSD_TObjAnim(anim);
        CHECK(anim->imagedesc && (unsigned)anim->tlut_no < keys->n_tluttbl);
        HSD_Joint* icon = stock[0]->joint->child;
        HSD_AnimJoint* track = stock[0]->anims[0]->child;
        for (int n = 0; n < 5; ++n) {
            extent(a, icon, sizeof(*icon));
            CHECK(track && track->aobjdesc);
            HSD_JObj* pose = joint_pose(icon);
            HSD_JObjAddChild(root, pose);
            HSD_JObjAddAnim(pose, track, NULL, NULL);
            HSD_JObjReqAnim(pose, 0);
            HSD_JObjAnim(pose);
            HSD_JObjSetupMatrix(pose);
            track = track->next;
            HSD_DObjDesc* d = icon->u.dobjdesc;
            extent(a, d, sizeof(*d));
            extent(a, d->mobjdesc, sizeof(*d->mobjdesc));
            extent(a, d->mobjdesc->texdesc, sizeof(HSD_TObjDesc));
            if (!n) {
                HSD_TObjDesc tex = *d->mobjdesc->texdesc;
                tex.imagedesc = anim->imagedesc;
                tex.tlutdesc = keys->tluttbl[anim->tlut_no];
                HSD_ImageDesc im = *tex.imagedesc;
                HSD_TlutDesc lut = *tex.tlutdesc;
                im.width = __builtin_bswap16(im.width);
                im.height = __builtin_bswap16(im.height);
                im.format = __builtin_bswap32(im.format);
                lut.fmt = __builtin_bswap32(lut.fmt);
                lut.n_entries = __builtin_bswap16(lut.n_entries);
                CHECK(im.width == 24 && im.height == 24 && im.format == GX_TF_C4 && lut.n_entries == 16);
                extent(a, im.image_ptr, 288);
                extent(a, lut.lut, 32);
                tex.imagedesc = &im;
                tex.tlutdesc = &lut;
                tex.wrap_s = tex.wrap_t = GX_CLAMP;
                hud.image[slot] = demo_texture(&tex);
                CHECK(hud.image[slot]);
            }
            extent(a, d->pobjdesc, sizeof(*d->pobjdesc));
            unsigned count;
            float xyz[6][3], uv[6][2];
            CHECK(!melee_vita_gx_extract_mesh((const u8*)d->pobjdesc, a->data, a->header.data_size,
                  xyz[0], uv[0], NULL, NULL, 6, &count) && count == 6);
            for (unsigned j = 0; j < count; ++j) {
                Vec3 src = {xyz[j][0], xyz[j][1], xyz[j][2]}, v;
                C_MTXMultVec(pose->mtx, &src, &v);
                hud.quads[slot][n][j] = (vita2d_texture_vertex){
                    v.x, v.y, v.z, uv[j][0], uv[j][1]};
            }
            icon = icon->next;
        }
        HSD_JObjRemoveAll(root);
    }
    HSD_TObjRemove(anim);
}

// With zero material alpha HSD interpolates from zero to A using A itself.
// Keep the uploaded source intact for other materials sharing the same image.
static vita2d_texture* masked_texture(vita2d_texture* src)
{
    unsigned w = vita2d_texture_get_width(src), h = vita2d_texture_get_height(src);
    vita2d_texture* dst = vita2d_create_empty_texture(w, h);
    CHECK(dst);
    dst->gxm_rtgt = NULL;
    dst->depth_UID = 0;
    const u8* in = vita2d_texture_get_datap(src);
    u8* out = vita2d_texture_get_datap(dst);
    for (unsigned y = 0; y < h; ++y) {
        memcpy(out, in, 4*w);
        for (unsigned x = 3; x < 4*w; x += 4) out[x] = (in[x]*in[x] + 127)/255;
        in += vita2d_texture_get_stride(src);
        out += vita2d_texture_get_stride(dst);
    }
    vita2d_texture_set_filters(dst, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
    return dst;
}

static void prepare_stage(void)
{
    reset_overlay();
    GXColor clear = Camera_GetBackgroundColor();
    vita2d_set_clear_color(RGBA8(clear.r,clear.g,clear.b,255));
    HSD_GObj* fog_object = Ground_801C1E84();
    fog = fog_object ? fog_object->hsd_obj : NULL;
    UnkArchiveStruct* map = grDatFiles_GetArchive();
    int id;
    switch (stage_info.grkind) {
    case Gr_Kind_Castle: case Gr_Kind_Izumi: id = 3; break;
    case Gr_Kind_GreatBay: id = 2; break;
    case Gr_Kind_Zebes: id = 8; break;
    case Gr_Kind_Story: id = 2; break;
    case Gr_Kind_PStadium: id = 5; break;
    default:
        OSPanic(__FILE__, __LINE__, "demo map geometry"); return;
    }
    CHECK(id < map->unk4->unkC && !stage_info.map_gobjs[id]);
    models[0].archive = map->unk0;
    Mtx scale;
    float s = stage_info.param->y;
    C_MTXScale(scale, s, s, s);
    if (stage_info.grkind == Gr_Kind_Izumi || stage_info.grkind == Gr_Kind_PStadium) {
        bool mirror = stage_info.grkind == Gr_Kind_Izumi;
        live_image = HSD_ArchiveGetPublicAddress(map->unk0, mirror ?
            "GrdIzumi_cd_wt_GrdIzumiDummy1_1_image_desc" :
            "GrdPStadiumBG_OVDummy_mat6962_GrdPStadiumDummy_0_image_desc");
        CHECK(live_image);
        live_target = vita2d_create_empty_texture_rendertarget(mirror ? 80 : 960, mirror ? 60 : 544,
                                                               SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR);
        CHECK(live_target);
        vita2d_texture_set_filters(live_target, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
    }
    if (stage_info.grkind == Gr_Kind_Story || stage_info.grkind == Gr_Kind_Zebes) {
        stage_object(map, 1, scale);
        background_end = used;
        if (stage_info.grkind == Gr_Kind_Story) {
            stage_object(map, 3, scale);
        } else {
            stage_object(map, 6, scale);
            stage_object(map, 7, scale);
            stage_object(map, 4, scale);
        }
    } else if (stage_info.grkind == Gr_Kind_PStadium) {
        previous_target = vita2d_create_empty_texture_rendertarget(960, 544, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR);
        CHECK(previous_target);
        vita2d_texture_set_filters(previous_target, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
        cloud_image = HSD_ArchiveGetPublicAddress(map->unk0, "GrdPStadiumCloud_I8_image");
        CHECK(cloud_image);
        stage_object(map, 2, scale);
        stage_object(map, 1, scale);
        CHECK(cloud_count == COUNT(clouds));
        // The archive interleaves the translucent sky quads and light halos
        // with their opaque backings. Draw the backings before blending.
        for (unsigned i = 1; i < used; ++i) {
            Batch next = batches[i];
            unsigned j = i;
            while (j && batches[j-1].blend_mode > next.blend_mode) {
                batches[j] = batches[j-1];
                --j;
            }
            batches[j] = next;
        }
        for (unsigned i = 0; i < used; ++i) {
            if (batches[i].texture == live_target) {
                Batch monitor = batches[i];
                // grStadium_801D21E4 selects material RGB for the camera feed.
                struct grPStadium_YakumonoParam* params = Ground_GetYakumonoParam();
                extent(map->unk0, params, sizeof(*params));
                monitor.color = RGBA8(params->r,params->g,params->b,255);
                monitor.vertex_color = false;
                memmove(&batches[i], &batches[i+1], (used-i-1) * sizeof(Batch));
                batches[used-1] = monitor;
                break;
            }
        }
        background_end = used;
    } else if (stage_info.grkind == Gr_Kind_Izumi) {
        stage_object(map, 1, scale);
        stars = HSD_ArchiveGetPublicAddress(map->unk0, "GrdIzumiStar_TopN_joint");
        CHECK(stars);
        hierarchy(&models[0], stars, scale, NULL);
        background_end = used;
    } else if (stage_info.grkind == Gr_Kind_GreatBay) {
        CHECK(map->unk4->unkC > 4);
        stage_object(map, 3, scale);
        CHECK(map->unk4->unkC > 9);
        stage_object(map, 9, scale);
        background_end = used;
        stage_object(map, 4, scale);
        // Initial turtle transform from grGreatBay_801F4694, before swimming.
        grGreatBay_YakumonoParam* params = Ground_GetYakumonoParam();
        extent(map->unk0, params, sizeof(*params));
        Mtx turtle;
        float size = s * number(params->kame_scale);
        CHECK(isfinite(size) && size > 0);
        C_MTXScale(turtle, size, size, size);
        turtle[0][3] = number(params->kame_x) + number(params->kame_x_offset_init);
        turtle[1][3] = number(params->kame_y);
        stage_object(map, 1, turtle);
    }
    if (stage_info.grkind == Gr_Kind_Castle) {
        HSD_JObj* background = stage_info.map_gobjs[4]->hsd_obj;
        unsigned index = 0, batch = 0;
        bind_background(background->child, &index, &batch);
        CHECK(index == models[0].count);
        CHECK(background_end == 17 && batch == background_end);
        // The title texture cache was retired at the scene boundary.
        for (unsigned i = 0; i < background_end; ++i) {
            Batch* b = &batches[i];
            HSD_TObjDesc* t = b->material->texdesc;
            b->texture = demo_texture(t);
            if (b->alpha_mask) b->texture = masked_texture(b->texture);
            if (b->decal) b->decal = demo_texture(t->next);
        }
        HSD_GObj* main = demo_castle_object(3);
        CHECK(grCastle_801CD4D0(6));
        grCastle_801CF7B0(main);
        CHECK(animated_count == COUNT(castle_ground));
    } else stage_object(map, id, scale);
    if (stage_info.grkind == Gr_Kind_Izumi) {
        reflection_start = used;
        stage_object(map, 2, scale);
    }
    if (stage_info.grkind == Gr_Kind_PStadium) CHECK(panel_count == COUNT(panels));
    if (stage_info.grkind == Gr_Kind_GreatBay) {
        mpLib_80057BC0(1);
        mpLib_80057BC0(5);
    }
    models[0].end = used;
    CHECK(used);
    if (live_target) {
        unsigned i = 0;
        while (i < used && batches[i].texture != live_target) ++i;
        CHECK(i < used);
    }
}

static void sort_model_passes(DisplayModel* model)
{
    // Keep descriptor order within each pass, drawing solid cores before shells.
    for (unsigned i = model->first + 1; i < model->end; ++i) {
        Batch next = batches[i];
        unsigned j = i;
        while (j > model->first && batches[j-1].blend_mode > next.blend_mode) {
            batches[j] = batches[j-1];
            --j;
        }
        batches[j] = next;
    }
}

static void prepare_fighters(HSD_GObj** fighters, int count, bool live)
{
    player_count = count;
    for (int i = 0; i < player_count; ++i) {
        AUDIO_PUMP();
        DisplayModel* m = &models[i+1];
        m->live = live;
        Fighter* fp = m->fighter = fighters[i]->user_data;
        m->archive = CostumeListsForeachCharacter[fp->kind].costume_list[fp->costume_id].x14_archive;
        m->first = used;
        // ftParts_8007487C: row 2 belongs to the separate accessory list.
        if (!live) {
            visibility(m, 1);
            visibility(m, 3);
            visibility(m, 0);
        }
        unsigned part = 0;
        hierarchy(m, fp->x108_costume_joint, NULL, &part);
        m->end = used;
        CHECK(m->end > m->first);
        if (live && (fp->kind == Ft_Kind_MasterH || fp->kind == Ft_Kind_CrezyH))
            sort_model_passes(m);
    }
#ifdef STOCK_CALLBACKS
    if (live && count) {
        CHECK(!fighter_indices.geometry);
        fighter_indices.first = models[1].first;
        fighter_indices.end = used;
        cache_geometry(&fighter_indices);
        AUDIO_PUMP();
    }
#endif
}

void demo_prepare(HSD_GObj** fighters, int count)
{
    if (count == 2) prepare_stock_hud(NULL);
    prepare_stage();
    prepare_fighters(fighters, count, false);
}

static void prepare_item(DisplayModel* model, int kind, Mtx transform)
{
    model->item = true;
    model->first = used;
    HSD_Joint* root = vita_item_model(kind, &model->archive);
    hierarchy(model, root, transform, NULL);
    model->end = used;
    CHECK(model->end > model->first);
    sort_model_passes(model);
}

static MtxPtr envelope_source(Bone* bones, unsigned count, HSD_Joint* joint, bool rigid)
{
    unsigned i = 0;
    while (i < count && bones[i].desc != joint) ++i;
    CHECK(i < count);
    CHECK(rigid || bones[i].desc->mtx);
    return rigid ? bones[i].world : bones[i].skin;
}

static inline void add_influence(MtxPtr dst, MtxPtr src, float weight)
{
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 4; ++c) dst[r][c] += weight * src[r][c];
}

// Resolve only visible live costumes, after hierarchy() has visited all joints.
// fighter_pose() overwrites these matrices in place for each new pose.
static FighterPalette* bind_fighter_palette(DisplayModel* m, Batch* b)
{
    unsigned count = 0, terms = 0;
    for (;;) {
        extent(m->archive, &b->envelopes[count], sizeof(*b->envelopes));
        HSD_EnvelopeDesc* e = b->envelopes[count];
        if (!e) break;
        CHECK(count < 10);
        for (;; ++e) {
            extent(m->archive, e, sizeof(*e));
            if (!e->joint) break;
            ++terms;
        }
        ++count;
    }
    FighterPalette* palette;
    CHECK(terms <= (SIZE_MAX - sizeof(*palette)) / sizeof(*palette->terms));
    palette = malloc(sizeof(*palette) + terms * sizeof(*palette->terms));
    CHECK(palette);
    palette->count = count;
    unsigned next = 0;
    for (unsigned n = 0; n < count; ++n) {
        float total = 0;
        for (HSD_EnvelopeDesc* e = b->envelopes[n]; e->joint; ++e) {
            MtxPtr src = envelope_source(m->bones, m->count, e->joint, e->weight == 1);
            palette->terms[next++] = (FighterInfluence){src, e->weight};
            total += e->weight;
        }
        CHECK(fabsf(total - 1) < .001f);
        palette->end[n] = next;
    }
    return palette;
}

static unsigned envelope_palette(HSD_Archive* archive, Bone* bones, unsigned count,
                                 HSD_EnvelopeList* envelopes, bool live, Mtx* matrices,
                                 MtxPtr model_node)
{
    unsigned n = 0;
    for (;;) {
        extent(archive, &envelopes[n], sizeof(*envelopes));
        HSD_EnvelopeDesc* e = envelopes[n];
        if (!e) return n;
        CHECK(n < 10);
        float total = 0;
        for (;;) {
            extent(archive, e, sizeof(*e));
            if (!e->joint) break;
            float weight = live ? e->weight : number(e->weight);
            total += weight;
            MtxPtr src = envelope_source(bones, count, e->joint, weight == 1 && !model_node);
            add_influence(matrices[n], src, weight);
            ++e;
        }
        CHECK(fabsf(total - 1) < .001f);
        if (model_node) C_MTXConcat(matrices[n], model_node, matrices[n]);
        ++n;
    }
}

static unsigned blend_palette(const FighterPalette* p, Mtx* matrices)
{
    unsigned j = 0;
    for (unsigned n = 0; n < p->count; ++n) {
        for (; j < p->end[n]; ++j)
            add_influence(matrices[n], p->terms[j].source, p->terms[j].weight);
    }
    return p->count;
}

static unsigned palette(DisplayModel* m, Batch* b, Mtx* matrices)
{
    if (b->envelopes && m->live && m->fighter) {
        bool reused = b->palette != NULL;
        if (!reused) b->palette = bind_fighter_palette(m, b);
        const FighterPalette* p = b->palette;
#ifdef MANUAL_VS_HARDWARE
        if (reused && p->count) manual_times.bone_saved += p->end[p->count - 1];
#endif
        return blend_palette(p, matrices);
    }
    if (b->envelopes) {
        MtxPtr node = NULL;
#ifdef STOCK_CALLBACKS
        Mtx correction;
        // Brinstar's supports and the trophy vortex use model-space vertices below the
        // skeleton root. Even single-weight entries need the inverse bind.
        if (m->ground && (stage_info.grkind == Gr_Kind_Zebes || trophy_tussle()))
            node = _HSD_mkEnvelopeModelNodeMtx(b->bone->pose, correction);
#endif
        return envelope_palette(m->archive, m->bones, m->count, b->envelopes, m->live, matrices, node);
    }
    C_MTXCopy(b->bone->world, matrices[0]);
    if (b->skin_joint) {
        // HSD loads the second rigid joint into GX_PNMTX1, without inverse bind.
        C_MTXCopy(envelope_source(m->bones, m->count, b->skin_joint, true), matrices[1]);
        return 2;
    }
    return 1;
}

static void animate_demo_fighter(Fighter* fp)
{
    float scale = ftCommon_GetModelScale(fp);
    Vec3 size = {scale, scale, scale};
    HSD_JObj* root = fp->x8AC_animSkeleton;
    HSD_JObjSetTranslate(root, &fp->cur_pos);
    HSD_JObjSetRotationY(root, fp->facing_dir * MTXDegToRad(90.f));
    HSD_JObjSetScale(root, &size);
    if (fp->kind == Ft_Kind_Koopa) {
        DynamicsDesc* dyn = &fp->dynamic_bone_sets[0].dyn_desc;
        if (!fp->dynamics_num) {
            BoneDynamicsTemplate* chain = fp->ft_data->x2C->x0.ftDynamicBones;
            CHECK((unsigned)chain->bone_id < ftPartsTable[fp->kind]->parts_num);
            HSD_JObj* hair = fp->parts[chain->bone_id].x4_jobj2;
            CHECK(hair && hair->child);
            lb_8000FD48(hair, dyn, chain->dyn_desc.count);
            CHECK(dyn->count == chain->dyn_desc.count);
            lb_80011710(&chain->dyn_desc, dyn);
            fp->dynamics_num = 1;
        }
        lb_8001044C(dyn, NULL, 0, fp->cur_pos.y, false, 0, 0, false);
    }
}

static void fighter_pose(DisplayModel* m)
{
    if (!m->live) animate_demo_fighter(m->fighter);
    for (unsigned i = 0; i < m->count; ++i) {
        Bone* bone = &m->bones[i];
        HSD_JObjSetupMatrix(bone->pose);
        C_MTXCopy(bone->pose->mtx, bone->world);
        if (bone->desc->mtx) C_MTXConcat(bone->world, bone->desc->mtx, bone->skin);
    }
}

static Vec2 background_coord(HSD_TObj* t, const float* uv, vita2d_texture* image)
{
    CHECK(t && t->scale.x && t->scale.y && !t->rotate.x && !t->rotate.y && !t->rotate.z);
    float v = (uv[1]-t->translate.y)*t->repeat_t/t->scale.y - (t->wrap_t == GX_MIRROR);
    if (stage_info.grkind == Gr_Kind_Zebes)
        v *= (float)t->imagedesc->height / vita2d_texture_get_height(image);
    return (Vec2){(uv[0]-t->translate.x)*t->repeat_s/t->scale.x,
                  v};
}

static unsigned star_range(Batch* b, float clip[4][4], Mtx world, Mtx normal,
                           vita2d_color_vertex* out, unsigned first, unsigned end)
{
    unsigned n = 0;
    GXColor base;
    memcpy(&base, &b->color, sizeof(base));
    Vec3 ambient_rgb = ambient_color(b->material->mat->ambient);
    for (unsigned j = first; j < end; ++j) {
        const float* v = positions[b->first+j];
        float w = clip[3][0]*v[0] + clip[3][1]*v[1] + clip[3][2]*v[2] + clip[3][3];
        if (w <= 0) continue;
        float x = clip[0][0]*v[0] + clip[0][1]*v[1] + clip[0][2]*v[2] + clip[0][3];
        if (fabsf(x) > w * 1.01f) continue;
        float y = clip[1][0]*v[0] + clip[1][1]*v[1] + clip[1][2]*v[2] + clip[1][3];
        if (fabsf(y) > w * 1.01f) continue;
        Vec3 src = {v[0],v[1],v[2]}, pos;
        C_MTXMultVec(world, &src, &pos);
        unsigned color = illumination(ambient_rgb, pos, direction(normal, b->normals[j]), base);
        out[n++] = (vita2d_color_vertex){pos.x,pos.y,pos.z,color};
    }
    return n;
}

#ifdef VITA_STADIUM_FAST
static unsigned crew_running;
#endif
#ifdef VITA_REGULAR_ENDING
static void crew_start(void);
static void crew_join(void);
enum { StarChunk = 256 };
static struct {
    Batch* batch;
    float (*clip)[4];
    MtxPtr world, normal;
    vita2d_color_vertex* out;
    unsigned next, counts[sizeof(ground_scratch) / sizeof(vita2d_color_vertex) / StarChunk];
} star_work;

static void claim_stars(void)
{
    Batch* b = star_work.batch;
    for (;;) {
        unsigned first = __atomic_fetch_add(&star_work.next, StarChunk, __ATOMIC_RELAXED);
        if (first >= b->count) return;
        unsigned end = first + StarChunk;
        star_work.counts[first / StarChunk] =
            star_range(b, star_work.clip, star_work.world, star_work.normal,
                       star_work.out + first, first, end < b->count ? end : b->count);
    }
}
#endif

static void draw_stars(Batch* b, const float* p, Mtx world, Mtx normal)
{
    if (cloak_ready && b == cloak_star_batch) {
        if (cloak_star_count) demo_points(p, cloak_stars, cloak_star_count, point_width);
        return;
    }
    // Test the point centers in local space before transforming and lighting them.
    float clip[4][4];
    for (unsigned row = 0; row < 4; ++row)
        for (unsigned col = 0; col < 4; ++col)
            clip[row][col] = p[row]*world[0][col] + p[4+row]*world[1][col] +
                             p[8+row]*world[2][col] + (col == 3 ? p[12+row] : 0);
    vita2d_color_vertex* out;
#ifdef VITA_STADIUM_FAST
    // demo_points expands these centers synchronously. Only the cloak replay
    // needs them to survive the next scratch allocation.
    if (!cloak_capture && (tune.cached & 32) && b->count * sizeof(*out) <= sizeof(ground_scratch))
        out = (vita2d_color_vertex*)ground_scratch;
    else
#endif
        out = vita2d_pool_memalign(b->count * sizeof(*out), 16);
    CHECK(out);
    unsigned n = 0;
#ifdef VITA_REGULAR_ENDING
    if (stage_info.grkind == Gr_Kind_Izumi && out == (void*)ground_scratch &&
        b->count >= 1024 && !crew_running) {
        star_work.batch = b;
        star_work.clip = clip;
        star_work.world = world;
        star_work.normal = normal;
        star_work.out = out;
        star_work.next = 0;
        crew_start();
        claim_stars();
        crew_join();
        star_work.batch = NULL;
        // Compact visible centers in input order before expanding them into quads.
        for (unsigned first = 0; first < b->count; first += StarChunk) {
            unsigned count = star_work.counts[first / StarChunk];
            if (count && n != first) memmove(out + n, out + first, count * sizeof(*out));
            n += count;
        }
    } else
#endif
        n = star_range(b, clip, world, normal, out, 0, b->count);
    if (cloak_capture && p == projection && stage_info.grkind == Gr_Kind_Izumi) {
        cloak_star_batch = b;
        cloak_stars = out;
        cloak_star_count = n;
    }
    if (n) demo_points(p, out, n, point_width);
}

#if !defined(VITA_CLOAK_CONTROL) && !defined(VITA_CLOAK_SOLO)
#define FAST_REFRACTION
static inline unsigned refract_index(float value)
{
    // Match fmaxf(0, NaN) as well as clamping the edge of the 32x32 map.
    return !(value > 0) ? 0 : value >= 31 ? 31 : (unsigned)value;
}
#endif

#ifdef STOCK_CALLBACKS
static const u8* cloak_map(const Fighter* fp)
{
    extern const u8* vita_refract_map(unsigned);
    // Phase zero has zero gain. Keep the ripple visible on a resting cloak.
    unsigned phase = fp->smash_attrs.x2134_vibrateFrame;
    const u8* map = vita_refract_map(phase ? phase : 2);
    CHECK(map);
    return map;
}
#endif

static void refracted_vertices(Batch* b, const float* p, Mtx* matrices, Mtx* normals,
                               unsigned count, const u8* map, vita2d_texture_vertex* out)
{
#ifdef FAST_REFRACTION
    static float offset_s[256], offset_t[256];
    static bool initialized;
    if (!initialized) {
        for (int i = 0; i < 256; ++i) {
            offset_s[i] = (i-128) / (32.f*320);
            offset_t[i] = (i-128) / (32.f*240);
        }
        initialized = true;
    }
#endif
    MtxPtr view = p == reflected ? mirror_view : camera_view;
    Vec3 right = {view[0][0],view[0][1],view[0][2]};
    Vec3 up = {view[1][0],view[1][1],view[1][2]};
    for (unsigned j = 0; j < b->count; ++j) {
        unsigned k = b->first + j, slot = indices[k] / 3;
        CHECK(slot < count);
        Vec3 src = {positions[k][0], positions[k][1], positions[k][2]}, v;
        C_MTXMultVec(matrices[slot], &src, &v);
        float w = p[3]*v.x + p[7]*v.y + p[11]*v.z + p[15];
        float scale = fabsf(w) > 1e-6f ? .5f / w : 0;
        float u = .5f + scale * (p[0]*v.x + p[4]*v.y + p[8]*v.z + p[12]);
        float t = .5f - scale * (p[1]*v.x + p[5]*v.y + p[9]*v.z + p[13]);
        if (b->normals) {
            Vec3 n = direction(normals[slot], b->normals[j]);
#ifdef FAST_REFRACTION
            unsigned x = refract_index(16 + 16*dot(n,right));
            unsigned y = refract_index(16 - 16*dot(n,up));
#else
            unsigned x = fminf(31, fmaxf(0, 16 + 16*dot(n,right)));
            unsigned y = fminf(31, fmaxf(0, 16 - 16*dot(n,up)));
#endif
            // lbRefract's tiled IA8 displacement is biased by 128, in 1/32 texels.
            const u8* st = map + ((y/4)*8 + x/4)*32 + ((y%4)*4 + x%4)*2;
#ifdef FAST_REFRACTION
            u -= offset_s[st[0]];
            t -= offset_t[st[1]];
#else
            u -= (st[0]-128) / (32.f*320);
            t -= (st[1]-128) / (32.f*240);
#endif
        }
        out[j] = (vita2d_texture_vertex){v.x,v.y,v.z,u,t};
    }
}

static void submit_refracted(Batch* b, const float* p, vita2d_texture_vertex* out)
{
    GXColor white = {255,255,255,255};
    if (b->elements) {
        unsigned bytes = b->element_count * sizeof(u16);
        u16* elements = b->geometry ? b->geometry->elements : vita2d_pool_memalign(bytes, 16);
        CHECK(elements);
        if (!b->geometry) memcpy(elements, b->elements, bytes);
#ifdef MANUAL_VS_HARDWARE
        else manual_times.fighter_indices += b->element_count;
#endif
        demo_indexed(p, out, b->element_count, cloak_target, white, false, false, elements, NULL);
    } else demo_submit(p, out, b->count, cloak_target, white, false, true);
}

// Indexed fighter meshes already split UV and normal seams. Emit both streams
// together without testing the ground, fog and multi-layer paths per vertex.
// Keep the hot loop out of draw_model's large stack frame on Cortex-A9.
#ifdef VITA_STADIUM_FAST
static inline float32x4_t load_xyz(const float* p)
{
    return vcombine_f32(vld1_f32(p), vld1_dup_f32(p + 2));
}

static inline float32x4_t inverse_sqrt(float32x4_t v)
{
    float32x4_t e = vrsqrteq_f32(v);
    e = vmulq_f32(e, vrsqrtsq_f32(vmulq_f32(v, e), e));
    return vmulq_f32(e, vrsqrtsq_f32(vmulq_f32(v, e), e));
}

static inline float32x4_t only(uint32x4_t mask, float32x4_t v)
{
    return vreinterpretq_f32_u32(vandq_u32(mask, vreinterpretq_u32_f32(v)));
}

// (x,y,z,0) -> (y,z,x,0)
static inline float32x4_t rotate_xyz(float32x4_t v)
{
    float32x2_t lo = vget_low_f32(v), hi = vget_high_f32(v);
    return vcombine_f32(vext_f32(lo, hi, 1), vrev64_f32(vext_f32(hi, lo, 1)));
}

static inline float32x4_t cross_xyz(float32x4_t a, float32x4_t b)
{
    return rotate_xyz(vmlsq_f32(vmulq_f32(a, rotate_xyz(b)), rotate_xyz(a), b));
}

// Columns of a 3x4 row-major matrix, each padded with zero.
static inline void matrix_columns(Mtx m, float32x4_t* column)
{
    float32x4x2_t a = vtrnq_f32(vld1q_f32(m[0]), vld1q_f32(m[1]));
    float32x4x2_t b = vtrnq_f32(vld1q_f32(m[2]), vdupq_n_f32(0));
    column[0] = vcombine_f32(vget_low_f32(a.val[0]), vget_low_f32(b.val[0]));
    column[1] = vcombine_f32(vget_low_f32(a.val[1]), vget_low_f32(b.val[1]));
    column[2] = vcombine_f32(vget_high_f32(a.val[0]), vget_high_f32(b.val[0]));
    column[3] = vcombine_f32(vget_high_f32(a.val[1]), vget_high_f32(b.val[1]));
}

// Same transform and two-light model as the scalar path, four vertices at a time.
static __attribute__((noinline)) void lit_fighter_vertices_with(
                                 const Batch* b, Mtx* matrices, Mtx* normal_matrices,
                                 unsigned count, Vec3 ambient_rgb, void* out,
                                 vita2d_color_vertex* shade, const PointLight* lights, unsigned lights_used)
{
    GXColor base;
    memcpy(&base, &b->color, sizeof(base));
    if (shade) base = (GXColor){255,255,255,255};
    bool white = base.r == 255 && base.g == 255 && base.b == 255;
    vita2d_color_vertex* restrict colors_out = shade ? shade : out;
    vita2d_texture_vertex* restrict tex_out = shade ? out : NULL;
    const float (*pos)[3] = positions + b->first;
    const float (*uv)[2] = coords + b->first;
    const u8* slots = indices + b->first;
    const float (*norm)[3] = b->normals;
    unsigned vertices = b->count;
    float32x4_t place[10][4], turn[10][3];
    CHECK(count <= COUNT(place));
    for (unsigned s = 0; s < count; ++s) {
        matrix_columns(matrices[s], place[s]);
        if (normal_matrices) {
            float32x4_t columns[4];
            matrix_columns(normal_matrices[s], columns);
            turn[s][0] = columns[0];
            turn[s][1] = columns[1];
            turn[s][2] = columns[2];
            continue;
        }
        // The normals are normalized afterwards, so the cofactor matrix with the
        // determinant's sign gives the same directions as the inverse transpose.
        float32x4_t c0 = place[s][0], c1 = place[s][1], c2 = place[s][2];
        float32x4_t n0 = cross_xyz(c1, c2), n1 = cross_xyz(c2, c0), n2 = cross_xyz(c0, c1);
        float32x4_t d = vmulq_f32(c0, n0);
        float det = vgetq_lane_f32(d, 0) + vgetq_lane_f32(d, 1) + vgetq_lane_f32(d, 2);
        float32x4_t sign = vdupq_n_f32(det > 0 ? 1.f : det < 0 ? -1.f : 0.f);
        turn[s][0] = vmulq_f32(n0, sign);
        turn[s][1] = vmulq_f32(n1, sign);
        turn[s][2] = vmulq_f32(n2, sign);
    }
    const float32x4_t top = vdupq_n_f32(255), one = vdupq_n_f32(1), zero = vdupq_n_f32(0);
    const uint32x4_t alpha = vdupq_n_u32((unsigned)base.a << 24);
    // The GPU block is uncached. Assemble in cache, then copy whole runs.
    enum { Run = 64 };
    vita2d_color_vertex color_run[Run] __attribute__((aligned(64)));
    vita2d_texture_vertex tex_run[Run] __attribute__((aligned(64)));
    const bool cached = tune.cached;
    for (unsigned j = 0; j < vertices; j += 4) {
        unsigned lanes = vertices - j < 4 ? vertices - j : 4;
        // Fighter data is cold by the time it is drawn. Ask for it well ahead.
        if (tune.aux & 2) {
            __builtin_prefetch((const char*)pos[j] + 256);
            __builtin_prefetch((const char*)pos[j] + 288);
            __builtin_prefetch((const char*)norm[j] + 256);
            __builtin_prefetch((const char*)norm[j] + 288);
            __builtin_prefetch((const char*)uv[j] + 256);
        }
        float32x4_t v[4], n[4];
        for (unsigned i = 0; i < 4; ++i) {
            unsigned k = j + (i < lanes ? i : lanes - 1);
            unsigned slot = slots[k] / 3;
            CHECK(slots[k] % 3 == 0 && slot < count);
            float32x4_t p = load_xyz(pos[k]), d = load_xyz(norm[k]);
            const float32x4_t* m = place[slot];
            const float32x4_t* r = turn[slot];
            v[i] = vmlaq_lane_f32(m[3], m[0], vget_low_f32(p), 0);
            v[i] = vmlaq_lane_f32(v[i], m[1], vget_low_f32(p), 1);
            v[i] = vmlaq_lane_f32(v[i], m[2], vget_high_f32(p), 0);
            n[i] = vmulq_lane_f32(r[0], vget_low_f32(d), 0);
            n[i] = vmlaq_lane_f32(n[i], r[1], vget_low_f32(d), 1);
            n[i] = vmlaq_lane_f32(n[i], r[2], vget_high_f32(d), 0);
        }
        float32x4x2_t a0 = vtrnq_f32(v[0], v[1]), a1 = vtrnq_f32(v[2], v[3]);
        float32x4_t x = vcombine_f32(vget_low_f32(a0.val[0]), vget_low_f32(a1.val[0]));
        float32x4_t y = vcombine_f32(vget_low_f32(a0.val[1]), vget_low_f32(a1.val[1]));
        float32x4_t z = vcombine_f32(vget_high_f32(a0.val[0]), vget_high_f32(a1.val[0]));
        float32x4x2_t b0 = vtrnq_f32(n[0], n[1]), b1 = vtrnq_f32(n[2], n[3]);
        float32x4_t nx = vcombine_f32(vget_low_f32(b0.val[0]), vget_low_f32(b1.val[0]));
        float32x4_t ny = vcombine_f32(vget_low_f32(b0.val[1]), vget_low_f32(b1.val[1]));
        float32x4_t nz = vcombine_f32(vget_high_f32(b0.val[0]), vget_high_f32(b1.val[0]));
        float32x4_t length = vmlaq_f32(vmlaq_f32(vmulq_f32(nx,nx), ny, ny), nz, nz);
        uint32x4_t valid = vandq_u32(vcgtq_f32(length, vdupq_n_f32(1e-16f)),
                                     vcleq_f32(length, vdupq_n_f32(3.4e38f)));
        float32x4_t scale = only(valid, inverse_sqrt(length));
        nx = vmulq_f32(nx, scale); ny = vmulq_f32(ny, scale); nz = vmulq_f32(nz, scale);
        float32x4_t red = vdupq_n_f32(ambient_rgb.x);
        float32x4_t green = vdupq_n_f32(ambient_rgb.y);
        float32x4_t blue = vdupq_n_f32(ambient_rgb.z);
        for (unsigned i = 0; i < lights_used; ++i) {
            const PointLight* l = &lights[i];
            float32x4_t dx = vdupq_n_f32(l->position.x), dy = vdupq_n_f32(l->position.y);
            float32x4_t dz = vdupq_n_f32(l->position.z), k;
            if (l->infinite) {
                k = vdupq_n_f32(l->distance > 0 ? 1.f / l->distance : 0);
            } else {
                dx = vsubq_f32(dx, x); dy = vsubq_f32(dy, y); dz = vsubq_f32(dz, z);
                float32x4_t d2 = vmlaq_f32(vmlaq_f32(vmulq_f32(dx,dx), dy, dy), dz, dz);
                float32x4_t inv_d = inverse_sqrt(d2);
                float32x4_t fall = l->falloff < 0
                    ? vmlaq_n_f32(one, vmulq_f32(d2, inv_d), -l->falloff)
                    : vmlaq_n_f32(one, d2, l->falloff);
                float32x4_t inv = vrecpeq_f32(fall);
                inv = vmulq_f32(inv, vrecpsq_f32(fall, inv));
                inv = vmulq_f32(inv, vrecpsq_f32(fall, inv));
                k = vmulq_f32(inv_d, inv);
            }
            float32x4_t cosine = vmlaq_f32(vmlaq_f32(vmulq_f32(nx,dx), ny, dy), nz, dz);
            k = only(vcgtq_f32(cosine, zero), vmulq_f32(k, cosine));
            red = vmlaq_n_f32(red, k, l->color.x);
            green = vmlaq_n_f32(green, k, l->color.y);
            blue = vmlaq_n_f32(blue, k, l->color.z);
        }
        red = vminq_f32(red, top); green = vminq_f32(green, top); blue = vminq_f32(blue, top);
        if (!white) {
            red = vmulq_n_f32(red, base.r / 255.f);
            green = vmulq_n_f32(green, base.g / 255.f);
            blue = vmulq_n_f32(blue, base.b / 255.f);
        }
        uint32x4_t rgba = vorrq_u32(vorrq_u32(vcvtq_u32_f32(red), vshlq_n_u32(vcvtq_u32_f32(green), 8)),
                                    vorrq_u32(vshlq_n_u32(vcvtq_u32_f32(blue), 16), alpha));
        uint32_t packed[4];
        vst1q_u32(packed, rgba);
        unsigned at = cached ? j % Run : j;
        vita2d_color_vertex* c_to = (cached ? color_run : colors_out) + at;
        vita2d_texture_vertex* t_to = !tex_out ? NULL : (cached ? tex_run : tex_out) + at;
        for (unsigned i = 0; i < lanes; ++i) {
            if (t_to) {
                vst1q_f32(&t_to[i].x, vsetq_lane_f32(uv[j+i][0], v[i], 3));
                t_to[i].v = uv[j+i][1];
            }
            vst1q_f32(&c_to[i].x,
                      vreinterpretq_f32_u32(vsetq_lane_u32(packed[i], vreinterpretq_u32_f32(v[i]), 3)));
        }
        if (cached && !(tune.cached & 8) && (at + 4 == Run || j + 4 >= vertices)) {
            memcpy(colors_out + j - at, color_run, (at + lanes) * sizeof(*color_run));
            if (tex_out) memcpy(tex_out + j - at, tex_run, (at + lanes) * sizeof(*tex_run));
        }
    }
}

static void lit_fighter_vertices(const Batch* b, Mtx* matrices, Mtx* normal_matrices,
                                 unsigned count, Vec3 ambient_rgb, void* out,
                                 vita2d_color_vertex* shade)
{
    lit_fighter_vertices_with(b, matrices, normal_matrices, count, ambient_rgb, out, shade,
                              points, light_count);
}
#else
static __attribute__((noinline)) void lit_fighter_vertices(
                                 const Batch* b, Mtx* matrices, Mtx* normal_matrices,
                                 unsigned count, Vec3 ambient_rgb, void* out,
                                 vita2d_color_vertex* shade)
{
    GXColor base;
    memcpy(&base, &b->color, sizeof(base));
    if (shade) base = (GXColor){255,255,255,255};
    bool white = base.r == 255 && base.g == 255 && base.b == 255;
    vita2d_color_vertex* restrict colors_out = shade ? shade : out;
    vita2d_texture_vertex* restrict tex_out = shade ? out : NULL;
    const float (*pos)[3] = positions + b->first;
    const float (*uv)[2] = coords + b->first;
    const u8* slots = indices + b->first;
    const float (*norm)[3] = b->normals;
    unsigned vertices = b->count;
    for (unsigned j = 0; j < vertices; ++j) {
        unsigned slot = slots[j] / 3;
        CHECK(slots[j] % 3 == 0 && slot < count);
        Vec3 src = {pos[j][0], pos[j][1], pos[j][2]}, v;
        C_MTXMultVec(matrices[slot], &src, &v);
        Vec3 normal = direction(normal_matrices[slot], norm[j]);
        Vec3 rgb = lit_rgb(ambient_rgb, v, normal);
        unsigned color = white ?
            RGBA8((unsigned)rgb.x, (unsigned)rgb.y, (unsigned)rgb.z, (unsigned)base.a) :
            modulate_rgb(rgb, base);
        if (tex_out)
            tex_out[j] = (vita2d_texture_vertex){v.x,v.y,v.z,uv[j][0],uv[j][1]};
        colors_out[j] = (vita2d_color_vertex){v.x,v.y,v.z,color};
    }
}
#endif

static inline bool fog_vertex(const float* p, Vec3 v, vita2d_color_vertex* out)
{
    float z = p[3]*v.x + p[7]*v.y + p[11]*v.z + p[15];
    float amount = (z - fog->start) / (fog->end - fog->start);
    unsigned a = amount <= 0 ? 0 : amount >= 1 ? 255 : (unsigned)(amount * 255);
    *out = (vita2d_color_vertex){v.x,v.y,v.z,RGBA8(fog->color.r,fog->color.g,fog->color.b,a)};
    return a != 0;
}

#ifndef VITA_STADIUM_CLOAK
// index_mesh has already resolved repeated records and split matrix, UV
// and color seams. Keep scrolling surfaces in this loop even with fog.
static __attribute__((noinline)) bool indexed_ground_vertices(
    const Batch* b, Mtx* matrices, unsigned count, const float* p, void* out,
    vita2d_color_vertex* shade, vita2d_color_vertex* mist, const float (*uv)[4])
{
    bool visible_fog = false;
    vita2d_texture_vertex* restrict tex = b->texture ? out : NULL;
    vita2d_color_vertex* restrict color = b->texture ? shade : out;
    for (unsigned j = 0; j < b->count; ++j) {
        unsigned k = b->first + j, slot = indices[k] / 3;
        CHECK(indices[k] % 3 == 0 && slot < count);
        Vec3 src = {positions[k][0], positions[k][1], positions[k][2]}, v;
        C_MTXMultVec(matrices[slot], &src, &v);
        if (tex) {
            float s = coords[k][0], t = coords[k][1];
            if (uv) {
                s = uv[0][0]*coords[k][0] + uv[0][1]*coords[k][1] + uv[0][3];
                t = uv[1][0]*coords[k][0] + uv[1][1]*coords[k][1] + uv[1][3];
            }
            tex[j] = (vita2d_texture_vertex){v.x,v.y,v.z,s,t};
        }
        if (color) color[j] = (vita2d_color_vertex){v.x,v.y,v.z,b->vertex_color ? colors[k] : b->color};
        if (mist) visible_fog |= fog_vertex(p, v, &mist[j]);
    }
    return visible_fog;
}
#ifdef VITA_STADIUM_FAST
#include "ground_vertices.inc"
#endif
#endif

#ifdef VITA_STADIUM_PREP
// CPU-only scratch, valid for one presentation. Never submit these addresses.
static struct {
    bool collecting;
    unsigned stage_count, mesh_count, vertex_count;
    struct StageStream {
        Mtx world;
        unsigned first, color;
    } stage[COUNT(batches)];
    vita2d_texture_vertex stage_vertices[4096];
    vita2d_color_vertex stage_colors[4096];
    struct ObjectMesh {
        HSD_Archive* archive;
        HSD_PObjDesc* desc;
        unsigned first, count;
    } meshes[128];
    float xyz[8192][3], uv[8192][2];
    u8 slots[8192];
} prep;

static void collect_joints(HSD_JObj* j, HSD_JObj** joints, unsigned* index, unsigned end)
{
    for (; j; j = j->next) {
        CHECK(*index < end);
        joints[(*index)++] = j;
        collect_joints(j->child, joints, index, end);
    }
}

static void prepare_ground_mesh(struct GroundMesh* mesh, HSD_JObj* root)
{
    HSD_JObj* joints[COUNT(models[0].bones)];
    unsigned index = mesh->bone;
    collect_joints(root, joints, &index, mesh->end_bone);
    CHECK(index == mesh->end_bone);
    for (unsigned i = mesh->first; i < mesh->end; ++i) {
        Batch* b = &batches[i];
        struct CachedGeometry* g = b->geometry;
        if (!g || !g->vertices || !b->count || b->texture_slots ||
            (b->texture && b->vertex_color) || prep.stage[i].first) continue;
        unsigned bone = b->bone - models[0].bones;
        if (bone < mesh->bone || bone >= mesh->end_bone) continue;
        HSD_JObj* j = joints[bone];
        if (j->flags & (JOBJ_MTX_DIRTY | JOBJ_HIDDEN)) continue;
        if (g->ready && !memcmp(g->world, j->mtx, sizeof(Mtx)) &&
            (b->texture || b->vertex_color || g->color == b->color)) continue;
        if (b->count > COUNT(prep.stage_vertices) - prep.stage_count) {
            ++manual_times.prep_full;
            continue;
        }
        struct StageStream* s = &prep.stage[i];
        C_MTXCopy(j->mtx, s->world);
        s->color = b->color;
        s->first = prep.stage_count + 1;
        void* dst = b->texture ? (void*)(prep.stage_vertices + prep.stage_count) :
                                 (void*)(prep.stage_colors + prep.stage_count);
        indexed_ground_vertices(b, &s->world, 1, NULL, dst, NULL, NULL, NULL);
        prep.stage_count += b->count;
        manual_times.prep_stage += b->count;
    }
}
#endif

static void refresh_model_color(Batch* b)
{
    if (b->live_draw && !b->texture &&
        (b->material->rendermode & RENDER_DIFFUSE_BITS) == RENDER_DIFFUSE_MAT) {
        // Costume callbacks recolor the live material, not the shared descriptor.
        HSD_MObj* material = b->live_draw->mobj;
        CHECK(material && material->mat);
        GXColor c = material->mat->diffuse;
        b->color = RGBA8(c.r,c.g,c.b,b->color >> 24);
    } else if (b->animated_material) {
        GXColor c = b->animated_material->mat->diffuse;
        b->color = RGBA8(c.r,c.g,c.b,255);
    }
}

static bool visible_fighter(const DisplayModel* m)
{
    return (player_count != 2 || m->live) && !m->fighter->is_sleeping &&
           (!m->live || (!m->fighter->invisible && !m->fighter->x221E_b5));
}

#ifdef MANUAL_VS_HARDWARE
// The main thread owns the pool and GXM. Between the two semaphore signals
// the worker only reads the second costume's frozen pose and writes its streams.
static struct {
    SceUID thread, start, done;
    DisplayModel* model;
    DisplayModel* cloaked;
    const u8* displacement;
    float projection[16];
    Mtx view;
    FighterGeometry streams[COUNT(batches)];
    bool ready;
    bool early;
    SceUID block;
    void* mapped;
    u8* scratch;
    unsigned used;
    PointLight lights[COUNT(points)];
    GXColor ambient, material[COUNT(batches)];
    unsigned color[COUNT(batches)];
    unsigned light_total;
} fighter_work;

#ifdef VITA_STADIUM_CPU
int benchmark_fighter_thread(void)
{
    return fighter_work.thread;
}
#endif

#ifdef VITA_STADIUM_FAST
// Extra fighters for each helper thread when more than two are prepared early.
static DisplayModel* early_list[2][2];
// Set when every fighter went through allocate_streams this frame.
static bool early_all;
#endif

static void prepare_range(DisplayModel* m, unsigned first, unsigned end, bool timed)
{
    for (unsigned i = first; i < end; ++i) {
        FighterGeometry* stream = &fighter_work.streams[i];
        if (!stream->vertices) continue;
        Batch* b = &batches[i];
#ifdef VITA_STADIUM_FAST
        uint64_t part = timed ? sceKernelGetProcessTimeWide() : 0;
#endif
        Mtx matrices[10] = {0}, normals[10];
        unsigned count = 1;
        if (b->palette) count = blend_palette(b->palette, matrices);
        else C_MTXCopy(b->bone->world, matrices[0]);
#ifdef VITA_STADIUM_FAST
        // The lit path derives its own normal matrices.
        const bool inverse = m == fighter_work.cloaked;
#else
        const bool inverse = true;
#endif
        for (unsigned k = 0; inverse && k < count; ++k)
            CHECK(C_MTXInvXpose(matrices[k], normals[k]));
#ifdef VITA_STADIUM_FAST
        if (timed) PASS_END(part, t_pal);
#endif
        if (m == fighter_work.cloaked)
            refracted_vertices(b, projection, matrices, normals, count,
                               fighter_work.displacement, stream->vertices);
        else {
#ifdef VITA_STADIUM_FAST
            if (fighter_work.early) {
                // Use the lights and material captured before the fence. The game
                // thread may already be lighting the stage for this frame.
                GXColor a = fighter_work.material[i], w = fighter_work.ambient;
                Vec3 rgb = {a.r * w.r / 255.f, a.g * w.g / 255.f, a.b * w.b / 255.f};
                if (tune.aux & 8)
                    lit_fighter_vertices_with(b, matrices, NULL, count, rgb, stream->vertices, stream->shade,
                                              fighter_work.lights, fighter_work.light_total);
                // Measuring only (aux bit 16): skip the vertex loop to time everything around it.
                if (!(tune.aux & 16))
                lit_fighter_vertices_with(b, matrices, NULL, count, rgb, stream->vertices, stream->shade,
                                          fighter_work.lights, fighter_work.light_total);
            } else
#endif
            lit_fighter_vertices(b, matrices, inverse ? normals : NULL, count, ambient_color(b->material->mat->ambient),
                                 stream->vertices, stream->shade);
        }
#ifdef VITA_STADIUM_FAST
        if (timed) PASS_END(part, t_vert);
#endif
    }
}

static void prepare_streams(DisplayModel* m)
{
#ifdef VITA_STADIUM_FAST
    // Only the game thread's share is timed.
    prepare_range(m, m->first, m->end, tune.serial && m == &models[1]);
#else
    prepare_range(m, m->first, m->end, false);
#endif
}

#ifdef VITA_STADIUM_FAST
// A second helper takes half of the first fighter's vertices. Like the first
// worker it only reads the frozen pose and lights and writes its own streams.
static struct {
    SceUID thread, start, done;
    DisplayModel* model;
    unsigned first, end;
} vertex_extra;

static int vertex_extra_worker(SceSize size, void* args)
{
    for (;;) {
        CHECK(sceKernelWaitSema(vertex_extra.start, 1, NULL) >= 0);
        if (!vertex_extra.model) return 0;
        prepare_range(vertex_extra.model, vertex_extra.first, vertex_extra.end, false);
        if (early_list[1][1]) prepare_streams(early_list[1][1]);
        CHECK(sceKernelSignalSema(vertex_extra.done, 1) >= 0);
    }
}

static void start_extra(DisplayModel* m, unsigned first, unsigned end)
{
    if (!vertex_extra.thread) {
        vertex_extra.start = sceKernelCreateSema("Vertex start", 0, 0, 1, NULL);
        vertex_extra.done = sceKernelCreateSema("Vertex done", 0, 0, 1, NULL);
        vertex_extra.thread = sceKernelCreateThread("Fighter vertices 2", vertex_extra_worker,
                                                    0x10000100, 0x10000, 0, 0, NULL);
        CHECK(vertex_extra.start >= 0 && vertex_extra.done >= 0 && vertex_extra.thread >= 0);
        if (tune.cpu3 & 4)
            sceKernelChangeThreadCpuAffinityMask(vertex_extra.thread, SCE_KERNEL_CPU_MASK_SYSTEM);
        CHECK(sceKernelStartThread(vertex_extra.thread, 0, NULL) >= 0);
    }
    vertex_extra.model = m;
    vertex_extra.first = first;
    vertex_extra.end = end;
    CHECK(sceKernelSignalSema(vertex_extra.start, 1) >= 0);
}

static void prepare_shared(DisplayModel* m)
{
    unsigned total = 0, share = 0, split = m->first;
    for (unsigned i = m->first; i < m->end; ++i)
        if (fighter_work.streams[i].vertices) total += batches[i].count;
    for (; split < m->end && share * 2 < total; ++split)
        if (fighter_work.streams[split].vertices) share += batches[split].count;
    start_extra(m, split, m->end);
    prepare_range(m, m->first, split, tune.serial);
    PASS_START(join);
    CHECK(sceKernelWaitSema(vertex_extra.done, 1, NULL) >= 0);
    PASS_END(join, worker_wait);
}

// Fighter crew: helper threads and, once it reaches the fighters, the game
// thread itself take half-fighter jobs from one list until none are left.
static struct { SceUID thread, start, done; } crew[3];
static struct EarlyItem { DisplayModel* m; unsigned first, end; } early_items[8];
static unsigned early_count, early_next;
static bool crew_stop;
#ifdef VITA_REGULAR_ENDING
static bool particle_jobs;
static void claim_particles(void);
#endif

static unsigned crew_us, crew_vertices;

static unsigned claim_fighters(void)
{
    unsigned spent = 0;
    for (;;) {
        unsigned k = __atomic_fetch_add(&early_next, 1, __ATOMIC_ACQ_REL);
        if (k >= early_count) return spent;
        uint64_t t = sceKernelGetProcessTimeWide();
        prepare_range(early_items[k].m, early_items[k].first, early_items[k].end, false);
        unsigned us = sceKernelGetProcessTimeWide() - t;
        spent += us;
        __atomic_add_fetch(&crew_us, us, __ATOMIC_RELAXED);
    }
}

static int crew_worker(SceSize size, void* args)
{
    unsigned id = *(unsigned*)args;
    for (;;) {
        CHECK(sceKernelWaitSema(crew[id].start, 1, NULL) >= 0);
        if (crew_stop) return 0;
#ifdef VITA_REGULAR_ENDING
        if (star_work.batch) claim_stars();
        else if (particle_jobs) claim_particles();
        else
#endif
        claim_fighters();
        CHECK(sceKernelSignalSema(crew[id].done, 1) >= 0);
    }
}

static void crew_start(void)
{
    unsigned size = tune.cpu3 & 16 ? 3 : 2;
    for (unsigned id = 0; id < size; ++id) {
        if (!crew[id].thread) {
            crew[id].start = sceKernelCreateSema("Crew start", 0, 0, 1, NULL);
            crew[id].done = sceKernelCreateSema("Crew done", 0, 0, 1, NULL);
            int priority = 0x10000100;
#ifdef VITA_REGULAR_ENDING
            // Leave the PCM output thread ahead of long effects passes.
            if (particle_jobs || star_work.batch) ++priority;
#endif
            crew[id].thread = sceKernelCreateThread("Render crew", crew_worker,
                                                    priority, 0x10000, 0, 0, NULL);
            CHECK(crew[id].start >= 0 && crew[id].done >= 0 && crew[id].thread >= 0);
            if (id == 2 && (tune.cpu3 & 4))
                sceKernelChangeThreadCpuAffinityMask(crew[id].thread, SCE_KERNEL_CPU_MASK_SYSTEM);
            CHECK(sceKernelStartThread(crew[id].thread, sizeof(id), &id) >= 0);
        }
        CHECK(sceKernelSignalSema(crew[id].start, 1) >= 0);
        crew_running |= 1u << id;
    }
}

static void crew_join(void)
{
    if (!crew_running) return;
#ifdef VITA_REGULAR_ENDING
    if (!particle_jobs && !star_work.batch)
#endif
        manual_times.t_vert += claim_fighters();
    PASS_START(join);
    for (unsigned id = 0; id < COUNT(crew); ++id)
        if (crew_running & (1u << id)) CHECK(sceKernelWaitSema(crew[id].done, 1, NULL) >= 0);
    PASS_END(join, worker_wait);
    manual_times.t_pal += __atomic_exchange_n(&crew_us, 0, __ATOMIC_RELAXED);
    crew_running = 0;
}

static void crew_release(void)
{
    crew_join();
    crew_stop = true;
    for (unsigned id = 0; id < COUNT(crew); ++id) {
        if (!crew[id].thread) continue;
        int ended;
        CHECK(sceKernelSignalSema(crew[id].start, 1) >= 0);
        CHECK(sceKernelWaitThreadEnd(crew[id].thread, &ended, NULL) >= 0 && !ended);
        CHECK(sceKernelDeleteThread(crew[id].thread) >= 0);
        CHECK(sceKernelDeleteSema(crew[id].start) >= 0);
        CHECK(sceKernelDeleteSema(crew[id].done) >= 0);
    }
    memset(crew, 0, sizeof(crew));
    crew_stop = false;
}

// Helpers still running from prepare_before_fence: bit 0 the first worker, bit 1 the second.
static unsigned early_pending;

static void join_early(void)
{
    crew_join();
    if (!early_pending) return;
    PASS_START(join);
    if (early_pending & 1) CHECK(sceKernelWaitSema(fighter_work.done, 1, NULL) >= 0);
    if (early_pending & 2) CHECK(sceKernelWaitSema(vertex_extra.done, 1, NULL) >= 0);
    PASS_END(join, worker_wait);
    early_pending = 0;
}
#endif

static int fighter_worker(SceSize size, void* args)
{
    for (;;) {
        CHECK(sceKernelWaitSema(fighter_work.start, 1, NULL) >= 0);
        DisplayModel* m = fighter_work.model;
        if (!m) return 0;
        prepare_streams(m);
#ifdef VITA_STADIUM_FAST
        if (early_list[0][1]) prepare_streams(early_list[0][1]);
#endif
        CHECK(sceKernelSignalSema(fighter_work.done, 1) >= 0);
    }
}

#ifdef VITA_STADIUM_FAST
enum { FighterScratchBytes = 768 * 1024 };  // up to four fighters
#else
enum { FighterScratchBytes = 384 * 1024 };
#endif

static bool can_prepare(const DisplayModel* m)
{
    return m->live && visible_fighter(m) && !m->fighter->x2226_b5 && !reuse_zoom;
}

static bool allocate_streams(DisplayModel* m)
{
    bool refract = fighter_work.early && m == fighter_work.cloaked;
    if (!refract && !can_prepare(m)) {
        // The other fighter can still use early streams this frame.
        if (fighter_work.early)
            memset(&fighter_work.streams[m->first], 0,
                   (m->end - m->first) * sizeof(*fighter_work.streams));
        return false;
    }
    unsigned vertices = 0;
    for (unsigned i = m->first; i < m->end; ++i) {
        Batch* b = &batches[i];
        FighterGeometry* stream = &fighter_work.streams[i];
        *stream = (FighterGeometry){0};
        if (!b->count || !b->elements || !b->normals || !b->live_draw ||
            (b->live_draw->flags & DOBJ_HIDDEN) || (b->bone->pose->flags & JOBJ_HIDDEN) ||
            (b->envelopes && !b->palette) || b->skin_joint || b->basis || b->texture_slots ||
            b->background_uv || b->monitor || b->decal || b->water || b->emboss ||
            b->reflection || (b->texture && b->texture == live_target)) continue;
        refresh_model_color(b);
        unsigned bytes = b->count * (b->texture || refract ? sizeof(vita2d_texture_vertex) : sizeof(vita2d_color_vertex));
        unsigned shades = b->texture && !refract ? b->count * sizeof(*stream->shade) : 0;
        if (fighter_work.early) {
            unsigned size = OSRoundUp32B(bytes) + shades;
            if (size > FighterScratchBytes - fighter_work.used) continue;
            u8* dst = fighter_work.scratch + fighter_work.used;
            fighter_work.used += size;
            stream->vertices = dst;
            if (shades) stream->shade = (vita2d_color_vertex*)(dst + OSRoundUp32B(bytes));
            fighter_work.color[i] = b->color;
            fighter_work.material[i] = b->material->mat->ambient;
        } else {
            stream->vertices = vita2d_pool_memalign(bytes, 16);
            CHECK(stream->vertices);
            if (shades) {
                stream->shade = vita2d_pool_memalign(shades, 16);
                CHECK(stream->shade);
            }
        }
        vertices += b->count;
    }
    return vertices != 0;
}

static bool queue_fighter(DisplayModel* m)
{
    if (!allocate_streams(m)) return false;
    if (!fighter_work.thread) {
        fighter_work.start = sceKernelCreateSema("Fighter start", 0, 0, 1, NULL);
        fighter_work.done = sceKernelCreateSema("Fighter done", 0, 0, 1, NULL);
        fighter_work.thread = sceKernelCreateThread("Fighter vertices", fighter_worker,
                                                    0x10000100, 0x10000, 0, 0, NULL);
        CHECK(fighter_work.start >= 0 && fighter_work.done >= 0 && fighter_work.thread >= 0);
        CHECK(sceKernelStartThread(fighter_work.thread, 0, NULL) >= 0);
    }
#ifdef VITA_STADIUM_FAST
    memset(early_list, 0, sizeof(early_list));
    early_all = false;
#endif
    fighter_work.model = m;
    CHECK(sceKernelSignalSema(fighter_work.start, 1) >= 0);
    return true;
}

static void join_fighter(void)
{
    PASS_START(join);
    CHECK(sceKernelWaitSema(fighter_work.done, 1, NULL) >= 0);
    PASS_END(join, worker_wait);
}

#ifdef VITA_STADIUM_FAST
static void start_first(DisplayModel* m)
{
    if (!fighter_work.thread) {
        fighter_work.start = sceKernelCreateSema("Fighter start", 0, 0, 1, NULL);
        fighter_work.done = sceKernelCreateSema("Fighter done", 0, 0, 1, NULL);
        fighter_work.thread = sceKernelCreateThread("Fighter vertices", fighter_worker,
                                                    0x10000100, 0x10000, 0, 0, NULL);
        CHECK(fighter_work.start >= 0 && fighter_work.done >= 0 && fighter_work.thread >= 0);
        CHECK(sceKernelStartThread(fighter_work.thread, 0, NULL) >= 0);
    }
    fighter_work.model = m;
    CHECK(sceKernelSignalSema(fighter_work.start, 1) >= 0);
}
#endif

static void prepare_before_fence(void)
{
#ifdef VITA_STADIUM_FAST
    // The GPU skins the fighters. No streams to build ahead.
    if (tune.cached & 512) return;
#endif
#ifdef VITA_STADIUM_FAST
    join_early();
#endif
    if (!fighter_work.scratch) {
        fighter_work.block = sceKernelAllocMemBlock("Fighter streams", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE,
                                                  2 * FighterScratchBytes, NULL);
        int result = fighter_work.block;
        if (result >= 0) {
            void* base;
            CHECK(!sceKernelGetMemBlockBase(fighter_work.block, &base));
            result = sceGxmMapMemory(base, 2 * FighterScratchBytes, SCE_GXM_MEMORY_ATTRIB_READ);
            if (result < 0) CHECK(!sceKernelFreeMemBlock(fighter_work.block));
            else fighter_work.mapped = base;
        }
        if (!fighter_work.mapped) {
            OSReport("Fighter stream mapping failed: %x; using CPU scratch\n", result);
            fighter_work.scratch = malloc(FighterScratchBytes);
            if (!fighter_work.scratch) {
                OSReport("Fighter scratch unavailable; using frame pool\n");
                return;
            }
        }
    }
    // At most one display is pending. Even a skipped preparation crosses
    // the retirement fence before another half can be selected.
    if (fighter_work.mapped) {
        u8* base = fighter_work.mapped;
        fighter_work.scratch = fighter_work.scratch == base ? base + FighterScratchBytes : base;
    }
    PASS_START(start);
    setup_lighting(true);
    memcpy(fighter_work.lights, points, sizeof(points));
    fighter_work.ambient = ambient;
    fighter_work.light_total = light_count;
    fighter_work.early = true;
    fighter_work.used = 0;
    fighter_work.cloaked = NULL;
#if !defined(VITA_STADIUM_CLOAK) || defined(VITA_CLOAK_COMBINED)
    // Only one cloak can accompany an eligible lit fighter. The worker
    // joins before any camera changes projection or samples the capture.
    if (fighter_work.mapped && models[1].fighter->x2226_b5 != models[2].fighter->x2226_b5) {
        DisplayModel* m = models[1].fighter->x2226_b5 ? &models[1] : &models[2];
        if (visible_fighter(m)) {
            fighter_work.cloaked = m;
            fighter_work.displacement = cloak_map(m->fighter);
            memcpy(fighter_work.projection, projection, sizeof(projection));
            C_MTXCopy(camera_view, fighter_work.view);
        }
    }
#endif
#ifdef VITA_STADIUM_FAST
    if ((tune.cpu3 & 8) && (!fighter_work.cloaked || player_count > 2)) {
        // Share every preparable fighter between the two helpers. The game
        // thread carries on with the stage and collects them before the first
        // fighter draw. A cloaked fighter is left to the ordinary draw path.
        fighter_work.cloaked = NULL;
        early_all = true;
        DisplayModel* list[4];
        unsigned n = 0;
        for (int i = 1; i <= player_count && i <= 4; ++i)
            if (allocate_streams(&models[i])) list[n++] = &models[i];
        memset(early_list, 0, sizeof(early_list));
        early_pending = 0;
        early_count = 0;
        for (unsigned k = 0; k < n; ++k) {
            DisplayModel* m = list[k];
            unsigned total = 0, share = 0, split = m->first;
            for (unsigned i = m->first; i < m->end; ++i)
                if (fighter_work.streams[i].vertices) total += batches[i].count;
            for (; split < m->end && share * 2 < total; ++split)
                if (fighter_work.streams[split].vertices) share += batches[split].count;
            early_items[early_count++] = (struct EarlyItem){m, m->first, split};
            if (split < m->end) early_items[early_count++] = (struct EarlyItem){m, split, m->end};
        }
        __atomic_store_n(&early_next, 0, __ATOMIC_RELEASE);
        if (early_count) crew_start();
        fighter_work.early = n != 0;
        PASS_END(start, early_us);
        return;
    }
#endif
    bool queued = queue_fighter(&models[2]);
    bool first = allocate_streams(&models[1]);
#ifdef VITA_STADIUM_FAST
    if ((tune.cpu3 & 8) && !fighter_work.cloaked) {
        // Each fighter gets a helper. The game thread carries on with the
        // stage and collects both just before the first fighter draw.
        if (first) start_extra(&models[1], models[1].first, models[1].end);
        early_pending = (queued ? 1 : 0) | (first ? 2 : 0);
        fighter_work.early = first || queued;
        PASS_END(start, early_us);
        return;
    }
    if (first && (tune.cpu3 & 6)) prepare_shared(&models[1]);
    else
#endif
    if (first) prepare_streams(&models[1]);
    if (queued) join_fighter();
    fighter_work.early = first || queued;
    PASS_END(start, early_us);
}

static FighterGeometry submit_stream(const Batch* b, FighterGeometry stream)
{
    if (!fighter_work.early) return stream;
    manual_times.early_lit += b->count;
    if (fighter_work.mapped) {
        manual_times.direct_lit += b->count;
        return stream;
    }
    // Unmapped fallback memory must be copied into the retired pool.
    unsigned bytes = b->count * (b->texture ? sizeof(vita2d_texture_vertex) : sizeof(vita2d_color_vertex));
    void* out = vita2d_pool_memalign(bytes, 16);
    CHECK(out);
    memcpy(out, stream.vertices, bytes);
    stream.vertices = out;
    if (stream.shade) {
        bytes = b->count * sizeof(*stream.shade);
        void* shade = vita2d_pool_memalign(bytes, 16);
        CHECK(shade);
        memcpy(shade, stream.shade, bytes);
        stream.shade = shade;
    }
    return stream;
}

static void release_fighter_worker(void)
{
#ifdef VITA_STADIUM_FAST
    join_early();
    crew_release();
#endif
    if (fighter_work.thread) {
        fighter_work.model = NULL;
        CHECK(sceKernelSignalSema(fighter_work.start, 1) >= 0);
        int status;
        CHECK(sceKernelWaitThreadEnd(fighter_work.thread, &status, NULL) >= 0 && !status);
        CHECK(sceKernelDeleteThread(fighter_work.thread) >= 0);
        CHECK(sceKernelDeleteSema(fighter_work.start) >= 0);
        CHECK(sceKernelDeleteSema(fighter_work.done) >= 0);
    }
#ifdef VITA_STADIUM_FAST
    if (vertex_extra.thread) {
        vertex_extra.model = NULL;
        CHECK(sceKernelSignalSema(vertex_extra.start, 1) >= 0);
        int ended;
        CHECK(sceKernelWaitThreadEnd(vertex_extra.thread, &ended, NULL) >= 0 && !ended);
        CHECK(sceKernelDeleteThread(vertex_extra.thread) >= 0);
        CHECK(sceKernelDeleteSema(vertex_extra.start) >= 0);
        CHECK(sceKernelDeleteSema(vertex_extra.done) >= 0);
        memset(&vertex_extra, 0, sizeof(vertex_extra));
    }
#endif
    if (fighter_work.mapped) {
        CHECK(!sceGxmUnmapMemory(fighter_work.mapped));
        CHECK(!sceKernelFreeMemBlock(fighter_work.block));
    } else free(fighter_work.scratch);
    memset(&fighter_work, 0, sizeof(fighter_work));
}
#endif

#ifdef VITA_STADIUM_MOTION
static void motion_vertex(DisplayModel* m, unsigned index, const void* out)
{
    MtxPtr root = m->bones[0].world;
    float x = root[0][3], y = root[1][3], z = root[2][3];
    float w = projection[3]*x + projection[7]*y + projection[11]*z + projection[15];
    float clip_y = projection[1]*x + projection[5]*y + projection[9]*z + projection[13];
    float vertex_y;
    memcpy(&vertex_y, (const u8*)out + sizeof(float), sizeof(vertex_y));
    benchmark_motion_draw(index - m->first, vertex_y, y, w > 0 ? 272 * (1 - clip_y/w) : NAN);
}
#endif

#ifdef VITA_STADIUM_FAST
// Measuring only (aux bit 4): one line for each ground batch built in one frame.
static bool ground_dump;
static void dump_batch(const Batch* b, unsigned i, bool offscreen, bool surface, bool fogged, unsigned slots, int why)
{
    char line[224];
    snprintf(line, sizeof(line),
             "GB %u n=%u e=%u off=%d tex=%d vc=%d nrm=%d basis=%d pts=%d surf=%d fog=%d water=%d decal=%d "
             "emboss=%d refl=%d slots=%d bguv=%d mats=%u cache=%d live=%d mode=%x why=%d at=%u",
             i, b->count, b->element_count, offscreen, !!b->texture, b->vertex_color, !!b->normals,
             !!b->basis, b->points, surface, fogged, !!b->water, !!b->decal, !!b->emboss, !!b->reflection,
             !!b->texture_slots, !!b->background_uv, slots, b->geometry && b->geometry->vertices,
             b->texture && b->texture == live_target, b->blend_mode, why, present_serial);
    bench_note(line);
    if (b->material && b->material->texdesc && b->live_draw && b->live_draw->mobj) {
        HSD_TObjDesc* t = b->material->texdesc;
        HSD_PEDesc* pe = b->material->pedesc;
        snprintf(line, sizeof(line), "MAT %u fmt=%d flags=%x mode=%x pe=%d comp=%d,%d,%d,%d,%d next=%d tev=%d cut=%d",
                 i, t->imagedesc ? t->imagedesc->format : -1, t->blend_flags, b->material->rendermode, !!pe,
                 pe ? pe->alpha_comp0 : 0, pe ? pe->ref0 : 0, pe ? pe->alpha_op : 0,
                 pe ? pe->alpha_comp1 : 0, pe ? pe->ref1 : 0, !!t->next, !!t->tev, b->alpha_min);
        bench_note(line);
    }
}
#endif

#ifdef VITA_STADIUM_FAST
// The pose of each ground batch, packed. A stage draws one joint at a time,
// and scanning the batches themselves for that joint misses the cache.
static HSD_JObj* batch_pose[COUNT(batches)];
// Ground batches of one pass share bindings across draw_model calls (tune cached bit 128).
static struct IndexedRun ground_bound = {.pass = -1};
void demo_submit_run(const float* projection, const void* data, unsigned count,
                     vita2d_texture* image, GXColor color, bool modulate, bool copy,
                     struct IndexedRun* run);
#endif

#ifdef VITA_STADIUM_FAST
static void shader_lights(GXColor material, float ambient_rgba[4], float lights[16])
{
    Vec3 lit = ambient_color(material);
    ambient_rgba[0] = lit.x / 255;
    ambient_rgba[1] = lit.y / 255;
    ambient_rgba[2] = lit.z / 255;
    ambient_rgba[3] = 1;
    for (unsigned n = 0; n < light_count && n < 2; ++n) {
        const PointLight* l = &points[n];
        lights[4*n] = l->position.x;
        lights[4*n+1] = l->position.y;
        lights[4*n+2] = l->position.z;
        lights[4*n+3] = l->infinite ? 0 : 1;
        lights[8+4*n] = l->color.x / 255;
        lights[8+4*n+1] = l->color.y / 255;
        lights[8+4*n+2] = l->color.z / 255;
        lights[8+4*n+3] = l->infinite ? (l->distance > 0 ? 1 / l->distance : 0) : l->falloff;
    }
}

void demo_turns(const float (*bones)[3][4], unsigned bone_count, float (*turns)[3][4]);
void demo_skinned(const float* projection, const void* data, unsigned count, const u16* elements,
                  vita2d_texture* image, GXColor c, bool copy, const float (*bones)[3][4], unsigned bone_count,
                  const float* lights, const float* ambient_rgba, const float* base_rgba, const float* uvm,
                  int kind, u8 alpha_min, const float (*turns)[3][4]);
enum { SkinArenaBytes = 6 * 1024 * 1024 };
static struct SkinStream {
    const void* data;
    unsigned first, count;
    const void* normals;
    float uv[2][4];
    unsigned rebuilds;
} skin_cache[COUNT(batches)];
static SceUID skin_block = -1;
static u8* skin_arena;
static unsigned skin_used;

static const void* skin_stream(unsigned i, const Batch* b)
{
    struct SkinStream* c = &skin_cache[i];
    if (c->data && c->first == b->first && c->count == b->count && c->normals == b->normals) return c->data;
    if (!skin_arena) {
        if (skin_block == -2) return NULL;
        skin_block = sceKernelAllocMemBlock("Fighter skin", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, SkinArenaBytes, NULL);
        void* base = NULL;
        if (skin_block < 0 || sceKernelGetMemBlockBase(skin_block, &base) < 0 ||
            sceGxmMapMemory(base, SkinArenaBytes, SCE_GXM_MEMORY_ATTRIB_READ) < 0) {
            if (skin_block >= 0) sceKernelFreeMemBlock(skin_block);
            skin_block = -2;
            OSReport("Fighter skin memory unavailable; lighting on the CPU\n");
            return NULL;
        }
        skin_arena = base;
    }
    unsigned bytes = OSRoundUp32B(b->count * 40);
    if (bytes > SkinArenaBytes - skin_used) return NULL;
    float* out = (float*)(skin_arena + skin_used);
    skin_used += bytes;
    *c = (struct SkinStream){out, b->first, b->count, b->normals};
    for (unsigned j = 0; j < b->count; ++j, out += 10) {
        unsigned k = b->first + j;
        memcpy(out, positions[k], 12);
        memcpy(out + 3, b->normals[j], 12);
        memcpy(out + 6, coords[k], 8);
        out[8] = indices[k];
        memset(out + 9, 0xff, 4);
    }
    return c->data;
}

// Vortex layers use the normal field for a second UV pair and retain their
// envelope slots. Both animated texture matrices are shader uniforms.
static void fill_stage_stream(float* out, const Batch* b)
{
    for (unsigned j = 0; j < b->count; ++j, out += 10) {
        unsigned k = b->first + j;
        memcpy(out, positions[k], 12);
        if (b->decal) memcpy(out + 3, b->decal_uv[j], 8);
        else if (b->normals) memcpy(out + 3, b->normals[j], 12);
        else out[3] = out[4] = out[5] = 0;
        memcpy(out + 6, coords[k], 8);
        out[8] = b->decal ? indices[k] : 0;
        unsigned tone = b->vertex_color ? colors[k] : b->decal ? b->color : 0xffffffffu;
        memcpy(out + 9, &tone, 4);
    }
}

static const void* stage_stream(unsigned i, const Batch* b, const HSD_TObj* surface)
{
    (void)surface;  // the texture matrix is a uniform now
    struct SkinStream* c = &skin_cache[i];
    if (c->data && c->first == b->first && c->count == b->count && c->normals == b->normals) return c->data;
    if (!skin_arena) {
        if (skin_block == -2) return NULL;
        skin_block = sceKernelAllocMemBlock("Fighter skin", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, SkinArenaBytes, NULL);
        void* base = NULL;
        if (skin_block < 0 || sceKernelGetMemBlockBase(skin_block, &base) < 0 ||
            sceGxmMapMemory(base, SkinArenaBytes, SCE_GXM_MEMORY_ATTRIB_READ) < 0) {
            if (skin_block >= 0) sceKernelFreeMemBlock(skin_block);
            skin_block = -2;
            return NULL;
        }
        skin_arena = base;
    }
    unsigned bytes = OSRoundUp32B(b->count * 40);
    if (bytes > SkinArenaBytes - skin_used) return NULL;
    float* out = (float*)(skin_arena + skin_used);
    skin_used += bytes;
    *c = (struct SkinStream){out, b->first, b->count, b->normals};
    fill_stage_stream(out, b);
    return c->data;
}
#endif

#ifdef VITA_STADIUM_FAST
// Tune cached bit 65536: a stage batch that is not changing is cheaper for
// the GPU as a kept, already lit stream than through the skinning shader.
// True when the kept stream holds this state, or when the state has now
// repeated and the CPU path should fill the kept stream once.
static bool kept_settled(const Batch* b, const HSD_TObj* surface)
{
    struct Kept* kept = b->kept;
    if (!kept) return false;
    struct KeptKey key;
    memset(&key, 0, sizeof(key));
    memcpy(key.world, b->bone->world, sizeof(key.world));
    if (surface) memcpy(key.uv, surface->mtx, sizeof(key.uv));
    key.color = b->color;
    if (b->normals) {
        key.count = light_count;
        for (unsigned n = 0; n < light_count; ++n) {
            const PointLight* l = &points[n];
            const float values[9] = {l->position.x, l->position.y, l->position.z,
                                     l->color.x, l->color.y, l->color.z,
                                     l->falloff, l->distance, l->infinite};
            memcpy(key.lights[n], values, sizeof(values));
        }
        memcpy(&key.ambient, &ambient, sizeof(key.ambient));
        memcpy(&key.material, &b->material->mat->ambient, sizeof(key.material));
    }
    if (kept->ready && !memcmp(&kept->key, &key, sizeof(key))) return true;
    if (!memcmp(&kept->seen, &key, sizeof(key))) return kept->seen_frame != present_serial;
    // Still changing: remember this state and let the shader draw it.
    kept->seen = key;
    kept->seen_frame = present_serial;
    return false;
}
#endif

#ifdef VITA_STADIUM_FAST
static bool outside_view(const struct RigidBox* box, const float* p, Mtx world)
{
    // Maximize each homogeneous side plane over the local box. Keep near-plane
    // crossings and all uncertain transforms, including non-finite inputs.
    float w[4];
    for (unsigned col = 0; col < 4; ++col)
        w[col] = p[3]*world[0][col] + p[7]*world[1][col] + p[11]*world[2][col] + (col == 3 ? p[15] : 0);
    float near_w = w[3];
    for (unsigned j = 0; j < 3; ++j)
        near_w += w[j] * (w[j] < 0 ? box->hi[j] : box->lo[j]);
    if (!isfinite(near_w) || near_w <= 0.01f) return false;
    bool outside = false;
    for (unsigned row = 0; row < 2; ++row) {
        float upper = 0, lower = 0;
        for (unsigned col = 0; col < 4; ++col) {
            float x = p[row]*world[0][col] + p[4+row]*world[1][col] +
                      p[8+row]*world[2][col] + (col == 3 ? p[12+row] : 0);
            float a = 1.02f*w[col]+x, b = 1.02f*w[col]-x;
            upper += col == 3 ? a : a*(a < 0 ? box->lo[col] : box->hi[col]);
            lower += col == 3 ? b : b*(b < 0 ? box->lo[col] : box->hi[col]);
        }
        if (!isfinite(upper) || !isfinite(lower)) return false;
        outside |= upper < -0.01f || lower < -0.01f;
    }
    return outside;
}

// Bound each world coordinate in the same operation order as C_MTXMultVec,
// then maximize clip W. A box straddling the fog start stays on the CPU.
static bool before_fog(const struct RigidBox* box, const float* p, Mtx world)
{
    float depth[3];
    for (unsigned row = 0; row < 3; ++row) {
        const float* m = world[row];
        float w = p[4*row + 3];
        float v[3];
        for (unsigned j = 0; j < 3; ++j)
            v[j] = m[j] * ((m[j] < 0) != (w < 0) ? box->lo[j] : box->hi[j]);
        depth[row] = w * (m[3] + (v[2] + (v[0] + v[1])));
    }
    float far_w = depth[0] + depth[1] + depth[2] + p[15];
    return isfinite(far_w) && far_w < fog->start;
}

static bool cull_ground_batch(const Batch* b, const float* p)
{
    if (!(tune.aux & (256 | 1024)) || !b->box.valid ||
        (b->bone->pose->flags & JOBJ_BILLBOARD_FIELD)) return false;
    ++stage_stats.draws;
    if (!outside_view(&b->box, p, b->bone->world)) return false;
    ++stage_stats.outside;
    if (!(tune.aux & 1024)) return false;
    ++stage_stats.culled;
    return true;
}
#endif

static void draw_model(DisplayModel* m, bool offscreen, float* minimum)
{
    // Only consecutive indexed batches in this model share program bindings.
    struct IndexedRun bound = {.pass = -1};
    struct IndexedRun* run = &bound;
    bool shared_run = false;
#ifdef VITA_STADIUM_FAST
    shared_run = m->ground && (tune.cached & 128);
    if (shared_run) run = &ground_bound;
#endif
    Fighter* fp = m->fighter;
#ifdef VITA_STADIUM_MOTION
    bool trace_vertex = !writing && m->count && fp && !fp->player_idx && fp->kind == Ft_Kind_Mario;
#endif
    const u8* displacement = NULL;
#ifdef STOCK_CALLBACKS
    if (fp && m->live && fp->x2226_b5 && menu_active != ResultsPanel) {
        if (!cloak_ready) return;
        displacement = cloak_map(fp);
    }
    extern Fighter* shield_hide;
    ColorOverlay* fighter_overlay = m->live && shield_hide != fp ? ftCo_800C0658(fp) : NULL;
#endif
#ifdef VITA_STADIUM_FAST
    if (m->ground) ++manual_times.g_calls;
#endif
#ifdef VITA_STADIUM_FAST
    unsigned joint_end = m->first;
#endif
    for (unsigned i = m->first; i < m->end; ++i) {
#ifdef VITA_STADIUM_FAST
        // A joint callback can revisit a large mesh once per bone. Skip whole
        // runs, retaining disjoint runs after the Stadium material sort.
        if (m->ground && ground_joint && i == joint_end) {
            while (i < m->end && batch_pose[i] != ground_joint) i = next_ground_bone[i];
            if (i == m->end) break;
            joint_end = next_ground_bone[i];
        }
        uint64_t seg = m->ground || fp ? batch_clock() : 0;
#endif
        Batch* b = &batches[i];
        if (!b->count) continue;
        if ((!b->elements && !shared_run) || displacement || (b->blend_mode & RENDER_NO_ZUPDATE) || b->monitor)
            run->pass = -1;
#ifndef VITA_STADIUM_FAST
        if (m->ground && ground_joint && b->bone->pose != ground_joint) continue;
#endif
        if (m->ground && b->tower_halo != drawing_rings) continue;
#ifdef STOCK_CALLBACKS
        // GrTMr group 2 shares its opaque trusses with one translucent water plane.
        if (m->ground && stage_info.grkind == Gr_Kind_TMario && ground_owner->map_id == 2 &&
            ((b->blend_mode == RENDER_BLENDING) != drawing_target_water)) continue;
#endif
        bool custom = m->ground && stock_ground_overlay(b->live_draw->mobj);
        ColorOverlay* overlay = custom ? &ground_owner->color_overlay : fighter_overlay;
        if (b->live_draw && ((b->live_draw->flags & DOBJ_HIDDEN) ||
                             (b->bone->pose->flags & JOBJ_HIDDEN))) continue;
#ifdef VITA_STADIUM_FAST
        // Big Blue uses the same projection for the display and cloak capture.
        // Reject offscreen cars before rebuilding their texture matrices.
        bool blue = m->ground && stage_info.grkind == Gr_Kind_BigBlue;
        if (blue && !minimum && cull_ground_batch(b, projection)) continue;
#endif
        bool monitor = b->monitor;
        HSD_TObj* surface = NULL;
        if (m->ground && b->live_draw) {
            HSD_Material* mat = b->live_draw->mobj->mat;
            float opacity = mat->alpha;
            bool castle_bg = stage_info.grkind == Gr_Kind_Castle && ground_owner->map_id == 4;
            bool trophy_bg = trophy_tussle() && ground_owner->map_id == 2;
            // Static Zebes textures already have baked UVs for the fog pass.
            bool zebes = stage_info.grkind == Gr_Kind_Zebes &&
                         (b->decal || (b->bone->pose->flags & JOBJ_BILLBOARD_FIELD));
            if (trophy_bg || castle_bg || zebes || stage_info.grkind == Gr_Kind_Kongo || stage_info.grkind == Gr_Kind_Onett ||
                stage_info.grkind == Gr_Kind_Izumi || stage_info.grkind == Gr_Kind_Inishie2 ||
                stage_info.grkind == Gr_Kind_Greens || stage_info.grkind == Gr_Kind_Garden ||
                stage_info.grkind == Gr_Kind_GreatBay || stage_info.grkind == Gr_Kind_Last ||
                stage_info.grkind == Gr_Kind_RCruise || stage_info.grkind == Gr_Kind_BigBlue ||
                stage_info.grkind == Gr_Kind_TMario || stage_info.grkind == Gr_Kind_FigureGet) {
                HSD_TObj* t = b->live_draw->mobj->tobj;
                // The lake, falls, sea and acid use two independent texture matrices.
                if ((castle_bg || zebes || stage_info.grkind == Gr_Kind_GreatBay ||
                     stage_info.grkind == Gr_Kind_Kongo) && b->decal)
                    b->background_uv = t;
                // The rainbow blends texture alpha into a transparent material.
                if (t && tobj_alphamap(t) == TEX_ALPHAMAP_BLEND &&
                    (castle_bg || (stage_info.grkind == Gr_Kind_Kongo && !opacity &&
                                   t->imagedesc->format == GX_TF_RGBA8)))
                    opacity = t->blending;
                if (t && b->texture && !b->basis && !b->water && !b->background_uv) {
                    surface = t;
#ifdef VITA_STADIUM_FAST
                    // The matrix only depends on these fields. Most never change.
                    float in[9] = {t->scale.x, t->scale.y, t->scale.z, t->rotate.x, t->rotate.y, t->rotate.z,
                                   t->translate.x, t->translate.y, t->translate.z};
                    int wrap[3] = {t->repeat_s, t->repeat_t, t->wrap_t};
                    // Generated cars share a batch but have distinct texture objects.
                    bool standard = blue && HSD_TOBJ_METHOD(t) == &hsdTObj;
                    if ((tune.cached & 32) && (b->surface_owner == t || (standard && b->standard_surface)) &&
                        !memcmp(in, b->surface_in, sizeof(in)) && !memcmp(wrap, b->surface_wrap, sizeof(wrap))) {
                        memcpy(t->mtx, b->surface_mtx, sizeof(Mtx));
                    } else {
                        HSD_TOBJ_METHOD(t)->make_mtx(t);
                        b->surface_owner = t;
                        b->standard_surface = standard;
                        memcpy(b->surface_in, in, sizeof(in));
                        memcpy(b->surface_wrap, wrap, sizeof(wrap));
                        memcpy(b->surface_mtx, t->mtx, sizeof(Mtx));
                    }
#else
                    HSD_TOBJ_METHOD(t)->make_mtx(t);
#endif
                }
                if (stage_info.grkind == Gr_Kind_Izumi) {
                    if (b->vertex_color || (t && tobj_alphamap(t) == TEX_ALPHAMAP_REPLACE))
                        opacity = 1;
                    else if (t && tobj_alphamap(t) == TEX_ALPHAMAP_BLEND && !opacity)
                        opacity = t->blending;
                }
            }
            if (opacity <= 0 && !b->alpha_mask) continue;
            if (!b->vertex_color && !b->alpha_mask) {
                unsigned alpha = 255 * fminf(1, opacity);
                if (monitor) {
                    // grStadium_801D21E4 switches back to the quad's uniform
                    // vertex color for text without restoring material RGB.
                    if (b->live_draw->mobj->rendermode & RENDER_VERTEX) {
                        b->color = colors[b->first];
                    } else {
                        GXColor c = mat->diffuse;
                        b->color = RGBA8(c.r, c.g, c.b, alpha);
                    }
                } else if (stage_info.grkind == Gr_Kind_PStadium && b->live_draw->mobj->aobj &&
                           !b->texture) {
                    // Stadium's under-stage lights animate diffuse RGB, not just opacity.
                    GXColor c = mat->diffuse;
                    b->color = RGBA8(c.r, c.g, c.b, alpha);
                } else {
                    b->color = (b->color & 0xffffff) | (alpha << 24);
                }
            }
        } else refresh_model_color(b);
        const HSD_TObjTev* tev = surface ? surface->tev : NULL;
        const bool ramp = tev && (tev->active & TOBJ_TEVREG_ACTIVE_COLOR_TEV) &&
                          surface->imagedesc->format == GX_TF_I8 &&
                          tev->color_a == TOBJ_TEV_CC_TEX0_RGB && tev->color_b == TOBJ_TEV_CC_KONST_RGB &&
                          tev->color_c == GX_CC_TEXC && tev->color_d == GX_CC_ZERO;
        if (!fp && b->bone->pose && (b->bone->pose->flags & JOBJ_HIDDEN)) continue;
        if (animated_count && m == models && !m->item && i >= background_end && stage_info.grkind == Gr_Kind_Castle) {
            unsigned n = 0;
            while (n < animated_count && b->bone >= &m->bones[animated[n].end]) ++n;
            CHECK(n < animated_count);
            int id = animated[n].id;
            if ((id == 5 || id == 7 || id == 17) && castle_ground[n].u.castle10.xC8) continue;
        }
        if (monitor && (!previous_ready || !stadium_feed)) continue;
        if (reflection_start && stage_info.grkind == Gr_Kind_Izumi && !fp && !m->item) {
            if (!offscreen && i >= reflection_start) continue;
            if (offscreen && ((i >= background_end && i < reflection_start) ||
                              b->texture == live_target)) continue;
        }
        const float* p = offscreen && stage_info.grkind == Gr_Kind_Izumi ? reflected : projection;
#ifdef VITA_STADIUM_FAST
        if (m->ground && !blue && !minimum && cull_ground_batch(b, p)) continue;
#endif
        FighterGeometry* cached = fp && m->live && !displacement && !b->basis && (preparing_zoom || reuse_zoom) ?
                                  &zoom_geometry[i] : NULL;
        vita2d_color_vertex* mist = NULL;
        bool visible_fog = false;
        void* out;
        vita2d_texture_vertex *detail, *shifted, *reflection;
        vita2d_color_vertex* shade;
        // Fog belongs inside the alpha test, not on the whole foliage quad.
        bool fog_cutout = b->alpha_min && stage_info.grkind == Gr_Kind_Garden &&
                          b->blend_mode == RENDER_XLU && fog && fog->end > fog->start;
        bool needs_fog = fog_cutout || (fog && fog->end > fog->start && !fp && !m->item &&
                         (b->color >> 24) == 255 && !(b->blend_mode & RENDER_XLU));
        struct CachedGeometry* g = b->geometry;
        bool fill = false;
        // The projection and textured tint are uniforms, not part of the vertex stream.
        // All cameras share a retirement epoch. Never overwrite a stream
        // used by an earlier instance or camera in this presentation.
        bool fixed_uv = !surface;
#ifdef VITA_STADIUM_FAST
        // A texture matrix only changes the stream when it moves. The mirror
        // surface and camera-facing quads depend on the view instead.
        if (surface && (tune.cached & 32) && b->texture != live_target &&
            !(b->bone->pose->flags & JOBJ_BILLBOARD_FIELD)) fixed_uv = true;
#endif
        if (g && g->vertices && !needs_fog && !minimum && fixed_uv) {
            if (!g->ready) fill = true;
            else if ((b->texture || b->vertex_color || b->color == g->color) &&
                     (!surface || !memcmp(g->uv, surface->mtx, sizeof(g->uv))) &&
                     !memcmp(g->world, b->bone->world, sizeof(Mtx))) {
                out = g->vertices;
                g->submitted = ground_frame;
                shade = g->shade;
                detail = shifted = reflection = NULL;
#ifdef MANUAL_VS_HARDWARE
                manual_times.ground_saved += b->count;
#endif
                goto submit_batch;
#ifndef VITA_STADIUM_MOTION
            } else if (previous_target && !b->texture_slots && g->submitted != ground_frame) {
                fill = true;
#ifdef MANUAL_VS_HARDWARE
                manual_times.ground_refresh += b->count;
#endif
#endif
            }
        }
        if (cached && reuse_zoom && cached->vertices && !minimum) {
#ifdef MANUAL_VS_HARDWARE
            manual_times.reused += b->count;
#endif
            out = cached->vertices;
            detail = cached->detail;
            shifted = cached->shifted;
            reflection = cached->reflection;
            shade = cached->shade;
            goto submit_batch;
        }
#ifdef MANUAL_VS_HARDWARE
        if (displacement && fighter_work.early && m == fighter_work.cloaked &&
            !writing && p == projection && displacement == fighter_work.displacement &&
            fighter_work.streams[i].vertices &&
            !memcmp(projection, fighter_work.projection, sizeof(projection)) &&
            !memcmp(camera_view, fighter_work.view, sizeof(camera_view))) {
            manual_times.early_refract += b->count;
            if (b->palette && b->palette->count)
                manual_times.bone_saved += b->palette->end[b->palette->count - 1];
            out = fighter_work.streams[i].vertices;
            goto submit_cloak;
        }
        if (fighter_work.ready && !displacement && m != fighter_work.cloaked &&
            (m == fighter_work.model || (fighter_work.early && m == &models[1])
#ifdef VITA_STADIUM_FAST
             || (fighter_work.early && early_all)
#endif
            ) &&
            fighter_work.streams[i].vertices && (!fighter_work.early ||
            (fighter_work.color[i] == b->color &&
             !memcmp(&fighter_work.material[i], &b->material->mat->ambient, sizeof(GXColor))))) {
            FighterGeometry stream = submit_stream(b, fighter_work.streams[i]);
            out = stream.vertices;
            shade = stream.shade;
            detail = shifted = reflection = NULL;
            if (cached && preparing_zoom) *cached = stream;
            manual_times.elements += b->element_count;
            manual_times.unique += b->count;
            manual_times.lit += b->count;
            manual_times.fighter_lit += b->count;
            if (m == fighter_work.model) manual_times.worker_lit += b->count;
            if (b->palette && b->palette->count)
                manual_times.bone_saved += b->palette->end[b->palette->count - 1];
            goto submit_batch;
        }
#endif
#ifdef VITA_STADIUM_FAST
        if (needs_fog && m->ground && (tune.aux & (256 | 512))) {
            ++stage_stats.fogged;
            if (!b->normals && (!b->elements || (b->kept && b->kept->elements)) &&
                b->opaque_texture && b->texture && b->texture != live_target && !b->texture_slots &&
                !surface && !b->basis && !b->background_uv && !b->reflection && !b->water && !b->decal &&
                !b->emboss && !monitor && !b->points && !custom && !overlay && !minimum &&
                !b->envelopes && !b->skin_joint && !(b->blend_mode & RENDER_NO_ZUPDATE) &&
                !(b->bone->pose->flags & JOBJ_BILLBOARD_FIELD)) {
                const void* stream = (tune.aux & 512) ? stage_stream(i, b, NULL) : NULL;
                if (stream) {
                    GXColor tint;
                    memcpy(&tint, &b->color, sizeof(tint));
                    demo_fog(p, stream, b->elements ? b->element_count : b->count,
                             b->elements ? b->kept->elements : NULL, b->texture, tint, &b->bone->world[0][0],
                             fog->color, fog->start, fog->end);
                    ++stage_stats.eligible;
                    run->pass = -1;
                    continue;
                }
            }
        }
        // Rigid stage batches through the same shader (tune cached bit 2048).
        // Bit 262144 adds the two kinds whose stream changes every frame on the
        // CPU path: two-color intensity ramps and camera-facing quads.
        const bool facing = surface && !offscreen && (b->bone->pose->flags & JOBJ_BILLBOARD_FIELD);
        // Keep fog after lighting and texture blending, using the same indexed positions.
        bool fog_layer = needs_fog && !fog_cutout && (tune.aux & 8192) && !custom && !overlay &&
                         !b->shaded_cutout && !ramp && !facing && !b->points &&
                         (!b->normals || (light_count <= 2 && !b->vertex_color));
        bool clear_batch = needs_fog && !fog_layer && !fog_cutout && m->ground && b->box.valid &&
                           b->elements && b->count >= 128 && !b->normals && !b->alpha_min &&
                           !custom && !overlay && !(b->bone->pose->flags & JOBJ_BILLBOARD_FIELD) &&
#ifdef VITA_STADIUM_480_CHECK
                           !(tune.aux & 67108864) &&
#endif
                           before_fog(&b->box, p, b->bone->world);
        if ((tune.cached & 2048) && m->ground && (!b->normals || light_count <= 2) &&
            !previous_target && !minimum && (!needs_fog || fog_layer || clear_batch) && !monitor &&
            (!b->alpha_min || (!ramp && !overlay && !b->points && (!b->normals || (light_count <= 2 && !b->vertex_color)))) &&
            !b->envelopes && !b->skin_joint && !b->basis && !b->background_uv && !b->water && !b->decal && !b->emboss &&
            !b->reflection && !b->texture_slots && !b->highlight &&
            (!b->shaded_cutout || ((tune.cached & 4096) && (b->normals || b->vertex_color) && b->texture && !b->elements &&
                                   !(surface && b->live_draw->mobj->pe &&
                                     b->live_draw->mobj->pe->dst_factor == GX_BL_ONE))) &&
            !(b->texture && b->texture == live_target) &&
            !(surface && !(tune.cached & 262144) &&
              ((b->bone->pose->flags & JOBJ_BILLBOARD_FIELD) || ramp)) &&
            !(ramp && (!b->texture || b->normals || b->vertex_color || b->elements || b->points ||
                       b->shaded_cutout)) &&
            !b->points && !b->blend_diffuse && !b->intensity_ramp &&
            !(!needs_fog && !b->alpha_min && (tune.cached & 65536) && !b->shaded_cutout && !facing && kept_settled(b, surface))) {
            const void* stream = stage_stream(i, b, surface);
            if (stream) {
                Mtx bones[1];
                if (facing) {
                    HSD_JObjMakePositionMtx(b->bone->pose, camera_view, bones[0]);
                    p = view_projection;
                } else C_MTXCopy(b->bone->world, bones[0]);
                float ambient_rgba[4] = {1, 1, 1, 1};
                float lights[16] = {0};
                if (b->normals) shader_lights(b->material->mat->ambient, ambient_rgba, lights);
                GXColor own, tint;
                memcpy(&own, &b->color, sizeof(own));
                tint = own;
#ifdef STOCK_CALLBACKS
                if (custom && ground_owner->x10_flags.b6)
                    tint.a = (u8)(tint.a * fminf(255, fmaxf(0, ground_owner->xC0)) / 255);
#endif
                float base_rgba[4] = {1, 1, 1, 1};
                if (b->alpha_min) {
                    base_rgba[0] = tint.r / 255.f;
                    base_rgba[1] = tint.g / 255.f;
                    base_rgba[2] = tint.b / 255.f;
                    base_rgba[3] = tint.a / 255.f;
                } else if (!b->texture && !b->vertex_color) {
                    base_rgba[0] = own.r / 255.f;
                    base_rgba[1] = own.g / 255.f;
                    base_rgba[2] = own.b / 255.f;
                    base_rgba[3] = own.a / 255.f;
                }
                u16* elements = NULL;
                if (b->kept && b->kept->elements) {
                    elements = b->kept->elements;
                } else if (b->elements) {
                    unsigned bytes = b->element_count * sizeof(*elements);
                    elements = vita2d_pool_memalign(bytes, 16);
                    CHECK(elements);
                    memcpy(elements, b->elements, bytes);
                }
                SceGxmContext* gxm = vita2d_get_context();
                if (b->blend_mode & RENDER_NO_ZUPDATE) {
                    sceGxmSetFrontDepthWriteEnable(gxm, SCE_GXM_DEPTH_WRITE_DISABLED);
                    sceGxmSetBackDepthWriteEnable(gxm, SCE_GXM_DEPTH_WRITE_DISABLED);
                }
                extern void demo_skinned_ramp(const float*, const void*, unsigned, HSD_TObj*, u8,
                                              const float (*)[3][4], const float*);
                if (ramp) demo_skinned_ramp(p, stream, b->count, surface, tint.a, (const float (*)[3][4])bones,
                                            &surface->mtx[0][0]);
                else
                demo_skinned(p, stream, b->elements ? b->element_count : b->count, elements, b->texture, tint,
                             b->opaque_texture, (const float (*)[3][4])bones, 1, lights, ambient_rgba, base_rgba,
                             surface ? &surface->mtx[0][0] : NULL,
                             b->shaded_cutout ? 3 :
                             b->texture && !b->normals && !b->vertex_color ? 1 : 0, b->alpha_min, NULL);
                if (fog_layer) {
                    demo_fog(p, stream, elements ? b->element_count : b->count, elements, NULL, tint,
                             &bones[0][0][0], fog->color, fog->start, fog->end);
                    ++stage_stats.eligible;
                }
                if (clear_batch) stage_stats.clear_vertices += b->count;
                if (b->blend_mode & RENDER_NO_ZUPDATE) {
                    sceGxmSetFrontDepthWriteEnable(gxm, SCE_GXM_DEPTH_WRITE_ENABLED);
                    sceGxmSetBackDepthWriteEnable(gxm, SCE_GXM_DEPTH_WRITE_ENABLED);
                }
                run->pass = -1;
#ifdef MANUAL_VS_HARDWARE
                manual_times.ground_saved += b->count;
#endif
                continue;
            }
        }
        if (fp) {
            uint64_t reached = batch_clock();
            manual_times.f_pre += (unsigned)(reached - seg);
            seg = reached;
        }
        if ((tune.cached & 512) && fp && light_count <= 2 && !(writing && menu_active == ClassicPanel) &&
#ifdef VITA_REGULAR_ENDING
            !ending_spot &&
#endif
            m->live && !displacement && !minimum && b->elements && b->normals &&
            !b->basis && !b->texture_slots && !b->background_uv && !monitor && !b->decal && !b->water &&
            !b->emboss && !b->reflection && !surface && (!b->texture || b->texture != live_target) &&
            ((!b->envelopes && !b->skin_joint) || m->fighter)) {
            const void* skin = skin_stream(i, b);
            if (skin) {
                Mtx local[10];
                Mtx *bones = local, *turns = NULL;
                struct MirrorPose* pose = &mirror_pose[i];
                unsigned bone_count;
                bool mirror = stage_info.grkind == Gr_Kind_Izumi && b->envelopes;
                if (mirror && reuse_zoom && !writing && mirror_bytes && pose->count) {
                    bones = mirror_bones + pose->first;
                    turns = mirror_turns + pose->first;
                    bone_count = pose->count;
                } else {
                    if (mirror && preparing_zoom && writing == live_target &&
                        mirror_used + COUNT(local) <= COUNT(mirror_bones)) {
                        bones = mirror_bones + mirror_used;
                        turns = mirror_turns + mirror_used;
                    }
                    memset(bones, 0, sizeof(local));
                    bone_count = palette(m, b, bones);
                    if (turns) {
                        demo_turns(bones, bone_count, turns);
                        *pose = (struct MirrorPose){mirror_used, bone_count};
                        mirror_used += bone_count;
                    }
                }
                float ambient_rgba[4];
                float lights[16] = {0};
                shader_lights(b->material->mat->ambient, ambient_rgba, lights);
                GXColor tint;
                memcpy(&tint, &b->color, sizeof(tint));
                float base_rgba[4] = {1, 1, 1, 1};
                if (!b->texture) {
                    base_rgba[0] = tint.r / 255.f;
                    base_rgba[1] = tint.g / 255.f;
                    base_rgba[2] = tint.b / 255.f;
                    base_rgba[3] = tint.a / 255.f;
                }
                u16* elements;
                if (b->geometry) elements = b->geometry->elements;
                else {
                    unsigned bytes = b->element_count * sizeof(*elements);
                    elements = vita2d_pool_memalign(bytes, 16);
                    CHECK(elements);
                    memcpy(elements, b->elements, bytes);
                }
                if (b->blend_mode & RENDER_NO_ZUPDATE) {
                    sceGxmSetFrontDepthWriteEnable(vita2d_get_context(), SCE_GXM_DEPTH_WRITE_DISABLED);
                    sceGxmSetBackDepthWriteEnable(vita2d_get_context(), SCE_GXM_DEPTH_WRITE_DISABLED);
                }
                uint64_t skin_start = batch_clock();
                manual_times.f_mid += (unsigned)(skin_start - seg);
                        if (b->cull_back) sceGxmSetCullMode(vita2d_get_context(), SCE_GXM_CULL_CCW);
                demo_skinned(p, skin, b->element_count, elements, b->texture, tint, b->opaque_texture,
                             (const float (*)[3][4])bones, bone_count, lights, ambient_rgba, base_rgba, NULL,
                             b->blend_mode == RENDER_BLENDING ? 2 : 0, 0, turns);
                if (overlay && overlay->x7C_color_enable && overlay->x2C_hex.a && !fp->sub_color) {
                    // The flash layer: the same skinned mesh in one flat, blended color.
                    GXColor flash = overlay->x2C_hex;
                    static const float dark[16];
                    static const float full[4] = {1, 1, 1, 1};
                    float flash_rgba[4] = {flash.r / 255.f, flash.g / 255.f, flash.b / 255.f, flash.a / 255.f};
                    demo_skinned(p, skin, b->element_count, elements, NULL, flash, false,
                                 (const float (*)[3][4])bones, bone_count, dark, full, flash_rgba, NULL, 0, 0, turns);
                }
                if (b->cull_back) sceGxmSetCullMode(vita2d_get_context(), SCE_GXM_CULL_NONE);
                manual_times.t_vert += (unsigned)(batch_clock() - skin_start);
                ++manual_times.t_pal;
                if (b->blend_mode & RENDER_NO_ZUPDATE) {
                    sceGxmSetFrontDepthWriteEnable(vita2d_get_context(), SCE_GXM_DEPTH_WRITE_ENABLED);
                    sceGxmSetBackDepthWriteEnable(vita2d_get_context(), SCE_GXM_DEPTH_WRITE_ENABLED);
                }
                run->pass = -1;
#ifdef MANUAL_VS_HARDWARE
                manual_times.elements += b->element_count;
                manual_times.unique += b->count;
                manual_times.direct_lit += b->count;
#endif
                continue;
            }
        }
#endif
        Mtx matrices[10] = {0};
        unsigned count = palette(m, b, matrices);
#if defined(VITA_STADIUM_FAST) && !defined(VITA_STADIUM_BENCHMARK)
        if (m->ground && trophy_tussle() && surface && b->decal) {
            extern void demo_vortex(const float*, const void*, unsigned, const float*, unsigned,
                                    vita2d_texture*, vita2d_texture*, HSD_TObj*, float);
            const void* stream = stage_stream(i, b, surface);
            if (!stream) {
                float* transient = vita2d_pool_memalign(b->count * 40, 16);
                CHECK(transient);
                fill_stage_stream(transient, b);
                stream = transient;
            }
            CHECK(count && count <= 10 && !b->elements && surface->next);
            demo_vortex(p, stream, b->count, &matrices[0][0][0], count, b->texture, b->decal,
                        surface, b->live_draw->mobj->mat->alpha);
            run->pass = -1;
            continue;
        }
#endif
        if (surface && !offscreen && (b->bone->pose->flags & JOBJ_BILLBOARD_FIELD)) {
            CHECK(count == 1);
            HSD_JObjMakePositionMtx(b->bone->pose, camera_view, matrices[0]);
            p = view_projection;
        }
        struct Kept* kept = NULL;
        bool keep = false;
        // Measuring only: -1 no kept stream, -2 not usable in this pass, else what changed
        // since the last draw (1 matrix, 2 texture matrix, 4 color, 8 lights).
        int kept_why __attribute__((unused)) = b->kept ? -2 : -1;
#ifdef VITA_STADIUM_FAST
        if (m->ground) {
            ++manual_times.g_batches;
            uint64_t reached = batch_clock();
            manual_times.g_a += (unsigned)(reached - seg);
            seg = reached;
        }
#endif
#ifdef VITA_STADIUM_FAST
        if (b->kept && count == 1 && !minimum && !needs_fog && !displacement && !monitor &&
            p != view_projection && !(b->emboss && surface) && !(b->texture && b->texture == live_target) &&
            !(b->points && (cloak_capture || cloak_ready))) {
            kept = b->kept;
            struct KeptKey key;
            memset(&key, 0, sizeof(key));
            memcpy(key.world, matrices[0], sizeof(key.world));
            if (surface) memcpy(key.uv, surface->mtx, sizeof(key.uv));
            if (b->emboss) {
                // The bump layer has baked UVs, but its offset follows the priority light.
                HSD_LObj* bump = diffuse_light();
                CHECK(bump);
                memcpy(key.uv[0], &bump->position->pos, sizeof(Vec3));
                key.uv[0][3] = bump->flags & LOBJ_TYPE_MASK;
                if (bump->interest) memcpy(key.uv[1], &bump->interest->pos, sizeof(Vec3));
            }
            key.color = b->color;
            if (b->normals) {
                key.count = light_count;
                for (unsigned n = 0; n < light_count; ++n) {
                    const PointLight* l = &points[n];
                    const float values[9] = {l->position.x, l->position.y, l->position.z,
                                             l->color.x, l->color.y, l->color.z,
                                             l->falloff, l->distance, l->infinite};
                    memcpy(key.lights[n], values, sizeof(values));
                }
                memcpy(&key.ambient, &ambient, sizeof(key.ambient));
                memcpy(&key.material, &b->material->mat->ambient, sizeof(key.material));
            }
            bool unchanged = kept->ready && !memcmp(&kept->key, &key, sizeof(key));
            if (unchanged && kept->lit && (tune.cached & 131072) &&
                !monitor && !(b->blend_mode & RENDER_NO_ZUPDATE) &&
                !ramp &&
                !(overlay && overlay->x7C_color_enable && overlay->x2C_hex.a)) {
                extern bool demo_prelit_ready(void);
                extern void demo_prelit_run(const float*, const void*, unsigned, vita2d_texture*, GXColor);
                if (demo_prelit_ready()) {
                    GXColor tint;
                    memcpy(&tint, &b->color, sizeof(tint));
#ifdef STOCK_CALLBACKS
                    if (custom && ground_owner->x10_flags.b6)
                        tint.a = (u8)(tint.a * fminf(255, fmaxf(0, ground_owner->xC0)) / 255);
#endif
                    demo_prelit_run(p, kept->lit, b->count, b->texture, tint);
                    run->pass = -1;
#ifdef MANUAL_VS_HARDWARE
                    manual_times.ground_saved += b->count;
#endif
                    continue;
                }
            }
            if (unchanged) {
                out = kept->vertices;
                shade = kept->shade;
                detail = kept->height;
                shifted = kept->shifted;
                reflection = NULL;
#ifdef MANUAL_VS_HARDWARE
                manual_times.ground_saved += b->count;
#endif
                goto submit_batch;
            }
            // Frames in flight may still read the kept stream. Refill it only
            // when an earlier frame already built this key in the frame pool.
            kept_why = (memcmp(kept->seen.world, key.world, sizeof(key.world)) ? 1 : 0) |
                       (memcmp(kept->seen.uv, key.uv, sizeof(key.uv)) ? 2 : 0) |
                       (kept->seen.color != key.color ? 4 : 0) |
                       (memcmp(kept->seen.lights, key.lights, sizeof(key.lights)) ||
                        kept->seen.count != key.count || kept->seen.ambient != key.ambient ||
                        kept->seen.material != key.material ? 8 : 0);
            keep = kept->seen_frame != present_serial && !memcmp(&kept->seen, &key, sizeof(key));
            kept->seen = key;
            kept->seen_frame = present_serial;
            if (keep) {
                kept->key = key;
                kept->ready = false;
            }
        }
#endif
        detail = NULL;
        Mtx normal_matrices[10];
        HSD_LObj* light = NULL;
        shifted = NULL;
        if (b->basis || b->normals)
            for (unsigned k = 0; k < count; ++k)
                CHECK(C_MTXInvXpose(matrices[k], normal_matrices[k]));
        if (displacement) {
            out = vita2d_pool_memalign(b->count * sizeof(vita2d_texture_vertex), 16);
            CHECK(out);
            refracted_vertices(b, p, matrices, normal_matrices, count, displacement, out);
#ifdef MANUAL_VS_HARDWARE
        submit_cloak:
#endif
#ifdef VITA_STADIUM_MOTION
            if (trace_vertex) {
                motion_vertex(m, i, out);
                trace_vertex = false;
            }
#endif
            submit_refracted(b, p, out);
#ifdef VITA_STADIUM_CLOAK
            if (!writing && m == &models[2]) benchmark_refracted += b->count;
#endif
            continue;
        }
        if (m->ground && b->points && b->normals && !b->vertex_color && !fog && !keep) {
#ifdef VITA_STADIUM_FAST
            if (ground_dump) dump_batch(b, i, offscreen, surface != NULL, needs_fog, count, kept_why);
#endif
#ifdef VITA_STADIUM_BENCHMARK
            PASS_START(star_start);
#endif
            draw_stars(b, p, matrices[0], normal_matrices[0]);
#ifdef VITA_STADIUM_BENCHMARK
            if (!writing && stage_info.grkind == Gr_Kind_Izumi) PASS_END(star_start, fountain_stars);
#endif
            run->pass = -1;
            continue;
        }
        out = keep ? kept->vertices : fill ? g->vertices : vita2d_pool_memalign(b->count * (b->texture ? sizeof(vita2d_texture_vertex) :
                                                     sizeof(vita2d_color_vertex)), 16);
        CHECK(out);
        if (b->emboss) {
            light = diffuse_light();
            CHECK(light);
            shifted = keep ? kept->shifted : vita2d_pool_memalign(b->count * sizeof(*shifted), 16);
            CHECK(shifted);
        }
        if (b->water || b->decal || b->emboss || b->reflection) {
            detail = keep ? kept->height : vita2d_pool_memalign(b->count * sizeof(*detail), 16);
            CHECK(detail);
        }
        reflection = detail;
        if (b->emboss && b->reflection) {
            reflection = vita2d_pool_memalign(b->count * sizeof(*reflection), 16);
            CHECK(reflection);
        }
        Vec3 half = {0};
        if (b->highlight) {
            HSD_LObj* l = diffuse_light();
            if (l && (l->flags & LOBJ_TYPE_MASK) == LOBJ_INFINITE) {
                Vec3 dir = toward_light(l, (Vec3){0});
                half = unit((Vec3){dir.x+camera_view[2][0], dir.y+camera_view[2][1],
                                   dir.z+camera_view[2][2]});
            }
        }
        shade = NULL;
        if ((b->vertex_color || b->normals) && b->texture) {
            shade = keep ? kept->shade : fill ? g->shade : vita2d_pool_memalign(b->count * sizeof(*shade), 16);
            CHECK(shade);
        }
        if (needs_fog) {
            mist = vita2d_pool_memalign(b->count * sizeof(*mist), 16);
            CHECK(mist);
        }
#ifdef VITA_STADIUM_FAST
        // Fighter meshes that stay on the CPU path are logged too (mats tells them apart from ground).
        if (ground_dump && (m->ground || fp)) dump_batch(b, i, offscreen, surface != NULL, needs_fog, fp ? 100 + count : count, kept_why);
        void* pool_out = out;
        vita2d_color_vertex *pool_shade = shade, *pool_mist = mist;
        vita2d_texture_vertex *pool_detail = detail, *pool_shifted = shifted, *pool_reflection = reflection;
        const unsigned stream_bytes = b->count * (b->texture ? sizeof(vita2d_texture_vertex) :
                                                               sizeof(vita2d_color_vertex));
        bool staged = false;
        if (m->ground) ++manual_times.g_miss;
        if ((m->ground || (fp && b->decal && b->elements)) &&
            !previous_target && !keep && !fill && (tune.cached & 32)) {
            unsigned need = stream_bytes + b->count *
                ((shade ? sizeof(*shade) : 0) + (mist ? sizeof(*mist) : 0) + (detail ? sizeof(*detail) : 0) +
                 (shifted ? sizeof(*shifted) : 0) + (reflection && reflection != detail ? sizeof(*reflection) : 0));
            if (need <= sizeof(ground_scratch)) {
                u8* at = ground_scratch;
                out = at;
                at += stream_bytes;
                if (shade) { shade = (vita2d_color_vertex*)at; at += b->count * sizeof(*shade); }
                if (mist) { mist = (vita2d_color_vertex*)at; at += b->count * sizeof(*mist); }
                if (detail) { detail = (vita2d_texture_vertex*)at; at += b->count * sizeof(*detail); }
                if (shifted) { shifted = (vita2d_texture_vertex*)at; at += b->count * sizeof(*shifted); }
                if (pool_reflection)
                    reflection = pool_reflection == pool_detail ? detail : (vita2d_texture_vertex*)at;
                staged = true;
            }
        }
#endif
        Vec3 ambient_rgb = b->normals ? ambient_color(b->material->mat->ambient) : (Vec3){0};
#ifdef MANUAL_VS_HARDWARE
        if (b->elements) {
            manual_times.elements += b->element_count;
            manual_times.unique += b->count;
            if (b->normals) manual_times.lit += b->count;
        }
#endif
        if (fp && m->live && b->elements && b->normals && !minimum && !detail &&
#ifdef VITA_REGULAR_ENDING
            !ending_spot &&
#endif
            !b->texture_slots && !b->background_uv && !monitor && !surface &&
            (!b->texture || b->texture != live_target)) {
            lit_fighter_vertices(b, matrices, normal_matrices, count, ambient_rgb, out, shade);
#ifdef MANUAL_VS_HARDWARE
            manual_times.fighter_lit += b->count;
#endif
#ifdef VITA_STADIUM_FAST
        } else if (m->ground && !previous_target && (tune.cached & 256) && b->normals && !b->points &&
                   !b->vertex_color && !b->basis && !b->texture_slots && !b->background_uv && !detail &&
                   !mist && !monitor && !minimum && (!b->texture || (shade && b->texture != live_target))) {
            lit_fighter_vertices(b, matrices, normal_matrices, count, ambient_rgb, out, shade);
            if (surface && b->texture) {
                // The loop wrote the model's coordinates. Apply the texture matrix.
                vita2d_texture_vertex* tex = out;
                const float (*uv)[2] = coords + b->first;
                const float a0 = surface->mtx[0][0], a1 = surface->mtx[0][1], a3 = surface->mtx[0][3];
                const float b0 = surface->mtx[1][0], b1 = surface->mtx[1][1], b3 = surface->mtx[1][3];
                for (unsigned j = 0; j < b->count; ++j) {
                    tex[j].u = a0 * uv[j][0] + a1 * uv[j][1] + a3;
                    tex[j].v = b0 * uv[j][0] + b1 * uv[j][1] + b3;
                }
            }
#endif
#ifndef VITA_STADIUM_CLOAK
        } else if (m->ground && b->elements && !b->normals && !b->points &&
                   !b->basis && !b->texture_slots && !b->background_uv && !detail &&
                   !monitor && !minimum && (!b->texture || b->texture != live_target) &&
                   ((previous_target && !surface) || stage_info.grkind == Gr_Kind_BigBlue
#ifdef VITA_STADIUM_FAST
                    || (count == 1 && b->box.valid && !b->reflection && !b->water && !b->decal && !b->emboss)
#endif
                   )) {
#ifdef VITA_STADIUM_PREP
            struct StageStream* s = &prep.stage[i];
            if (fill && s->first && !surface && !mist && !shade && count == 1 &&
                (b->texture || b->vertex_color || s->color == b->color) &&
                !memcmp(s->world, matrices[0], sizeof(Mtx))) {
                const void* src = b->texture ? (void*)(prep.stage_vertices + s->first - 1) :
                                               (void*)(prep.stage_colors + s->first - 1);
                memcpy(out, src,
                       b->count * (b->texture ? sizeof(vita2d_texture_vertex) : sizeof(vita2d_color_vertex)));
                manual_times.stage_used += b->count;
            } else
#endif
#ifdef VITA_STADIUM_FAST
            if (count == 1 && b->box.valid
#ifdef VITA_STADIUM_480_CHECK
                && !blue_replay
#endif
            ) {
                if (b->count >= 4) ++stage_stats.neon_batches;
                if (b->count >= GroundSplitMinimum) ++stage_stats.split_batches;
                visible_fog = parallel_ground_vertices(b, matrices, count, p, out, shade, mist,
                                          surface ? surface->mtx : NULL);
            } else
#endif
            {
                visible_fog = indexed_ground_vertices(b, matrices, count, p, out, shade, mist,
                                                       surface ? surface->mtx : NULL);
#if defined(VITA_STADIUM_FAST) && defined(VITA_STADIUM_480_CHECK)
                if (blue_replay)
                    blue_record(b, matrices, count, p, out, shade, mist, surface, visible_fog);
#endif
            }
#ifdef MANUAL_VS_HARDWARE
            manual_times.ground_dynamic += b->count;
#endif
#endif
        } else for (unsigned j = 0; j < b->count; ++j) {
            unsigned k = b->first + j, slot = b->points ? 0 : indices[k] / 3;
            unsigned back = repeat_distance[k];
            if (back) {
                unsigned src = j - back;
                if (b->texture) {
                    vita2d_texture_vertex* dst = out;
                    dst[j] = dst[src];
                } else {
                    vita2d_color_vertex* dst = out;
                    dst[j] = dst[src];
                }
                if (shade) shade[j] = shade[src];
                if (mist) mist[j] = mist[src];
                if (detail) detail[j] = detail[src];
                if (shifted) shifted[j] = shifted[src];
                if (reflection != detail) reflection[j] = reflection[src];
                continue;
            }
            CHECK((b->points || indices[k] % 3 == 0) && slot < count);
            unsigned normal_slot = b->texture_slots ? b->texture_slots[j] : slot;
            CHECK(normal_slot < count);
            MtxPtr normal_matrix = normal_matrices[normal_slot];
            Vec3 src = {positions[k][0], positions[k][1], positions[k][2]}, v;
            C_MTXMultVec(matrices[slot], &src, &v);
            if (minimum && v.y < *minimum) *minimum = v.y;
            unsigned color = b->vertex_color ? colors[k] : b->color;
            if (b->normals) {
                GXColor base = {255,255,255,255};
                if (!b->texture) memcpy(&base, &color, sizeof(base));
                color = illumination(ambient_rgb, v,
                                     direction(normal_matrix, b->normals[j]), base);
            }
            if (shade) shade[j] = (vita2d_color_vertex){v.x,v.y,v.z,color};
            if (mist) visible_fog |= fog_vertex(p, v, &mist[j]);
            if (b->texture || b->reflection) {
                float u = coords[k][0], t = coords[k][1];
                if (surface) {
                    float s = u;
                    u = surface->mtx[0][0]*s + surface->mtx[0][1]*t + surface->mtx[0][3];
                    t = surface->mtx[1][0]*s + surface->mtx[1][1]*t + surface->mtx[1][3];
                } else if (b->background_uv) {
                    Vec2 uv = background_coord(b->background_uv, coords[k], b->texture);
                    u = uv.x;
                    t = uv.y;
                }
                if (b->emboss) {
                    Vec3 l = toward_light(light, v);
                    Vec3 tangent = direction(normal_matrix, b->basis[j].tangent);
                    Vec3 binormal = direction(normal_matrix, b->basis[j].binormal);
                    float s = b->bump_uv[j][0], q = b->bump_uv[j][1];
                    detail[j] = (vita2d_texture_vertex){v.x,v.y,v.z,s,q};
                    // ItCo Box and GrIz TEX1 derivatives follow B along U, T along V.
                    shifted[j] = (vita2d_texture_vertex){v.x,v.y,v.z,
                        s + dot(l, binormal), q + dot(l, tangent)};
                }
                if (b->basis && (!b->emboss || b->reflection)) {
                    Vec3 n = direction(normal_matrix, b->basis[j].normal);
                    Vec3 right = {camera_view[0][0],camera_view[0][1],camera_view[0][2]};
                    Vec3 up = {camera_view[1][0],camera_view[1][1],camera_view[1][2]};
                    float s = (.5f + .5f*dot(n,right) - b->reflection_offset.x) * b->reflection_scale.x;
                    float q = (.5f - .5f*dot(n,up) - b->reflection_offset.y) * b->reflection_scale.y;
                    if (b->highlight) {
                        s = dot(half,half) ? (.5f + .5f*dot(n,half) - b->reflection_offset.x) *
                                              b->reflection_scale.x : 1;
                        q = dot(half,half) ? -b->reflection_offset.y*b->reflection_scale.y : 1;
                    }
                    if (b->reflection) reflection[j] = (vita2d_texture_vertex){v.x,v.y,v.z,s,q};
                    else { u = s; t = q; }
                } else if (b->decal) {
                    Vec2 uv = b->background_uv ? background_coord(b->background_uv->next, b->decal_uv[j], b->decal) :
                        (Vec2){b->decal_uv[j][0],b->decal_uv[j][1]};
                    detail[j] = (vita2d_texture_vertex){v.x,v.y,v.z,uv.x,uv.y};
                } else if (b->water) {
                    HSD_TObj* layers = b->water->layer;
                    detail[j] = (vita2d_texture_vertex){v.x,v.y,v.z,
                        (u-layers[1].translate.x)*layers[1].repeat_s/layers[1].scale.x,
                        (t-layers[1].translate.y)*layers[1].repeat_t/layers[1].scale.y};
                    u = (u-layers[0].translate.x)*layers[0].repeat_s/layers[0].scale.x;
                    t = (t-layers[0].translate.y)*layers[0].repeat_t/layers[0].scale.y;
                }
                // grStadium_801D2FD0 copies rows 36..441 of the pre-HUD 640x480 view.
                if (monitor && stadium_feed == previous_target) t = (36.0f + 406.0f * t) / 480.0f;
                if (b->texture && b->texture == live_target && stage_info.grkind == Gr_Kind_Izumi) {
                    const float* r = reflected;
                    float w = r[3]*v.x + r[7]*v.y + r[11]*v.z + r[15];
                    float scale = fabsf(w) >= 1e-6f ? .49f / w : 0;
                    u = .5f + scale * (r[0]*v.x + r[4]*v.y + r[8]*v.z + r[12]);
                    t = .5f - scale * (r[1]*v.x + r[5]*v.y + r[9]*v.z + r[13]);
                }
                if (b->texture) ((vita2d_texture_vertex*)out)[j] = (vita2d_texture_vertex){v.x,v.y,v.z,u,t};
            }
            if (!b->texture)
                ((vita2d_color_vertex*)out)[j] = (vita2d_color_vertex){v.x,v.y,v.z,color};
        }
#ifdef VITA_STADIUM_FAST
        if (staged) {
            memcpy(pool_out, out, stream_bytes);
            if (pool_shade) memcpy(pool_shade, shade, b->count * sizeof(*shade));
            if (pool_mist) memcpy(pool_mist, mist, b->count * sizeof(*mist));
            if (pool_detail) memcpy(pool_detail, detail, b->count * sizeof(*detail));
            if (pool_shifted) memcpy(pool_shifted, shifted, b->count * sizeof(*shifted));
            if (pool_reflection && pool_reflection != pool_detail)
                memcpy(pool_reflection, reflection, b->count * sizeof(*reflection));
            out = pool_out;
            shade = pool_shade;
            mist = pool_mist;
            detail = pool_detail;
            shifted = pool_shifted;
            reflection = pool_reflection;
        }
#endif
        if (keep && kept->lit) {
            const vita2d_texture_vertex* from = kept->vertices;
            float* to = kept->lit;
            for (unsigned j = 0; j < b->count; ++j, to += 7) {
                memcpy(to, &from[j], 20);
                memcpy(to + 5, &kept->shade[j].color, 4);
                to[6] = 0;
            }
        }
        if (keep) {
            kept->ready = true;
#ifdef MANUAL_VS_HARDWARE
            manual_times.ground_dynamic += b->count;
#endif
        }
        if (fill) {
            g->submitted = ground_frame;
            C_MTXCopy(b->bone->world, g->world);
            if (surface) memcpy(g->uv, surface->mtx, sizeof(g->uv));
            g->color = b->color;
            g->ready = true;
        }
        if (cached && preparing_zoom)
            *cached = (FighterGeometry){out, detail, shifted, reflection, shade};

    submit_batch:;
#ifdef VITA_STADIUM_FAST
        uint64_t submit_start = batch_clock();
        if (m->ground) manual_times.g_c += (unsigned)(submit_start - seg);
#endif
#ifdef VITA_STADIUM_MOTION
        if (trace_vertex) {
            motion_vertex(m, i, out);
            trace_vertex = false;
        }
#endif
        GXColor tint;
        memcpy(&tint, &b->color, sizeof(tint));
#ifdef STOCK_CALLBACKS
        if (custom && ground_owner->x10_flags.b6)
            tint.a = (u8)(tint.a * fminf(255, fmaxf(0, ground_owner->xC0)) / 255);
#endif
        if (b->background_uv && tobj_alphamap(b->background_uv) == TEX_ALPHAMAP_BLEND)
            tint.a = (u8)(255 * fminf(1, fmaxf(0, b->background_uv->blending)));
        if (b->background_uv && b->layer_op == TEX_COLORMAP_BLEND)
            b->reflection_mix = fminf(1, fmaxf(0, b->background_uv->next->blending));
        if (b->emboss) {
            tint.r /= 2;
            tint.g /= 2;
            tint.b /= 2;
        }
        if (b->blend_mode & RENDER_NO_ZUPDATE) {
            sceGxmSetFrontDepthWriteEnable(vita2d_get_context(), SCE_GXM_DEPTH_WRITE_DISABLED);
            sceGxmSetBackDepthWriteEnable(vita2d_get_context(), SCE_GXM_DEPTH_WRITE_DISABLED);
        }
        if (monitor) {
            sceGxmSetFrontDepthFunc(vita2d_get_context(), SCE_GXM_DEPTH_FUNC_ALWAYS);
            sceGxmSetBackDepthFunc(vita2d_get_context(), SCE_GXM_DEPTH_FUNC_ALWAYS);
        }
        if (b->cull_back) sceGxmSetCullMode(vita2d_get_context(), SCE_GXM_CULL_CCW);
        vita2d_texture* image = monitor ? stadium_feed : b->texture;
        CHECK(!writing || image != writing);
        CHECK(!offscreen || image != live_target);
        // grIzumi_801CCB90 specifies 18 sixths of a pixel.
        u16* elements = NULL;
        if (b->elements) {
            if (g || (b->kept && b->kept->elements)) {
                elements = g ? g->elements : b->kept->elements;
#ifdef MANUAL_VS_HARDWARE
                if (m->ground) manual_times.ground_indices += b->element_count;
                else manual_times.fighter_indices += b->element_count;
#endif
            } else {
                unsigned bytes = b->element_count * sizeof(*elements);
                elements = vita2d_pool_memalign(bytes, 16);
                CHECK(elements);
                memcpy(elements, b->elements, bytes);
            }
            demo_indexed(p, out, b->element_count, image, tint, false, b->opaque_texture, elements, run);
        }
        else if (b->blend_diffuse) {
            CHECK(surface && surface->blending >= 0 && surface->blending <= 1);
            demo_hud_blend(p, out, b->count, image, b->live_draw->mobj->mat->diffuse,
                           (u8)(255 * surface->blending + .5f));
            run->pass = -1;
        }
        else if (b->points) {
#ifdef VITA_STADIUM_BENCHMARK
            PASS_START(point_start);
#endif
#if defined(VITA_STADIUM_FAST) && defined(VITA_STADIUM_BENCHMARK)
            if (m->ground && !image && stage_info.grkind == Gr_Kind_Izumi &&
                b->kept && out == b->kept->vertices && !cloak_capture && !cloak_ready) {
                extern void demo_kept_stars(const float*, const vita2d_color_vertex*, unsigned, unsigned);
                demo_kept_stars(p, out, b->count, point_width);
                run->pass = -1;
            } else
#endif
                demo_points(p, out, b->count, m->ground ? point_width : 3);
#ifdef VITA_STADIUM_BENCHMARK
            if (!writing && m->ground && stage_info.grkind == Gr_Kind_Izumi)
                PASS_END(point_start, fountain_stars);
#endif
            run->pass = -1;
        }
#ifdef VITA_STADIUM_FAST
        else if (ramp && shade && b->shaded_cutout && stage_info.grkind == Gr_Kind_Last) {
            // The belt adds light. Multiplying the framebuffer by its vertex
            // colors in a second pass darkens the sky even at zero coverage.
            extern void demo_star_belt(const float*, const vita2d_texture_vertex*, unsigned,
                                       vita2d_texture*, const vita2d_color_vertex*, HSD_TObj*);
            demo_star_belt(p, out, b->count, image, shade, surface);
            shade = NULL;
            run->pass = -1;
        }
#endif
        else if (ramp)
            demo_intensity_ramp(p, out, b->count, surface, tint.a);
#ifdef VITA_STADIUM_FAST
        else if (b->alpha_min || b->intensity_ramp) {
            CHECK(!b->intensity_ramp || (surface && surface->tev));
            demo_stage_tinted(p, out, b->count, image, tint, shade, b->alpha_min,
                              b->intensity_ramp ? surface : NULL, fog_cutout ? mist : NULL);
            if (fog_cutout) visible_fog = false;
            shade = NULL;
            run->pass = -1;
        }
#endif
        else if (shade && b->shaded_cutout) {
            if (surface && b->live_draw->mobj->pe && b->live_draw->mobj->pe->dst_factor == GX_BL_ONE)
                demo_additive_jet(p, out, b->count, image, shade);
            else
                demo_cutout(p, out, b->count, image, shade);
            shade = NULL;
        }
#ifdef VITA_STADIUM_FAST
        else if (shared_run) demo_submit_run(p, out, b->count, image, tint, false, monitor || b->opaque_texture, run);
#endif
        else demo_submit(p, out, b->count, image, tint, false, monitor || b->opaque_texture);
#ifdef VITA_CLASSIC_FIRST_MATCH
        // Color passes reserve destination alpha for masks. Restore coverage
        // after each visible surface before the portrait becomes a sprite.
        if (writing && menu_active == ClassicPanel && fp) {
            extern void classic_coverage(const float*, const void*, unsigned, vita2d_texture*, GXColor, const u16*);
            classic_coverage(p, out, elements ? b->element_count : b->count, image, tint, elements);
            run->pass = -1;
        }
#endif
        if (b->emboss || b->reflection || b->water || b->decal || monitor) run->pass = -1;
        if (b->emboss) demo_emboss(p, detail, shifted, b->count, b->emboss, b->material->mat->diffuse);
        if (b->reflection && b->reflection_mix > 0)
            demo_layer(p, reflection, b->count, b->reflection, b->layer_op, (u8)(tint.a * b->reflection_mix));
        if (monitor) {
            sceGxmSetFrontDepthFunc(vita2d_get_context(), SCE_GXM_DEPTH_FUNC_LESS_EQUAL);
            sceGxmSetBackDepthFunc(vita2d_get_context(), SCE_GXM_DEPTH_FUNC_LESS_EQUAL);
        }
        if (b->water) demo_submit(p, detail, b->count, b->water->detail, (GXColor){255,255,255,255}, true, false);
#ifdef VITA_STADIUM_FAST
        if (shade && !m->live && !elements && shared_run) {
            demo_submit_run(p, shade, b->count, NULL, tint, true, false, run);
            shade = NULL;
        }
#endif
        if (shade && !m->live && !elements) demo_submit(p, shade, b->count, NULL, tint, true, false);
        if (b->decal && elements) {
            CHECK(b->layer_op == TEX_COLORMAP_ALPHA_MASK && b->reflection_mix == 1);
            AUDIO_PUMP();
            demo_indexed(p, detail, b->element_count, b->decal, (GXColor){255,255,255,tint.a},
                         false, false, elements, NULL);
        } else if (b->decal && b->layer_op)
            demo_layer(p, detail, b->count, b->decal, b->layer_op, (u8)(tint.a * b->reflection_mix));
        else if (b->decal) demo_submit(p, detail, b->count, b->decal, (GXColor){255,255,255,255}, false, false);
        // MObjMakeTExp lights the composed diffuse layers before fighter flashes.
        if (shade && elements) demo_indexed(p, shade, b->element_count, NULL, tint, true, false, elements, run);
        else if (shade && m->live) demo_submit(p, shade, b->count, NULL, tint, true, false);
#ifdef STOCK_CALLBACKS
        if (overlay && overlay->x7C_color_enable && overlay->x2C_hex.a && (!fp || !fp->sub_color)) {
            GXColor c = overlay->x2C_hex;
            vita2d_color_vertex* layer = vita2d_pool_memalign(b->count * sizeof(*layer), 16);
            CHECK(layer);
            for (unsigned j = 0; j < b->count; ++j) {
                if (image) {
                    vita2d_texture_vertex* v = &((vita2d_texture_vertex*)out)[j];
                    layer[j] = (vita2d_color_vertex){v->x, v->y, v->z, 0};
                } else layer[j] = ((vita2d_color_vertex*)out)[j];
                layer[j].color = RGBA8(c.r,c.g,c.b,c.a);
            }
            if (elements) demo_indexed(p, layer, b->element_count, NULL, c, false, false, elements, run);
            else demo_submit(p, layer, b->count, NULL, c, false, false);
        }
#endif
        if (visible_fog && elements)
            demo_indexed(p, mist, b->element_count, NULL, tint, false, false, elements, run);
        else if (visible_fog) demo_submit(p, mist, b->count, NULL, tint, false, false);
        if (b->cull_back) sceGxmSetCullMode(vita2d_get_context(), SCE_GXM_CULL_NONE);
        if (b->blend_mode & RENDER_NO_ZUPDATE) {
            sceGxmSetFrontDepthWriteEnable(vita2d_get_context(), SCE_GXM_DEPTH_WRITE_ENABLED);
            sceGxmSetBackDepthWriteEnable(vita2d_get_context(), SCE_GXM_DEPTH_WRITE_ENABLED);
            run->pass = -1;
        }
#ifdef VITA_STADIUM_FAST
        if (m->ground) manual_times.g_submit += (unsigned)(batch_clock() - submit_start);
        if (fp) manual_times.f_cpu += (unsigned)(batch_clock() - seg);
#endif
    }
}

typedef struct SparkImage {
    struct SparkImage* next;
    const u8* source;
    const u8* palette;
    const HSD_PSTexGroup* group;
    unsigned sampler;
    GXColor prim, env;
    vita2d_texture image;
} SparkImage;

static SparkImage* stadium_sparks;

// Only CPU pixels survive a frame. A bank load may reuse archive addresses.
static struct {
    const void *source, *palette;
    const HSD_PSTexGroup* group;
    const u32* pixels;
} spark_sources[64];
#ifdef VITA_REGULAR_ENDING
static u32 spark_pixels[131072] __attribute__((aligned(64)));
#else
static u32 spark_pixels[65536] __attribute__((aligned(64)));
#endif
static unsigned spark_count, spark_used;

#ifdef VITA_REGULAR_ENDING
void vita_reset_particle_images(void)
{
    spark_count = spark_used = 0;
}
#endif

static void spark_ramp(u32* dst, const u32* src, unsigned count, GXColor prim, GXColor env)
{
    uint8x8_t a = vreinterpret_u8_u32(vdup_n_u32(RGBA8(prim.r, prim.g, prim.b, prim.a)));
    uint8x8_t b = vreinterpret_u8_u32(vdup_n_u32(RGBA8(env.r, env.g, env.b, env.a)));
    for (; count >= 2; count -= 2, src += 2, dst += 2) {
        uint8x8_t t = vld1_u8((const u8*)src);
        uint16x8_t v = vmlal_u8(vmull_u8(t, a), vmvn_u8(t), b);
        // Exact rounded division by 255 for the full 0..65025 range.
        v = vaddq_u16(v, vdupq_n_u16(128));
        vst1_u8((u8*)dst, vshrn_n_u16(vsraq_n_u16(v, v, 8), 8));
    }
    if (count) for (unsigned i = 0; i < 4; ++i) {
        unsigned t = ((const u8*)src)[i];
        ((u8*)dst)[i] = (t*((u8*)&prim)[i] + (255-t)*((u8*)&env)[i] + 127)/255;
    }
}

// Only two-color ramps need baked pixels. Other particles share the decoded
// frame and supply their interpolated primary color as a draw uniform.
static vita2d_texture* spark_image(HSD_Particle* p, SparkImage** cache, GXColor* tint,
                                  GXColor* low, bool plain, bool packed)
{
    HSD_PSTexGroup* group = NULL;
    const u8 *source = NULL, *palette = NULL;
    unsigned w = 8, h = 1, entries = 0;
    unsigned sampler = p->kind & TexInterpNear;
    if (p->kind & DispTexture) {
        CHECK(p->bank < 65 && psTexGroupArray[p->bank] && p->texGroup < psFormGroupArray[p->bank]);
        group = psTexGroupArray[p->bank][p->texGroup];
        CHECK(group && p->poseNum < group->num);
        source = group->texTable[p->poseNum];
        w = group->width;
        h = group->height;
        if (group->fmt == 8 || group->fmt == 9) {
            unsigned count = group->palflag ? 1 : group->palnum ? group->palnum : group->num;
            unsigned index = p->palNum != 255 ? p->palNum : (p->kind & ComTLUT) ? 0 : p->poseNum;
            CHECK(index < count);
            palette = group->texTable[group->num + index];
            entries = group->fmt == 8 ? 16 : 256;
        }
    }
    GXColor prim = {255,255,255,255}, env = {0};
    if (!packed) {
        vita_particle_colors(p, tint, low);
        if (!(p->kind & PrimEnv) || !group) *low = (GXColor){0};
        else if (!plain) {
            prim = *tint;
            env = *low;
            *tint = (GXColor){255,255,255,255};
        }
    }
    for (SparkImage** link = cache; *link; link = &(*link)->next) {
        SparkImage* item = *link;
        if (group == item->group && source == item->source && palette == item->palette &&
            sampler == item->sampler && !memcmp(&item->prim, &prim, sizeof(prim)) &&
            !memcmp(&item->env, &env, sizeof(env))) {
            if (link != cache) {
                *link = item->next;
                item->next = *cache;
                *cache = item;
            }
            return &item->image;
        }
    }

    SparkImage* item = vita2d_pool_memalign(sizeof(*item), 16);
    u32* pixels = vita2d_pool_memalign(w*h*4, 16);
    CHECK(item && pixels);
    *item = (SparkImage){.next=*cache, .source=source, .palette=palette, .group=group,
                         .sampler=sampler, .prim=prim, .env=env};
    *cache = item;
    if (!group) memset(pixels, 255, w*h*4);
    else {
        const u32* raw = NULL;
        for (unsigned i = 0; i < spark_count; ++i) {
            if (spark_sources[i].source == source && spark_sources[i].palette == palette &&
                spark_sources[i].group == group) {
                raw = spark_sources[i].pixels;
                break;
            }
        }
        if (!raw) {
            u32* decoded = pixels;
            if (spark_count < COUNT(spark_sources) && w*h <= COUNT(spark_pixels) - spark_used) {
                decoded = spark_pixels + spark_used;
                spark_used += w*h;
                spark_sources[spark_count++] = (typeof(spark_sources[0])){source, palette, group, decoded};
            }
            CHECK(!melee_vita_decode_texture_raw(source,w,h,group->fmt,palette,
                                                (u8)group->tlutfmt,entries,decoded,w*h));
#ifdef VITA_STADIUM_PROFILE
            manual_times.decode_px += w*h;
#endif
            raw = decoded;
        }
#ifdef VITA_STADIUM_PROFILE
        if (p->kind & PrimEnv) manual_times.ramp_px += w*h;
        else if (raw != pixels) manual_times.copy_px += w*h;
#endif
        if ((p->kind & PrimEnv) && !plain) spark_ramp(pixels, raw, w*h, prim, env);
        else if (raw != pixels) memcpy(pixels, raw, w*h*sizeof(*pixels));
    }
    SceGxmTexture* tex = &item->image.gxm_tex;
    CHECK(!sceGxmTextureInitLinear(tex, pixels, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, w,h,1));
    CHECK(!sceGxmTextureSetUAddrMode(tex, SCE_GXM_TEXTURE_ADDR_CLAMP));
    CHECK(!sceGxmTextureSetVAddrMode(tex, SCE_GXM_TEXTURE_ADDR_CLAMP));
    SceGxmTextureFilter filter = sampler & TexInterpNear ? SCE_GXM_TEXTURE_FILTER_POINT : SCE_GXM_TEXTURE_FILTER_LINEAR;
    vita2d_texture_set_filters(&item->image, filter, filter);
    return &item->image;
}

static unsigned particle_vertices(HSD_Particle* p, vita2d_texture_vertex* v, HSD_psAppSRT** last_srt,
                                  Mtx world)
{
    if (!(p->size > 0)) return 0;
    HSD_psAppSRT* srt = p->appsrt;
    Vec3 pos = p->pos;
    float sx = p->size, sy = p->size;
    if (srt) {
        if (srt != *last_srt) {
            if (srt->status == PS_APPSTATUS_STILL)
                C_MTXCopy(srt->mmtx, world);
            else
                HSD_MtxSRT(world, &srt->scale, (Vec3*)&srt->rot, &srt->translate, NULL);
            *last_srt = srt;
        }
        C_MTXMultVec(world, &p->pos, &pos);
        sx *= fabsf(srt->scale.x);
        sy *= fabsf(srt->scale.y);
    }
    if (p->kind & DispPoint) {
        Vec3 view;
        C_MTXMultVec(camera_view, &pos, &view);
        if (view.z >= 0) return 0;
        float scale = sqrtf(projection[1] * projection[1] + projection[5] * projection[5] +
                            projection[9] * projection[9]);
        sx = sy = -view.z * fminf(sx, 42.5f) / (544 * scale);
    }
    Vec3 tail = pos;
    float angle = p->rotate;
    if (p->kind & (Trail | DirVec)) {
        Vec3 prev = {p->pos.x - p->vel.x, p->pos.y - p->vel.y, p->pos.z - p->vel.z};
        if (srt)
            C_MTXMultVec(world, &prev, &tail);
        else
            tail = prev;
        Vec3 a, b;
        C_MTXMultVec(camera_view, &pos, &a);
        C_MTXMultVec(camera_view, &tail, &b);
        angle = atan2f(b.x * a.z - a.x * b.z, a.y * b.z - b.y * a.z);
        if (p->kind & DirVec) angle += p->rotate;
        if (!(p->kind & Trail)) tail = pos;
    }
    float c = cosf(angle), s = sinf(angle);
    // Linear textures clamp on Vita. Split at each mirror seam so every
    // interpolated coordinate stays in range, including the T phase shift.
    unsigned cols = p->kind & MirrorS ? 2 : 1;
    unsigned rows = p->kind & MirrorT ? 2 : 1;
    unsigned count = 6 * cols * rows;
    static const unsigned corners[] = {0, 1, 2, 0, 2, 3};
    if (count == 6) {
        // Keep the original triangle order, but transform each corner just once.
        float left = !!(p->kind & TexFlipS), top = !!(p->kind & TexFlipT);
        Vec3 bottom = {pos.x + (tail.x - pos.x), pos.y + (tail.y - pos.y), pos.z + (tail.z - pos.z)};
        for (unsigned k = 0; k < 4; ++k) {
            bool lower = k == 0 || k == 3;
            float x = k >= 2 ? sx : -sx, y = lower ? -sy : sy;
            float dx = x * c - y * s, dy = x * s + y * c;
            Vec3 origin = lower ? bottom : pos;
            v[k == 3 ? 5 : k] =
                (vita2d_texture_vertex){origin.x + dx * camera_view[0][0] + dy * camera_view[1][0],
                                        origin.y + dx * camera_view[0][1] + dy * camera_view[1][1],
                                        origin.z + dx * camera_view[0][2] + dy * camera_view[1][2],
                                        k >= 2 ? 1 - left : left, lower ? 1 - top : top};
        }
        v[3] = v[0];
        v[4] = v[2];
    } else {
        vita2d_texture_vertex grid[3][3];
        for (unsigned row = 0; row <= rows; ++row) {
            float t = rows == 2 ? row * .5f : row;
            float y = (1 - 2 * t) * sy;
            Vec3 origin = {pos.x + t * (tail.x - pos.x), pos.y + t * (tail.y - pos.y),
                           pos.z + t * (tail.z - pos.z)};
            for (unsigned col = 0; col <= cols; ++col) {
                float u = cols == 2 ? col * .5f : col;
                float x = (2 * u - 1) * sx;
                float dx = x * c - y * s, dy = x * s + y * c;
                grid[row][col] =
                    (vita2d_texture_vertex){origin.x + dx * camera_view[0][0] + dy * camera_view[1][0],
                                            origin.y + dx * camera_view[0][1] + dy * camera_view[1][1],
                                            origin.z + dx * camera_view[0][2] + dy * camera_view[1][2],
                                            cols == 2            ? 1 - fabsf(2 * u - 1)
                                            : p->kind & TexFlipS ? 1 - u
                                                                 : u,
                                            rows == 2            ? fabsf(2 * t - 1)
                                            : p->kind & TexFlipT ? 1 - t
                                                                 : t};
            }
        }
        unsigned j = 0;
        for (unsigned row = 0; row < rows; ++row)
            for (unsigned col = 0; col < cols; ++col)
                for (unsigned i = 0; i < 6; ++i) {
                    unsigned k = corners[i];
                    v[j++] = grid[row + (k == 0 || k == 3)][col + (k >= 2)];
                }
    }
    // Reject only when all vertices lie outside the same clip plane.
    unsigned planes = 15;
    for (unsigned i = 0; i < count && planes; ++i) {
        vita2d_texture_vertex a = v[i];
        float w = projection[3] * a.x + projection[7] * a.y + projection[11] * a.z + projection[15];
        float x = projection[0] * a.x + projection[4] * a.y + projection[8] * a.z + projection[12];
        float y = projection[1] * a.x + projection[5] * a.y + projection[9] * a.z + projection[13];
        planes &= (x < -w) | ((x > w) << 1) | ((y < -w) << 2) | ((y > w) << 3);
    }
    return planes ? 0 : count;
}

static void pack_ramp(float* to, const vita2d_texture_vertex* v, unsigned count,
                      GXColor prim, GXColor env)
{
    for (unsigned j = 0; j < count; ++j, to += 7) {
        memcpy(to, &v[j], sizeof(v[j]));
        memcpy(to + 5, &prim, 4);
        memcpy(to + 6, &env, 4);
    }
}

#ifdef VITA_REGULAR_ENDING
// Workers compact visible quads inside disjoint slices of the existing frame
// allocation. Only the game thread touches the texture cache or submits draws.
enum { SparkChunk = 64, SparkMax = 65535 / 6 };
static struct {
    HSD_Particle* first;
    unsigned offset, ready;
    u8 counts[SparkChunk];
} spark_jobs[(SparkMax + SparkChunk - 1) / SparkChunk];
static unsigned spark_next, spark_total;
static float* spark_batch;

static void claim_particles(void)
{
    HSD_psAppSRT* last_srt = NULL;
    Mtx world;
    for (;;) {
        unsigned i = __atomic_fetch_add(&spark_next, 1, __ATOMIC_RELAXED);
        if (i * SparkChunk >= spark_total) return;
        typeof(spark_jobs[0])* job = &spark_jobs[i];
        HSD_Particle* p = job->first;
        float* to = spark_batch + job->offset * 7;
        unsigned n = spark_total - i * SparkChunk;
        if (n > SparkChunk) n = SparkChunk;
        for (unsigned j = 0; j < n; ++j, p = p->next) {
            vita2d_texture_vertex v[24];
            unsigned count = particle_vertices(p, v, &last_srt, world);
            job->counts[j] = count;
            if (!count) continue;
            GXColor prim, env;
            vita_particle_colors(p, &prim, &env);
            if (!(p->kind & PrimEnv) || !(p->kind & DispTexture)) env = (GXColor){0};
            pack_ramp(to, v, count, prim, env);
            to += count * 7;
        }
        __atomic_store_n(&job->ready, 1, __ATOMIC_RELEASE);
    }
}
#endif

static void particle_link(SceGxmContext* ctx, HSD_Particle* head, HSD_Particle* end, SparkImage** cache)
{
    if (!*cache) {
#ifdef VITA_REGULAR_ENDING
        if (menu_active || (stage_info.grkind != Gr_Kind_Last && stage_info.grkind != Gr_Kind_Corneria))
#endif
            spark_count = spark_used = 0;
    }
    // Consecutive particles with the same image, blend and depth test become one draw.
    float* batch = NULL;
    unsigned batch_used = 0, run_start = 0;
    vita2d_texture* run_image = NULL;
    bool run_additive = false;
    SceGxmDepthFunc run_depth = SCE_GXM_DEPTH_FUNC_LESS_EQUAL;
    unsigned words = 10;
    bool parallel = false, spark_plain = false;
#ifdef VITA_STADIUM_FAST
    extern bool demo_ramp_ready(void);
    extern void demo_ramp_run(const float*, const void*, unsigned, vita2d_texture*, bool);
    const bool ramped = (tune.cached & 32768) && demo_ramp_ready();
    if (ramped) words = 7;
    extern bool demo_sprite_ready(void);
    extern void demo_sprite_run(const float*, const void*, unsigned, vita2d_texture*, bool);
    if (ramped || ((tune.cached & 16384) && demo_sprite_ready())) {
        unsigned total = 0;
#ifdef VITA_REGULAR_ENDING
        unsigned sprites = 0;
        bool boss = ramped && stage_info.grkind == Gr_Kind_Last && !menu_active && !crew_running;
#endif
        for (HSD_Particle* p = head; p != end; p = p->next) {
#ifdef VITA_REGULAR_ENDING
            if (boss && sprites < SparkMax && !(sprites % SparkChunk)) {
                typeof(spark_jobs[0])* job = &spark_jobs[sprites / SparkChunk];
                job->first = p;
                job->offset = total;
                job->ready = 0;
            }
            ++sprites;
#endif
            total += 6 * (p->kind & MirrorS ? 2 : 1) * (p->kind & MirrorT ? 2 : 1);
        }
        if (total && total <= 65535) {
            batch = vita2d_pool_memalign(total * words * 4, 16);
            CHECK(batch);
#ifdef VITA_REGULAR_ENDING
            if (boss && sprites >= 512) {
                spark_total = sprites;
                spark_batch = batch;
                spark_next = 0;
                parallel = particle_jobs = true;
                crew_start();
            }
#endif
        }
    }
    spark_plain = ramped && batch;
#define FLUSH_SPRITES() do { \
        if (batch_used > run_start) { \
            sceGxmSetFrontDepthFunc(ctx, run_depth); \
            sceGxmSetBackDepthFunc(ctx, run_depth); \
            if (ramped) demo_ramp_run(projection, batch + run_start * words, batch_used - run_start, run_image, run_additive); \
            else demo_sprite_run(projection, batch + run_start * words, batch_used - run_start, run_image, run_additive); \
            run_start = batch_used; \
        } \
    } while (0)
#else
#define FLUSH_SPRITES() ((void)0)
#endif
    unsigned visited = 0;
#ifdef VITA_CLASSIC_BENCHMARK
    unsigned draws = 0;
#endif
    HSD_psAppSRT* last_srt = NULL;
    Mtx world;
    for (HSD_Particle* p = head; p != end; p = p->next, ++visited) {
        if (!(visited % 64)) AUDIO_PUMP();
        vita2d_texture_vertex local[24];
        unsigned count;
#ifdef VITA_REGULAR_ENDING
        if (parallel) {
            typeof(spark_jobs[0])* job = &spark_jobs[visited / SparkChunk];
            if (!(visited % SparkChunk)) {
#ifdef VITA_CLASSIC_BENCHMARK
                unsigned wait_start = 0;
#endif
                while (!__atomic_load_n(&job->ready, __ATOMIC_ACQUIRE)) {
#ifdef VITA_CLASSIC_BENCHMARK
                    if (!wait_start) wait_start = sceKernelGetProcessTimeWide();
#endif
                    AUDIO_PUMP();
                    CHECK(!sceKernelDelayThread(50));
                }
#ifdef VITA_CLASSIC_BENCHMARK
                if (wait_start) manual_times.spark_wait += (unsigned)sceKernelGetProcessTimeWide() - wait_start;
#endif
                if (batch_used != job->offset) {
                    FLUSH_SPRITES();
                    batch_used = run_start = job->offset;
                }
            }
            count = job->counts[visited % SparkChunk];
        } else
#endif
            count = particle_vertices(p, local, &last_srt, world);
        if (!count) continue;
        GXColor tint, low;
        vita2d_texture* image = spark_image(p, cache, &tint, &low, spark_plain, parallel);
        SceGxmDepthFunc depth = p->kind & NoZComp ? SCE_GXM_DEPTH_FUNC_ALWAYS : SCE_GXM_DEPTH_FUNC_LESS_EQUAL;
        bool additive = (p->kind >> 22 & 3) == 1;
        if (batch) {
            if (image != run_image || additive != run_additive || depth != run_depth) FLUSH_SPRITES();
#ifdef VITA_CLASSIC_BENCHMARK
            draws += batch_used == run_start;
#endif
            run_image = image;
            run_additive = additive;
            run_depth = depth;
            float* to = batch + batch_used * words;
            if (spark_plain && !parallel) pack_ramp(to, local, count, tint, low);
            for (unsigned j = 0; !spark_plain && j < count; ++j, to += 10) {
                to[0] = local[j].x; to[1] = local[j].y; to[2] = local[j].z;
                to[3] = to[4] = to[5] = 0;
                to[6] = local[j].u; to[7] = local[j].v;
                to[8] = 0;
                memcpy(to + 9, &tint, 4);
            }
            batch_used += count;
            continue;
        }
        sceGxmSetFrontDepthFunc(ctx, depth);
        sceGxmSetBackDepthFunc(ctx, depth);
        vita2d_texture_vertex* v = vita2d_pool_memalign(count*sizeof(*v), 16);
        CHECK(v);
        memcpy(v, local, count*sizeof(*v));
        demo_sprite(projection, v, count, image, additive, tint);
#ifdef VITA_STADIUM_PROFILE
        ++manual_times.sprites;
        manual_times.sprite_vertices += count;
#endif
    }
    FLUSH_SPRITES();
#undef FLUSH_SPRITES
#ifdef VITA_CLASSIC_BENCHMARK
    manual_times.spark_count += visited;
    manual_times.spark_draws += draws;
#endif
#ifdef VITA_REGULAR_ENDING
    if (parallel) {
        crew_join();
        particle_jobs = false;
    }
#endif
}

static void particles(SceGxmContext* ctx)
{
    SparkImage* cache = previous_target ? stadium_sparks : NULL;
    sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_DISABLED);
    sceGxmSetBackDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_DISABLED);
    particle_link(ctx, hsd_804D0908[0], NULL, &cache);
    particle_link(ctx, hsd_804D0908[2], NULL, &cache);
    // The match HUD camera owns GX link 8 (particle list 1).
#ifdef STOCK_CALLBACKS
    if (!hud.archive)
#endif
        particle_link(ctx, hsd_804D0908[1], NULL, &cache);
    // The world pool starts beyond the monitor camera's reserved range.
    if (previous_target && writing) stadium_sparks = cache;
    sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_LESS_EQUAL);
    sceGxmSetBackDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_LESS_EQUAL);
    sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_ENABLED);
    sceGxmSetBackDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_ENABLED);
}

static SceGxmContext* begin_geometry(void)
{
    SceGxmContext* ctx = vita2d_get_context();
    sceGxmSetCullMode(ctx, SCE_GXM_CULL_NONE);
    sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_LESS_EQUAL);
    sceGxmSetBackDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_LESS_EQUAL);
    sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_ENABLED);
    sceGxmSetBackDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_ENABLED);
    return ctx;
}

#ifdef STOCK_CALLBACKS
extern HSD_Archive* vita_live_archive(HSD_Joint*);
extern HSD_Archive* vita_rigid_article(Item*);
extern unsigned vita_article_pose_nodes(int);
void stock_vs_hud(HSD_Archive* archive, const int* slots, int count, int fighters, bool stocks, bool preloaded)
{
    CHECK(count >= 1 && count <= 4 && fighters >= count && fighters <= 8);
    hud.preloaded = preloaded;
    hud.count = count;
    hud.fighters = fighters;
    hud.stocks = stocks;
    for (int i = 0; i < count; ++i) hud.slots[i] = slots ? slots[i] : i;
    hud.archive = archive;
    if (!manual_vs) ifStatus_802F665C(count);
}

static void ortho_view(float* matrix, HSD_CObj* cobj, float scale)
{
    float top, bottom, left, right;
    HSD_CObjGetOrtho(cobj, &top, &bottom, &left, &right);
    float near_z = HSD_CObjGetNear(cobj), far_z = HSD_CObjGetFar(cobj);
    CHECK(right > left && top > bottom && far_z > near_z);
    Mtx view;
    HSD_CObjGetViewingMtx(cobj, view);
    for (int i = 0; i < 4; ++i) {
        float w = i == 3;
        matrix[i*4] = (2*view[0][i] - w*(right+left)) / ((right-left)*scale);
        matrix[i*4+1] = (2*view[1][i] - w*(top+bottom)) / (top-bottom);
        matrix[i*4+2] = (-view[2][i] - w*near_z) / (far_z-near_z);
        matrix[i*4+3] = w;
    }
}

typedef struct {
    Bone bones[112];
    unsigned count;
    Mtx matrices[10];
} BowPose;

static void bow_pose(HSD_Archive* a, BowPose* pose, HSD_JObj* j, HSD_Joint* desc)
{
    for (; desc; desc = desc->next, j = j->next) {
        extent(a, desc, sizeof(*desc));
        CHECK(j && (HSD_Joint*)j->id == desc && pose->count < COUNT(pose->bones));
        Bone* bone = &pose->bones[pose->count++];
        bone->desc = desc;
        HSD_JObjSetupMatrix(j);
        C_MTXCopy(j->mtx, bone->world);
        if (desc->mtx) {
            CHECK(j->envelopemtx);
            C_MTXConcat(j->mtx, j->envelopemtx, bone->skin);
        }
        bow_pose(a, pose, j->child, desc->child);
    }
    CHECK(!j);
}

enum AttachedPass { Ordinary, Knockout, MarioFire, LitItem, TrophyItem, StageClear, ResultOpaque, ResultEdge, ResultTranslucent };

#ifdef VITA_STADIUM_FAST
// Only the packed model-space attributes survive the mirror pass. The main
// camera still supplies its own pose, UV transform, material and lights.
static struct ItemStream {
    HSD_PObjDesc* desc;
    HSD_Archive* archive;
    const void* data;
    unsigned count, slots;
    bool textured;
} mirror_items[128];

// Lit items use immutable common-archive geometry. Keep only CPU copies
// across frames; each submission still owns its pool storage and uniforms.
static struct ItemStream item_meshes[128];
static float item_vertices[8192][10] __attribute__((aligned(16)));
static unsigned item_mesh_count, item_vertex_count;

static const void* item_stream(HSD_Archive* a, HSD_PObjDesc* p, unsigned slots,
                               bool textured, unsigned* count)
{
    struct ItemStream* entry = NULL;
    if (stage_info.grkind == Gr_Kind_Izumi &&
        ((preparing_zoom && writing == live_target) || (reuse_zoom && !writing && mirror_bytes))) {
        entry = &mirror_items[((uintptr_t)p >> 2) % COUNT(mirror_items)];
        if (reuse_zoom && entry->desc == p && entry->archive == a &&
            entry->slots == slots && entry->textured == textured) {
            *count = entry->count;
#ifdef VITA_STADIUM_BENCHMARK
            manual_times.item_reused += *count;
#endif
            return entry->data;
        }
    }
    for (unsigned i = 0; i < item_mesh_count; ++i) {
        const struct ItemStream* mesh = &item_meshes[i];
        if (mesh->desc != p || mesh->archive != a || mesh->slots != slots ||
            mesh->textured != textured) continue;
        *count = mesh->count;
        unsigned bytes = *count * sizeof(item_vertices[0]);
        void* copy = vita2d_pool_memalign(bytes, 16);
        CHECK(copy);
        memcpy(copy, mesh->data, bytes);
        if (entry && preparing_zoom)
            *entry = (struct ItemStream){p, a, copy, *count, slots, textured};
#ifdef VITA_STADIUM_BENCHMARK
        if (!writing) manual_times.item_reused += *count;
#endif
        return copy;
    }
    CHECK(vertices < COUNT(positions));
    float (*xyz)[3] = positions + vertices, (*uv)[2] = coords + vertices;
    u8* rows = indices + vertices;
    int error = melee_vita_gx_native_mesh((const u8*)p, a->data, a->header.data_size,
        xyz[0], uv[0], slots ? rows : NULL, NULL, COUNT(positions) - vertices, count);
    if (error) OSPanic(__FILE__, __LINE__, "attached mesh %d", error);
    CHECK(*count);
    unsigned bytes = *count * sizeof(item_vertices[0]);
    float (*out)[10] = vita2d_pool_memalign(bytes, 16);
    CHECK(out);
    bool keep = item_mesh_count < COUNT(item_meshes) && *count <= COUNT(item_vertices) - item_vertex_count;
    float (*stream)[10] = keep ? item_vertices + item_vertex_count : out;
    for (unsigned i = 0; i < *count; ++i) {
        memcpy(stream[i], xyz[i], sizeof(xyz[i]));
        if (textured) memcpy(stream[i] + 6, uv[i], sizeof(uv[i]));
        else stream[i][6] = stream[i][7] = 0;
        if (slots) CHECK(rows[i] % 3 == 0 && rows[i] / 3 < slots);
        stream[i][8] = slots ? rows[i] : 0;
        memset(stream[i] + 9, 0xff, 4);
    }
    // Position scratch is free after packing.
    CHECK(!melee_vita_gx_native_normals((const u8*)p, a->data, a->header.data_size, xyz, *count));
    for (unsigned i = 0; i < *count; ++i) memcpy(stream[i] + 3, xyz[i], sizeof(xyz[i]));
    if (keep) {
        item_meshes[item_mesh_count++] = (struct ItemStream){p, a, stream, *count, slots, textured};
        item_vertex_count += *count;
        memcpy(out, stream, bytes);
    }
    if (entry && preparing_zoom)
        *entry = (struct ItemStream){p, a, out, *count, slots, textured};
    return out;
}

static bool draw_lit_item(HSD_Archive* a, HSD_PObjDesc* p, HSD_MObj* material,
                          vita2d_texture* image, const float* clip, MtxPtr transform,
                          Mtx* palette, unsigned slots)
{
    HSD_TObj* t = material->tobj;
    if ((material->rendermode & (RENDER_DIFFUSE | RENDER_VERTEX | RENDER_BLENDING)) != RENDER_DIFFUSE ||
        material->mat->alpha != 1 || material->pe || light_count > 2 || !light_count)
        return false;
    GXColor tint = material->mat->diffuse;
    tint.a = 255;
    if (t) {
        if (tobj_coord(t) != TEX_COORD_UV || tobj_alphamap(t) != TEX_ALPHAMAP_NONE ||
            (t->next && !tobj_bump(t->next))) return false;
        // HSD combines the texture and diffuse color before applying the light.
        unsigned op = tobj_colormap(t);
        if (op == TEX_COLORMAP_REPLACE || (op == TEX_COLORMAP_BLEND && t->blending == 1))
            tint = (GXColor){255,255,255,255};
        else if (op != TEX_COLORMAP_MODULATE) return false;
    }
    unsigned count;
    const void* stream = item_stream(a, p, slots, image != NULL, &count);
#ifdef VITA_STADIUM_BENCHMARK
    if (!writing) manual_times.item_lit += count;
#endif
    float lights[16] = {0}, ambient_rgba[4];
    shader_lights(material->mat->ambient, ambient_rgba, lights);
    float base[4] = {1, 1, 1, 1};
    if (!image) {
        base[0] = tint.r / 255.f;
        base[1] = tint.g / 255.f;
        base[2] = tint.b / 255.f;
    }
    demo_skinned(clip, stream, count, NULL, image, tint, true,
                 slots ? (const float (*)[3][4])palette : (const float (*)[3][4])transform,
                 slots ? slots : 1, lights, ambient_rgba, base, t ? &t->mtx[0][0] : NULL, 0, 0, NULL);
    return true;
}
#endif

static GXColor fire_tint(GXColor color, GXColor mat)
{
    return (GXColor){(color.r * mat.r + 127) / 255, (color.g * mat.g + 127) / 255,
                     (color.b * mat.b + 127) / 255, mat.a};
}

#ifdef VITA_STADIUM_PREP
static struct ObjectMesh* prepared_mesh(HSD_Archive* a, HSD_PObjDesc* p)
{
    for (unsigned i = 0; i < prep.mesh_count; ++i)
        if (prep.meshes[i].desc == p && prep.meshes[i].archive == a) return &prep.meshes[i];
    return NULL;
}

static void prepare_object_mesh(HSD_Archive* a, HSD_PObjDesc* p)
{
    if (prepared_mesh(a, p)) return;
    unsigned first = prep.vertex_count, n;
    if (prep.mesh_count == COUNT(prep.meshes) || first == COUNT(prep.xyz)) {
        ++manual_times.prep_full;
        return;
    }
    int error = melee_vita_gx_native_mesh((const u8*)p, a->data, a->header.data_size,
        prep.xyz[first], prep.uv[first], prep.slots + first, NULL, COUNT(prep.xyz) - first, &n);
    if (error == -7) {
        ++manual_times.prep_full;
        return;
    }
    if (error) OSPanic(__FILE__, __LINE__, "prep mesh %d", error);
    CHECK(n);
    prep.meshes[prep.mesh_count++] = (struct ObjectMesh){a, p, first, n};
    prep.vertex_count += n;
    manual_times.prep_objects += n;
}
#endif

// Live models can disappear on a motion change. Keep the pose local to this draw.
static unsigned draw_attached(HSD_Archive* a, HSD_JObj* root, const float* matrix,
                              BowPose* bow, enum AttachedPass pass)
{
    unsigned draws = 0;
#ifdef VITA_REGULAR_ENDING
    bool ending = pass >= ResultOpaque && menu_active == ClassicPanel && vita_ending_model(a);
#else
    const bool ending = false;
#endif
    for (HSD_JObj* j = root; j; j = j->next) {
        if (j->flags & (JOBJ_SPLINE | JOBJ_PTCL)) continue;
        if (matrix == hud.projection && !(j->flags & (hud.pass << JOBJ_TRSP_SHIFT))) {
            if (j->flags & (hud.pass << 28))
                draws += draw_attached(a, j->child, matrix, bow, pass);
            continue;
        }
        HSD_Joint* joint = (HSD_Joint*)j->id;
#ifdef VITA_CLASSIC_FIRST_MATCH
        if (pass == TrophyItem) {
            extern HSD_Archive* vita_trophy_archive(HSD_Joint*);
            a = vita_trophy_archive(joint);
            CHECK(a);
        }
#endif
        extent(a, joint, sizeof(*joint));
        HSD_DObjDesc* desc = joint->u.dobjdesc;
#ifdef VITA_STADIUM_PREP
        if (prep.collecting) {
            if (!(j->flags & JOBJ_HIDDEN)) {
                for (HSD_DObj* d = j->u.dobj; d; d = d->next, desc = desc->next) {
                    extent(a, desc, sizeof(*desc));
                    if ((d->flags & DOBJ_HIDDEN) || d->mobj->mat->alpha <= 0) continue;
                    for (HSD_PObjDesc* p = desc->pobjdesc; p; p = p->next) {
                        extent(a, p, sizeof(*p));
                        prepare_object_mesh(a, p);
                    }
                }
            }
            draw_attached(a, j->child, matrix, NULL, pass);
            continue;
        }
#endif
        HSD_JObjSetupMatrix(j);
        Mtx billboard;
        MtxPtr transform = j->mtx;
        const float* clip = matrix;
        if (matrix == projection && (j->flags & JOBJ_BILLBOARD_FIELD)) {
            HSD_JObjMakePositionMtx(j, camera_view, billboard);
            transform = billboard;
            clip = view_projection;
        }
        for (HSD_DObj* d = j->u.dobj; d; d = d->next, desc = desc->next) {
            extent(a, desc, sizeof(*desc));
            if ((j->flags & JOBJ_HIDDEN) || (d->flags & DOBJ_HIDDEN)) continue;
            if (matrix == hud.projection && !(d->flags & (hud.pass << DOBJ_TRSP_SHIFT))) continue;
            if (pass >= ResultOpaque && !(d->flags & (HSD_GObj_80390EB8(pass - ResultOpaque) << DOBJ_TRSP_SHIFT)))
                continue;
            HSD_Material* mat = d->mobj->mat;
            HSD_TObj* layer = d->mobj->tobj;
            bool stand = false;
#ifdef STOCK_CALLBACKS
            stand = joint == Fighter_804D6514;
#endif
#ifdef VITA_REGULAR_ENDING
            stand = stand || (pass >= ResultOpaque && menu_active == ClassicPanel);
#endif
            // PlCo and GmRgStnd both put bump intensity before reflected metal.
            stand = stand && layer && tobj_bump(layer) && layer->next &&
                    tobj_coord(layer->next) == TEX_COORD_REFLECTION;
            if (stand) layer = layer->next;
            bool core = pass == MarioFire && layer && tobj_alphamap(layer) == TEX_ALPHAMAP_BLEND;
            bool ifall = matrix == hud.projection && a == hud.archive;
            bool hud_blend = ifall && layer &&
                             tobj_colormap(layer) == TEX_COLORMAP_BLEND &&
                             tobj_alphamap(layer) == TEX_ALPHAMAP_BLEND;
            u8 weight = hud_blend ? 255 * fminf(1, fmaxf(0, layer->blending)) + 0.5f : 0;
            if (!core && !weight && mat->alpha <= 0) continue;
            GXColor tint = mat->diffuse;
            tint.a = 255 * fminf(fmaxf(mat->alpha, 0), 1);
            vita2d_texture* image = NULL;
            vita2d_texture* inverse = NULL;
            GXColor outline;
            vita2d_texture* mask = NULL;
            GXColor base;
            if (layer) {
                HSD_TObjDesc tex = *(stand ? desc->mobjdesc->texdesc->next : desc->mobjdesc->texdesc);
                tex.imagedesc = layer->imagedesc;
                HSD_TlutDesc palette;
                if (layer->tluttbl && layer->tlut_no != (u8)-1) {
                    for (unsigned i = 0; i <= layer->tlut_no; ++i) CHECK(layer->tluttbl[i]);
                    HSD_Tlut* lut = layer->tluttbl[layer->tlut_no];
                    palette = (HSD_TlutDesc){ .lut = lut->lut, .fmt = lut->fmt, .n_entries = lut->n_entries };
                    tex.tlutdesc = &palette;
                }
                HSD_TOBJ_METHOD(layer)->make_mtx(layer);
                if (matrix == hud.projection) {
                    HSD_TObjTev* tev = layer->tev;
                    if (pass == StageClear && tev &&
                        (tev->active & TOBJ_TEVREG_ACTIVE_COLOR_TEV)) {
                        CHECK(tev->color_a == TOBJ_TEV_CC_TEX0_RGB &&
                              tev->color_b == TOBJ_TEV_CC_KONST_RGB &&
                              tev->color_c == GX_CC_TEXC && tev->color_d == GX_CC_ZERO);
                        inverse = demo_inverse_ia4(&tex);
                        outline = fire_tint(tev->tev0, tint);
                        tint = fire_tint(tev->konst, tint);
                    } else if (ifall && tev && (tev->active & TOBJ_TEVREG_ACTIVE_COLOR_TEV)) {
                        CHECK(tev->color_a == TOBJ_TEV_CC_TEX0_RGB &&
                              tev->color_b == TOBJ_TEV_CC_KONST_RGB &&
                              tev->color_c == GX_CC_TEXC && tev->color_d == GX_CC_ZERO);
                        // IfAll marks and countdown glow use white at both ends;
                        // the final timer instead ramps from black to red.
                        if (tobj_alphamap(layer) == TEX_ALPHAMAP_NONE) {
                            CHECK(!tev->tev0.r && !tev->tev0.g && !tev->tev0.b);
                            tint = fire_tint(tev->konst, tint);
                        } else {
                            CHECK(tev->tev0.r == 255 && tev->tev0.g == 255 && tev->tev0.b == 255 &&
                                  tev->konst.r == 255 && tev->konst.g == 255 && tev->konst.b == 255);
                        }
                        image = demo_hud_intensity(layer);
                    }
                    if (weight == 255) tint = (GXColor){255,255,255,255};
                    for (int slot = 0; slot < 6; ++slot)
                        if (magnified_desc[slot] && magnified_desc[slot] == tex.imagedesc)
                            image = magnified[slot];
                }
                if (ending && layer->imagedesc->format == GX_TF_I4 &&
                    tobj_alphamap(layer) == TEX_ALPHAMAP_NONE)
                    image = demo_hud_intensity(layer);
                if (!image) image = demo_texture(&tex);
                CHECK(image);
                if (core) {
                    // HSD interpolates both RGB and alpha. The starting alpha is zero.
                    CHECK(mat->alpha == 0 && tobj_colormap(layer) == TEX_COLORMAP_BLEND);
                    float b = fminf(1, fmaxf(0, layer->blending));
                    if (b == 0) continue;
                    base = tint;
                    base.a = 255 * b * (1 - b) + 0.5f;
                    u8 value = 255 * b + 0.5f;
                    tint = (GXColor){value, value, value, value};
                    if (base.a) {
                        mask = demo_fire_mask(&tex);
                        CHECK(mask);
                    }
                } else if ((pass == Knockout || pass == MarioFire) && layer->tev) {
                    HSD_TObjTev* tev = layer->tev;
                    if (tev->active & TOBJ_TEVREG_ACTIVE_COLOR_TEV) {
                        CHECK(tev->color_a == TOBJ_TEV_CC_TEX0_RGB &&
                              tev->color_b == TOBJ_TEV_CC_KONST_RGB &&
                              tev->color_c == GX_CC_TEXC && tev->color_d == GX_CC_ZERO);
                        inverse = demo_inverse_ia4(&tex);
                        CHECK(inverse);
                        outline = pass == MarioFire ? fire_tint(tev->tev0, tint) : tev->tev0;
                        outline.a = tint.a;
                        tint = pass == MarioFire ? fire_tint(tev->konst, tint) : tev->konst;
                        tint.a = outline.a;
                    } else if (tev->active & TOBJ_TEVREG_ACTIVE_ALPHA_TEV) {
                        CHECK(tev->alpha_a == GX_CA_ZERO && tev->alpha_b == TOBJ_TEV_CA_KONST_A &&
                              tev->alpha_c == GX_CA_TEXA && tev->alpha_d == GX_CA_ZERO);
                        tint.a = tint.a * tev->konst.a / 255;
                    }
                }
            }
            for (HSD_PObjDesc* p = desc->pobjdesc; p; p = p->next) {
                extent(a, p, sizeof(*p));
                bool weighted = bow && (p->flags & 0x3000) == POBJ_ENVELOPE;
                bool morph = (p->flags & 0x3000) == POBJ_SHAPEANIM;
                bool colored = (pass == StageClear || ending) && (d->mobj->rendermode & RENDER_VERTEX);
                bool lit = ending && (d->mobj->rendermode & RENDER_DIFFUSE);
                unsigned slots = 0;
                if (morph) {
                    CHECK((matrix == hud.projection || ending) && p == desc->pobjdesc && !p->next &&
                          p->verts->attr == GX_VA_POS && p->verts->attr_type == GX_INDEX16);
                } else if (weighted) {
                    CHECK(p->u.envelope_p);
                    Mtx correction;
                    MtxPtr node = _HSD_mkEnvelopeModelNodeMtx(j, correction);
                    memset(bow->matrices, 0, sizeof(bow->matrices));
                    slots = envelope_palette(a, bow->bones, bow->count, p->u.envelope_p,
                                             true, bow->matrices, node);
                    CHECK(slots);
                } else {
                    CHECK((p->flags & 0x3000) == POBJ_SKIN && !p->u.joint);
                }
#ifdef VITA_STADIUM_FAST
                if (pass == LitItem && clip == matrix &&
                    draw_lit_item(a, p, d->mobj, image, clip, transform, weighted ? bow->matrices : NULL,
                                  slots)) {
                    ++draws;
                    continue;
                }
#endif
                bool emboss = ending && stand;
                unsigned n;
                CHECK(vertices < COUNT(positions));
                float (*xyz)[3] = positions + vertices, (*uvs)[2] = coords + vertices;
                u8* slots_in = indices + vertices;
#ifdef VITA_STADIUM_PREP
                struct ObjectMesh* cached = matrix == projection ? prepared_mesh(a, p) : NULL;
                if (cached) {
                    xyz = prep.xyz + cached->first;
                    uvs = prep.uv + cached->first;
                    slots_in = prep.slots + cached->first;
                    n = cached->count;
                    manual_times.objects_used += n;
                } else
#endif
                {
                    unsigned capacity = COUNT(positions) - vertices;
                    if ((morph || colored || emboss) && capacity > COUNT(records)) capacity = COUNT(records);
                    int error = melee_vita_gx_native_mesh((const u8*)p, a->data, a->header.data_size,
                        xyz[0], uvs[0], weighted ? slots_in : NULL, (morph || colored || emboss) ? records : NULL, capacity, &n);
                    if (error) OSPanic(__FILE__, __LINE__, "attached mesh %d", error);
                    if (colored)
                        CHECK(melee_vita_gx_direct_colors((const u8*)p, a->data, a->header.data_size,
                                                         records, n, colors + vertices, true) == 1);
                    if (morph) {
                        float (*points)[3], (*normals)[3];
                        menu_shape_buffers(d->pobj, &points, &normals);
                        for (unsigned i = 0; i < n; ++i) {
                            unsigned index = (records[i][0] << 8) | records[i][1];
                            CHECK(index < p->u.shape_set->nb_vertex_index);
                            memcpy(xyz[i], points[index], sizeof(xyz[i]));
                        }
                    }
                }
                void* out = vita2d_pool_memalign(n * (image ? sizeof(vita2d_texture_vertex) :
                                                      sizeof(vita2d_color_vertex)), 16);
                CHECK(out && n);
                float (*normal)[3] = xyz + n;
                if (stand || lit) {
                    CHECK(n <= (COUNT(positions) - vertices) / 2);
                    CHECK(!melee_vita_gx_native_normals((const u8*)p, a->data, a->header.data_size, normal, n));
                }
                vita2d_texture_vertex *height = NULL, *shifted = NULL;
                if (emboss) {
                    struct melee_vita_basis* basis = vita2d_pool_memalign(n * sizeof(*basis), 16);
                    height = vita2d_pool_memalign(n * sizeof(*height), 16);
                    shifted = vita2d_pool_memalign(n * sizeof(*shifted), 16);
                    CHECK(height && shifted && basis && light_count);
                    CHECK(melee_vita_gx_basis((const u8*)p, a->data, a->header.data_size,
                                              records, n, basis, true) == 3);
                    // Preserve the authored NBT magnitudes: they encode the height offset.
                    for (unsigned i = 0; i < n; ++i) {
                        Vec3 v, src = {xyz[i][0], xyz[i][1], xyz[i][2]};
                        C_MTXMultVec(transform, &src, &v);
                        Vec3 l = points[0].position;
                        if (!points[0].infinite) l = unit((Vec3){l.x-v.x,l.y-v.y,l.z-v.z});
                        Vec3 b, t, normal_world;
                        memcpy(&b, basis[i].binormal, sizeof(b));
                        memcpy(&t, basis[i].tangent, sizeof(t));
                        memcpy(&normal_world, basis[i].normal, sizeof(normal_world));
                        C_MTXMultVecSR(transform, &b, &b);
                        C_MTXMultVecSR(transform, &t, &t);
                        C_MTXMultVecSR(transform, &normal_world, &normal_world);
                        float length = sqrtf(dot(normal_world, normal_world));
                        height[i] = (vita2d_texture_vertex){v.x,v.y,v.z,uvs[i][0],uvs[i][1]};
                        shifted[i] = height[i];
                        if (length) {
                            shifted[i].u += dot(l,b) / length;
                            shifted[i].v += dot(l,t) / length;
                        }
                    }
                }
                if (stand) {
                    Mtx view;
                    C_MTXConcat(camera_view, transform, view);
                    for (unsigned i = 0; i < n; ++i) {
                        Vec3 eye = direction(view, normal[i]);
                        uvs[i][0] = .5f + .5f * eye.x;
                        uvs[i][1] = .5f - .5f * eye.y;
                    }
                }
                vita2d_color_vertex* shade = NULL;
                if (ending && image && (lit || colored)) {
                    shade = vita2d_pool_memalign(n * sizeof(*shade), 16);
                    CHECK(shade);
                }
                Vec3 amb = lit ? ambient_color(mat->ambient) : (Vec3){0};
                for (unsigned i = 0; i < n; ++i) {
                    Vec3 v, src = {xyz[i][0], xyz[i][1], xyz[i][2]};
                    if (pass == StageClear) {
                        // Extend only the outer vertices of GmRegClr's two black
                        // quads and the shared left edge of its two panel variants.
                        if (!image && !colored && fabsf(src.x) == 37.f)
                            src.x *= screen_scale;
                        else if (image && layer->imagedesc->width == 80 &&
                                 layer->imagedesc->height == 160 && src.x < -63.f)
                            src.x -= 37.f * (screen_scale - 1);
                    }
                    if (weighted) {
                        unsigned slot = slots_in[i] / 3;
                        CHECK(slots_in[i] % 3 == 0 && slot < slots);
                        C_MTXMultVec(bow->matrices[slot], &src, &v);
                    } else {
                        C_MTXMultVec(transform, &src, &v);
                    }
                    unsigned color = colored ? colors[vertices+i] : RGBA8(tint.r,tint.g,tint.b,tint.a);
                    if (lit) {
                        GXColor base = tint;
                        if (colored) memcpy(&base, &color, sizeof(base));
                        color = illumination(amb, v, direction(transform, normal[i]), base);
                    }
                    if (emboss) color = (color & 0xff000000) | ((color & 0xfefefe) >> 1);
                    if (shade) shade[i] = (vita2d_color_vertex){v.x,v.y,v.z,color};
                    if (image) {
                        float* uv = uvs[i];
                        ((vita2d_texture_vertex*)out)[i] = (vita2d_texture_vertex){
                            v.x,v.y,v.z,
                            layer->mtx[0][0]*uv[0] + layer->mtx[0][1]*uv[1] + layer->mtx[0][3],
                            layer->mtx[1][0]*uv[0] + layer->mtx[1][1]*uv[1] + layer->mtx[1][3]};
                    } else
                        ((vita2d_color_vertex*)out)[i] = (vita2d_color_vertex){
                            v.x,v.y,v.z,color};
                }
                HSD_PEDesc* pe = d->mobj->pe;
                bool additive = image && pe && pe->type == GX_BM_BLEND &&
                                pe->src_factor == GX_BL_SRCALPHA && pe->dst_factor == GX_BL_ONE;
                bool no_write = d->mobj->rendermode & RENDER_NO_ZUPDATE;
                if (no_write) {
                    sceGxmSetFrontDepthWriteEnable(vita2d_get_context(), SCE_GXM_DEPTH_WRITE_DISABLED);
                    sceGxmSetBackDepthWriteEnable(vita2d_get_context(), SCE_GXM_DEPTH_WRITE_DISABLED);
                }
                // IA4 intensity interpolates the live TEV colors. Apply coverage once.
                if (inverse) demo_sprite(clip, out, n, inverse, additive, outline);
                if (shade) {
                    demo_cutout(clip, out, n, image, shade);
                } else if (colored && image) {
                    // The SCORE label and frame share one atlas, with a flat
                    // RGBA6 color per strip rather than a material tint.
                    CHECK(!inverse && !additive && n % 3 == 0);
                    for (unsigned start = 0, end; start < n; start = end) {
                        uint32_t rgba = colors[vertices + start];
                        end = start + 1;
                        while (end < n && colors[vertices + end] == rgba) ++end;
                        CHECK((end - start) % 3 == 0);
                        GXColor color;
                        memcpy(&color, &rgba, sizeof(color));
                        demo_submit(clip, (vita2d_texture_vertex*)out + start, end - start,
                                    image, color, false, false);
                    }
                } else if (hud_blend && weight < 255) {
                    CHECK(!additive);
                    demo_hud_blend(clip, out, n, image, tint, weight);
                } else if (additive || inverse) demo_sprite(clip, out, n, image, true, tint);
                else demo_submit(clip, out, n, image, tint, false, false);
                if (emboss)
                    demo_emboss(clip, height, shifted, n, demo_texture(desc->mobjdesc->texdesc), mat->specular);
                if (mask) demo_sprite(clip, out, n, mask, true, base);
                if (no_write) {
                    sceGxmSetFrontDepthWriteEnable(vita2d_get_context(), SCE_GXM_DEPTH_WRITE_ENABLED);
                    sceGxmSetBackDepthWriteEnable(vita2d_get_context(), SCE_GXM_DEPTH_WRITE_ENABLED);
                }
                ++draws;
            }
        }
        draws += draw_attached(a, j->child, matrix, bow, pass);
    }
    return draws;
}

static unsigned draw_rigid(HSD_Archive* a, HSD_JObj* root, const float* matrix)
{
    return draw_attached(a, root, matrix, NULL, Ordinary);
}

static unsigned draw_weighted(HSD_Archive* a, HSD_JObj* root, HSD_Joint* desc, unsigned nodes,
                              enum AttachedPass pass)
{
#ifdef VITA_STADIUM_PREP
    if (prep.collecting) return draw_attached(a, root, projection, NULL, Ordinary);
#endif
    BowPose pose = { 0 };
    bow_pose(a, &pose, root, desc);
    CHECK(pose.count == nodes);
    return draw_attached(a, root, projection, &pose, pass);
}

static unsigned accessory_draws, effect_draws;
static bool hide_ready;

void stock_clear_draw(HSD_Archive* archive, HSD_GObj* g, intptr_t pass)
{
    hud.pass = HSD_GObj_80390EB8(pass);
    draw_attached(archive, g->hsd_obj, hud.projection, NULL, StageClear);
}

void stock_coin_draw(HSD_Archive* archive, HSD_GObj* g, intptr_t pass)
{
    hud.pass = HSD_GObj_80390EB8(pass);
    draw_rigid(archive, g->hsd_obj, hud.projection);
}

void stock_hud_draw(HSD_GObj* g, intptr_t pass)
{
    if (hide_ready && g == ifStatus_803F9628[3].x0) return;
    HSD_JObj* root = g->hsd_obj;
    HSD_Archive* archive = hud.archive;
    if ((uintptr_t)root->id - (uintptr_t)archive->data >= archive->header.data_size)
        archive = grDatFiles_GetArchive()->unk0;
    stock_coin_draw(archive, g, pass);
}

static bool drawing_hud;

bool stock_hud_text(Vec3 v, float* x, float* y)
{
    if (!drawing_hud) return false;
    const float* p = hud.projection;
    if (p[15] == 1) {
        *x = 480 + (v.x - 320) * (480 / (320 * screen_scale));
        *y = -v.y * (544.f / 480);
    } else {
        CHECK(v.z < 0);
        *x = 480 + 480 * p[0] * v.x / -v.z;
        *y = 272 - 272 * p[5] * v.y / -v.z;
    }
    return true;
}

static void draw_match_hud(void)
{
    HSD_GObj* saved = HSD_GObj_804D7818;
    HSD_GObj* head = HSD_GObjGXLinkHead[HSD_GObjLibInitData.gx_link_max + 1];
    bool stage_clear = false;
    for (HSD_GObj* g = head; g; g = g->next_gx) {
        // GmRegClr attaches SdClr to its model camera but creates a separate
        // priority-19 orthographic camera for the SdDec bonus list on link 20.
        if (g->gxlink_prios == 0x4C00) stage_clear = true;
        bool bonuses = stage_clear && g->gxlink_prios == (1ULL << 20);
        if (!g->render_cb || (g != ifAll_GetHUDGObj() && g->render_cb != fn_802FCAC4 &&
            g->gxlink_prios != 0x8400 && g->gxlink_prios != 0x4C00 && !bonuses)) continue;
        HSD_GObj_804D7818 = g;
        HSD_CObj* cobj = g->hsd_obj;
        if (g->render_cb == fn_802FCAC4 || bonuses) {
            ortho_view(hud.projection, cobj, screen_scale);
        } else {
            Mtx view;
            HSD_CObjGetViewingMtx(cobj, view);
            project_view(hud.projection, view, HSD_CObjGetFov(cobj),
                         HSD_CObjGetAspect(cobj) * screen_scale,
                         HSD_CObjGetNear(cobj), HSD_CObjGetFar(cobj));
        }
        notice_begin_hud_camera();
        drawing_hud = true;
        g->render_cb(g, 0);
        notice_flush_text();
        drawing_hud = false;
    }
    HSD_GObj_804D7818 = saved;
}
static bool hide_rigid_articles;

struct GroundParts {
    HSD_Joint* descriptor;
    HSD_Joint* portraits;
    HSD_JObj* roots[26 + 3];
    unsigned count;
};

static void bind_ground_pose(HSD_JObj* j, unsigned* index, unsigned end, struct GroundParts* parts)
{
    for (; j; j = j->next) {
        // Separately loaded car parts and ice blocks are not bones in the parent mesh.
        if (parts && ((HSD_Joint*)j->id == parts->descriptor ||
                      (parts->portraits && (HSD_Joint*)j->id == parts->portraits))) {
            CHECK(parts->count < COUNT(parts->roots));
            parts->roots[parts->count++] = j;
            continue;
        }
        CHECK(*index < end);
        Bone* b = &models[0].bones[(*index)++];
        CHECK((HSD_Joint*)j->id == b->desc);
        b->pose = j;
        HSD_JObjSetupMatrix(j);
        C_MTXCopy(j->mtx, b->world);
        if (b->desc->mtx) C_MTXConcat(b->world, inverse_bind[*index - 1], b->skin);
        bind_ground_pose(j->child, index, end, parts);
    }
}

static struct GroundMesh* ground_mesh_for(HSD_JObj* root)
{
    unsigned i = 0;
    while (i < ground_count && ground_meshes[i].root != (HSD_Joint*)root->id) ++i;
    CHECK(i < ground_count);
    return &ground_meshes[i];
}

static void bind_ground_mesh(struct GroundMesh* mesh, HSD_JObj* root, bool offscreen,
                             struct GroundParts* parts)
{
    DisplayModel* m = &models[0];
    m->archive = mesh->archive;
    unsigned index = mesh->bone;
    bind_ground_pose(root, &index, mesh->end_bone, parts);
    CHECK(index == mesh->end_bone);
    m->first = mesh->first;
    m->end = mesh->end;
    Bone* previous = NULL;
    HSD_DObj* d = NULL;
    unsigned index_in_bone = 0;
    for (unsigned k = m->first; k < m->end; ++k) {
        Batch* b = &batches[k];
        if (previous != b->bone || b->draw_index < index_in_bone) {
            previous = b->bone;
            d = previous->pose->u.dobj;
            index_in_bone = 0;
        }
        for (; index_in_bone < b->draw_index && d; ++index_in_bone) d = d->next;
        CHECK(d && d->mobj && d->mobj->mat);
        b->live_draw = d;
#ifdef VITA_STADIUM_FAST
        batch_pose[k] = b->bone->pose;
#endif
        if (offscreen && stage_info.grkind == Gr_Kind_Izumi) CHECK(b->texture != live_target);
    }
}

static void clear_ground_draws(void)
{
    for (unsigned k = models[0].first; k < models[0].end; ++k) {
        batches[k].live_draw = NULL;
        batches[k].background_uv = NULL;
    }
}

static bool fzero_cars(Ground* gp)
{
    return (stage_info.grkind == Gr_Kind_MuteCity && gp->map_id == 2) ||
           (stage_info.grkind == Gr_Kind_BigBlue && gp->map_id == 33);
}

static bool ice_platform(Ground* gp)
{
    return stage_info.grkind == Gr_Kind_Icemt && gp->map_id >= 1 && gp->map_id <= 6;
}

static void draw_with_parts(HSD_JObj* root, int part_id)
{
    UnkStageDat* map = grDatFiles_GetArchive()->unk4;
    CHECK(map->unkC > part_id);
    struct GroundParts parts = { .descriptor = map->unk8[part_id].joint };
    if (stage_info.grkind == Gr_Kind_Heal) {
        CHECK(map->unkC > 4);
        parts.portraits = map->unk8[4].joint;
    }
    bind_ground_mesh(ground_mesh_for(root), root, ground_offscreen, &parts);
    draw_model(&models[0], ground_offscreen, NULL);
    clear_ground_draws();
    for (unsigned i = 0; i < parts.count; ++i) {
        HSD_JObj* part = parts.roots[i];
        CHECK(!part->next);
        bind_ground_mesh(ground_mesh_for(part), part, ground_offscreen, NULL);
        draw_model(&models[0], ground_offscreen, NULL);
        clear_ground_draws();
    }
}

static void draw_ground_models(HSD_GObj* g)
{
    if (stage_info.grkind == Gr_Kind_Heal && ground_owner->map_id == 1) {
        draw_with_parts(((HSD_JObj*)g->hsd_obj)->child, 2);
        return;
    }
    if (ice_platform(ground_owner)) {
        draw_with_parts(((HSD_JObj*)g->hsd_obj)->child, 7);
        return;
    }
    if (!fzero_cars(ground_owner)) {
        draw_model(&models[0], ground_offscreen, NULL);
        return;
    }
    // Each generated transform owns a car or wreck, not a DAT mesh of its own.
    bool big_blue = stage_info.grkind == Gr_Kind_BigBlue;
    UnkStageDat* map = grDatFiles_GetArchive()->unk4;
    int part_id = big_blue ? 30 : 28;
    HSD_JObj* first = ((HSD_JObj*)g->hsd_obj)->child;
    // Big Blue reparents the generated wrappers beneath model 33's collision joints.
    if (big_blue) {
        CHECK(map->unkC > 33 && (HSD_Joint*)first->id == map->unk8[33].joint);
        first = first->child;
    }
    for (HSD_JObj* slot = first; slot; slot = slot->next) {
        HSD_JObj* wrapper = big_blue ? slot->child : slot;
        CHECK(wrapper && (!big_blue || !wrapper->next));
        HSD_JObj* car = wrapper->child;
        CHECK(!wrapper->u.dobj && car);
        draw_with_parts(car, part_id);
    }
}

void stock_castle_strip(DynamicsDesc* strip)
{
    extern void demo_lines(const float*, const void*, unsigned);
    if (strip->count < 2) return;
    unsigned count = 2 * (strip->count - 1);
    vita2d_color_vertex* out = vita2d_pool_memalign(count * sizeof(*out), 16);
    CHECK(out);
    unsigned n = 0;
    for (struct DynamicsData* node = strip->data; node; node = node->next) {
        HSD_JObj* joint = node->desc.lb_unk0.jobj;
        HSD_JObjSetMtxDirtyInline(joint);
        HSD_JObjSetupMatrix(joint);
        CHECK(n < count);
        out[n++] = (vita2d_color_vertex){joint->mtx[0][3], joint->mtx[1][3],
                                         joint->mtx[2][3], RGBA8(127,127,127,254)};
        if (n > 1 && node->next) {
            CHECK(n < count);
            out[n] = out[n-1];
            ++n;
        }
    }
    CHECK(n == count);
    demo_lines(projection, out, n);
}

void stock_ground_draw(HSD_GObj* g, unsigned sixths)
{
    CHECK(ground_owner && ground_owner->gobj == g && sixths % 6 == 0);
    point_width = sixths / 6;
#ifdef VITA_STADIUM_FAST
    uint64_t start = batch_clock();
    draw_ground_models(g);
    manual_times.g_model += (unsigned)(batch_clock() - start);
#else
    draw_ground_models(g);
#endif
}

void stock_ground_joint(HSD_JObj* joint)
{
    ground_joint = joint;
    stock_ground_draw(ground_owner->gobj, 0);
    ground_joint = NULL;
}

static void draw_ground_link(HSD_GObj* head, bool offscreen, bool foreground)
{
    DisplayModel* m = &models[0];
    for (HSD_GObj* g = head; g; g = g->next_gx) {
        if (g->p_link != HSD_GOBJ_PLINK_GROUND || g->classifier != HSD_GOBJ_CLASS_STAGE ||
            g->obj_kind != HSD_GObj_JObjKind ||
            !g->hsd_obj || !g->render_cb) continue;
        Ground* gp = g->user_data;
        if (!gp || gp->gobj != g) continue;
        if (stage_info.grkind == Gr_Kind_GreatBay && (gp->x11_flags.b012 == 3) != foreground)
            continue;
        // Both grating groups blend without writing depth. The later sky
        // groups would otherwise cover them through the openings in the deck.
        if (stage_info.grkind == Gr_Kind_Last && ((gp->map_id == 1 || gp->map_id == 2) != foreground))
            continue;
        if (drawing_target_water && gp->map_id != 2) continue;
        HSD_JObj* root = ((HSD_JObj*)g->hsd_obj)->child;
        // Controllers beyond the DAT group count own an empty, allocated child.
        if (!root || (!root->id && !root->child && !root->u.dobj)) continue;
        // Brinstar hides the single-joint bubble and attaches its animated replacement.
        if (stage_info.grkind == Gr_Kind_Zebes && gp->map_id == 3 && root->child) {
            UnkStageDat* map = grDatFiles_GetArchive()->unk4;
            CHECK(map->unkC > 3 && (root->flags & JOBJ_HIDDEN) && !root->next &&
                  (HSD_Joint*)root->id == map->unk8[3].joint &&
                  (HSD_Joint*)root->child->id == map->unk8[2].joint);
            root = root->child;
        }
        if (stage_info.grkind == Gr_Kind_Izumi) {
            if (drawing_rings && gp->map_id != 1) continue;
            if (offscreen && (!gp->x18 || g->gx_link > 5 || !(0x25 & (1u << g->gx_link)))) continue;
            if (!offscreen && gp->x18 && !gp->x10_flags.b3) continue;
        }
        bool portraits = stage_info.grkind == Gr_Kind_Heal && gp->map_id == 1;
        struct GroundMesh* mesh = fzero_cars(gp) || ice_platform(gp) || portraits ? NULL : ground_mesh_for(root);
#ifdef VITA_STADIUM_PREP
        if (prep.collecting) {
            if (mesh) prepare_ground_mesh(mesh, root);
            continue;
        }
#endif
        HSD_Archive* saved_archive = m->archive;
        if (mesh) {
#ifdef VITA_STADIUM_BENCHMARK
            bool timing = !writing && stage_info.grkind == Gr_Kind_Izumi && !drawing_rings;
            uint64_t binding = timing ? sceKernelGetProcessTimeWide() : 0;
#endif
            bind_ground_mesh(mesh, root, offscreen, NULL);
#ifdef VITA_STADIUM_BENCHMARK
            if (timing) PASS_END(binding, fountain_bind);
#endif
        }
#ifdef VITA_STADIUM_FAST
        if ((tune.aux & 2048) && stage_info.grkind == Gr_Kind_Venom && mesh &&
            (present_serial == 1 || present_serial == 126 || present_serial == 175 ||
             gmVs_GetSceneController()->state.frame_count == 1500 ||
             gmVs_GetSceneController()->state.frame_count == 2100)) {
            char line[240];
            snprintf(line, sizeof(line), "VE frame=%u map=%d pass=%u link=%u draws=%u parentScale=%d rootScale=%d xyz=%d,%d,%d",
                     present_serial, gp->map_id, gp->x11_flags.b012, g->gx_link, mesh->end-mesh->first,
                     (int)(root->parent->scale.x*10000), (int)(root->mtx[0][0]*10000),
                     (int)root->mtx[0][3], (int)root->mtx[1][3], (int)root->mtx[2][3]);
            bench_note(line);
            if (gp->map_id == 5) {
                for (int i = 1; i <= player_count; ++i) {
                    const Fighter* fp = models[i].fighter;
                    snprintf(line, sizeof(line), "VE tick=%u player=%d air=%d floor=%d xy100=%d,%d",
                             gmVs_GetSceneController()->state.frame_count, i, fp->ground_or_air,
                             fp->coll_data.floor.index, (int)(100*fp->cur_pos.x), (int)(100*fp->cur_pos.y));
                    bench_note(line);
                }
                for (unsigned n = 0; n < 4; ++n) {
                    HSD_JObj* j = Ground_801C3FA4(g, n);
                    float x = j->mtx[0][3], y = j->mtx[1][3], z = j->mtx[2][3];
                    const float* p = projection;
                    float w = p[3]*x+p[7]*y+p[11]*z+p[15];
                    snprintf(line, sizeof(line), "VE joint=%u flags=%x xyz100=%d,%d,%d screen=%d,%d w=%d", n, j->flags,
                             (int)(100*x),(int)(100*y),(int)(100*z),
                             (int)(480*(1+(p[0]*x+p[4]*y+p[8]*z+p[12])/w)),
                             (int)(272*(1-(p[1]*x+p[5]*y+p[9]*z+p[13])/w)),(int)w);
                    bench_note(line);
                }
                for (unsigned n = 0; n < 2; ++n) {
                    CollJoint* c = &mpGetGroundCollJoint()[n];
                    snprintf(line, sizeof(line), "VE coll=%u xy100=%d,%d..%d,%d root=%d", n,
                             (int)(100*c->bounding_min.x),(int)(100*c->bounding_min.y),
                             (int)(100*c->bounding_max.x),(int)(100*c->bounding_max.y), c->jobj == root);
                    bench_note(line);
                }
            }
        }
#endif
        ground_owner = gp;
        ground_offscreen = offscreen;
        HSD_GObj* saved = HSD_GObj_804D7814;
        HSD_GObj_804D7814 = g;
        HSD_Fog* saved_fog = fog;
        if (!gp->x10_flags.b2) fog = NULL;
#ifdef VITA_STADIUM_FAST
        uint64_t callback_start = sceKernelGetProcessTimeWide();
        g->render_cb(g, 0);
        manual_times.g_cb += (unsigned)(sceKernelGetProcessTimeWide() - callback_start);
#else
        g->render_cb(g, 0);
#endif
        fog = saved_fog;
        HSD_GObj_804D7814 = saved;
        ground_owner = NULL;
        m->archive = saved_archive;
        if (mesh) clear_ground_draws();
    }
}

#if defined(VITA_STADIUM_FAST) && defined(VITA_STADIUM_480_CHECK)
// Same models and light set in both rows. Keep the first capture as live gameplay.
static void compare_item_lighting(void)
{
    static const int kinds[] = {It_Kind_Box, It_Kind_Taru, It_Kind_Kusudama, It_PKind_Kamex};
    for (unsigned i = 0; i < COUNT(kinds); ++i) {
        HSD_Archive* a = NULL;
        HSD_Joint* desc = vita_item_model(kinds[i], &a);
        HSD_JObj* root = HSD_JObjLoadJoint(desc);
        CHECK(root);
        HSD_JObjSetRotationY(root, -.4f);
        BowPose pose = {0};
        unsigned nodes = vita_article_pose_nodes(kinds[i]);
        if (nodes) {
            bow_pose(a, &pose, root, desc);
            CHECK(pose.count == nodes);
        }
        float matrix[16];
        Vec3 eye = {0, 6, 65}, focus = {0, 4, 0};
        Mtx view;
        Vec3 up = {0, 1, 0};
        C_MTXLookAt(view, &eye, &up, &focus);
        project_view(matrix, view, 30, 960.f/544, 20, 160);
        for (unsigned row = 0; row < 2; ++row) {
            float shifted[16];
            memcpy(shifted, matrix, sizeof(shifted));
            for (int k = 0; k < 4; ++k) {
                shifted[4*k] += (i * .5f - .75f) * matrix[4*k+3];
                shifted[4*k+1] += (row ? -.42f : .42f) * matrix[4*k+3];
            }
            unsigned draws = draw_attached(a, root, shifted, nodes ? &pose : NULL, row ? LitItem : Ordinary);
            char line[128];
            snprintf(line, sizeof(line), "ITEM sample kind=%d lit=%u draws=%u lights=%u ambient=%u,%u,%u",
                     kinds[i], row, draws, light_count, ambient.r, ambient.g, ambient.b);
            bench_note(line);
        }
        HSD_JObjUnref(root);
    }
}
#endif

static void draw_live_objects(void)
{
#if defined(VITA_STADIUM_PROFILE) || defined(VITA_STADIUM_BENCHMARK)
    PASS_START(object_start);
#endif
#ifdef VITA_STADIUM_PREP
    unsigned saved_accessories = accessory_draws, saved_effects = effect_draws;
#endif
    accessory_draws = effect_draws = 0;
#if defined(VITA_STADIUM_FAST) && defined(VITA_STADIUM_480_CHECK)
    if ((tune.aux & 131072) && !writing && gmVs_GetSceneController()->state.frame_count == 2100)
        compare_item_lighting();
#endif
    for (HSD_GObj* g = HSD_GObjPLinkHead[HSD_GOBJ_PLINK_ITEM]; g; g = g->next) {
        Item* item = g->user_data;
        if (hide_rigid_articles || !item || !g->hsd_obj || g->obj_kind != HSD_GObj_JObjKind) continue;
#ifdef VITA_CLASSIC_FIRST_MATCH
        HSD_JObj* root = g->hsd_obj;
        if (item->kind == It_Kind_Coin && !root->id && root->child) {
            extern void vita_coin_visibility(Item_GObj*);
            vita_coin_visibility(g);
#ifdef VITA_CLASSIC_BENCHMARK
            CHECK(root->child->next && ((root->child->flags ^ root->child->next->flags) & JOBJ_HIDDEN));
#endif
            draw_attached(NULL, root->child, projection, NULL, TrophyItem);
            continue;
        }
#endif
        bool stage_item = item->kind == It_Kind_Mato || item->kind == It_Kind_Nokonoko ||
                          item->kind == It_Kind_Patapata || item->kind == It_Kind_ZGShell ||
                          item->kind == It_Kind_ZRShell;
        HSD_Archive* archive = stage_item ?
                               grDatFiles_GetArchive()->unk0 : vita_rigid_article(item);
        if (!archive) continue;
#ifdef VITA_STADIUM_BENCHMARK
        if (!writing) ++manual_times.item_models;
#endif
        unsigned nodes = vita_article_pose_nodes(item->kind);
        enum AttachedPass pass = item->kind < It_Kind_Section_Common_Extended_End ||
                                 (item->kind >= It_PKind_Start && item->kind < It_PKind_Terminate) ?
                                 LitItem : Ordinary;
        if (nodes)
            draw_weighted(archive, g->hsd_obj, item->xC8_joint, nodes, pass);
        else
            draw_attached(archive, g->hsd_obj, projection, NULL,
                          item->kind == It_Kind_Mario_Fire || item->kind == It_Kind_Kirby_MarioFire ?
                          MarioFire : pass);
    }
    // Chain items put their segments on a separate process list. The tip can
    // use the unconditional JObj callback even when other links are retracted.
    for (HSD_GObj* g = HSD_GObjPLinkHead[0xA]; g; g = g->next) {
        if (hide_rigid_articles || g->classifier != HSD_GOBJ_CLASS_ITEMLINK ||
            g->gx_link != 6 || g->obj_kind != HSD_GObj_JObjKind || !g->hsd_obj) continue;
        ItemLink* link = g->user_data;
        if (g->render_cb != HSD_GObj_JObjCallback &&
            !(g->render_cb == it_802A24A0 && link && link->x2C_b0)) continue;
        HSD_JObj* root = g->hsd_obj;
        draw_attached(vita_live_archive((HSD_Joint*)root->id), root, projection, NULL, Ordinary);
    }
#if defined(VITA_STADIUM_PROFILE) || defined(VITA_STADIUM_BENCHMARK)
#ifdef MATCH_PROFILE
    if (!writing) match_metric(ProfileItems, sceKernelGetProcessTimeWide() - object_start);
#endif
    if (!writing) PASS_END(object_start, item_us);
#endif
    for (int i = 1; i <= player_count; ++i) {
        Fighter* fp = models[i].fighter;
        HSD_JObj* root = fp->x20A0_accessory;
        if (root) accessory_draws += draw_rigid(vita_live_archive((HSD_Joint*)root->id), root, projection);
        if (fp->kind == Ft_Kind_Kirby && fp->u.kb.hat.jobj && fp->x2225_b2) {
            // ftKb_UnkMtxFunc0 attaches the separate hat hierarchy to the head.
            extern unsigned vita_copy_nodes(HSD_Archive*);
            HSD_JObj* hat = fp->u.kb.hat.jobj;
            HSD_Joint* desc = (HSD_Joint*)hat->id;
            HSD_Archive* archive = vita_live_archive(desc);
            HSD_JObjCopyMtx(hat, HSD_JObjGetMtxPtr(fp->parts[6].joint));
            hat->flags |= JOBJ_USER_DEF_MTX | JOBJ_MTX_INDEP_PARENT | JOBJ_MTX_INDEP_SRT;
            HSD_JObjSetMtxDirty(hat);
            accessory_draws += draw_weighted(archive, hat, desc, vita_copy_nodes(archive), Ordinary);
        }
    }
#if defined(VITA_STADIUM_PROFILE) || defined(VITA_STADIUM_BENCHMARK)
    if (!writing) PASS_END(object_start, accessory_us);
#endif
    for (int link = HSD_GOBJ_PLINK_EFFECT_UNK0; link <= HSD_GOBJ_PLINK_EFFECT_UNK1; ++link) {
        for (HSD_GObj* g = HSD_GObjPLinkHead[link]; g; g = g->next) {
            if (g->obj_kind != HSD_GObj_JObjKind || !g->hsd_obj) continue;
            HSD_JObj* root = g->hsd_obj;
            extern unsigned vita_effect_nodes(HSD_Joint*);
            HSD_Joint* desc = (HSD_Joint*)root->id;
            HSD_Archive* archive = vita_live_archive(desc);
            unsigned nodes = vita_effect_nodes(desc);
            effect_draws += nodes ? draw_weighted(archive, root, desc, nodes, Ordinary) :
                                                     draw_attached(archive, root, projection, NULL,
                                                                   link == HSD_GOBJ_PLINK_EFFECT_UNK1 ? Knockout : Ordinary);
        }
    }
#if defined(VITA_STADIUM_PROFILE) || defined(VITA_STADIUM_BENCHMARK)
    if (!writing) PASS_END(object_start, effect_us);
#endif
#ifdef VITA_STADIUM_PREP
    if (prep.collecting) {
        accessory_draws = saved_accessories;
        effect_draws = saved_effects;
    }
#endif
}
#endif

static void scene(bool offscreen, float* minima)
{
#if defined(VITA_STADIUM_FAST) && defined(VITA_STADIUM_480_CHECK) && !defined(VITA_STADIUM_CLOAK)
    if (!writing && stage_info.grkind == Gr_Kind_BigBlue && (tune.aux & 67108864)) {
        unsigned tick = gmVs_GetSceneController()->state.frame_count;
        if (tick == 1500 || tick == 2100) blue_begin(tick);
    }
#endif
    BENCH_PHASE("ground");
    PASS_START(draw_start);
    SceGxmContext* ctx = begin_geometry();
#ifdef VITA_STADIUM_FAST
    ground_bound.pass = -1;
#endif
    if (normal_used) setup_lighting(false);
#ifdef VITA_STADIUM_BENCHMARK
    if (!writing && stage_info.grkind == Gr_Kind_Izumi)
        manual_times.fountain_setup += sceKernelGetProcessTimeWide() - draw_start;
#endif
#ifdef STOCK_CALLBACKS
    if (ground_count) {
        for (unsigned link = 0; !SKIPPED(SkipGround) && link <= HSD_GObjLibInitData.gx_link_max; ++link)
            draw_ground_link(HSD_GObjGXLinkHead[link], offscreen, false);
        if (stage_info.grkind == Gr_Kind_Last && !SKIPPED(SkipGround))
            draw_ground_link(HSD_GObjGXLinkHead[3], offscreen, true);
        // The translucent halos belong to the backdrop, but need the towers' depth first.
        if (stage_info.grkind == Gr_Kind_Izumi && !offscreen) {
#ifdef VITA_STADIUM_BENCHMARK
            PASS_START(halo_start);
#endif
            drawing_rings = true;
            draw_ground_link(HSD_GObjGXLinkHead[3], false, false);
            drawing_rings = false;
#ifdef VITA_STADIUM_BENCHMARK
            if (!writing) PASS_END(halo_start, fountain_halo);
#endif
        }
    } else
#endif
        draw_model(&models[0], offscreen, NULL);
#if defined(VITA_STADIUM_FAST) && defined(VITA_STADIUM_480_CHECK) && !defined(VITA_STADIUM_CLOAK)
    if (blue_replay) blue_measure();
#endif
#ifdef MANUAL_VS_HARDWARE
#ifdef MATCH_PROFILE
    if (!writing) match_metric(ProfileGround, sceKernelGetProcessTimeWide() - draw_start);
#endif
    if (!writing) PASS_END(draw_start, ground);
#ifdef VITA_STADIUM_FAST
    else PASS_END(draw_start, f_ground);
#endif
#endif
    if (cloak_capture) return;
    AUDIO_PUMP();
    BENCH_PHASE("fighters");
#ifdef VITA_STADIUM_FAST
    join_early();
#endif
    if (player_count && models[1].live) setup_lighting(true);
#ifdef MANUAL_VS_HARDWARE
    if (fighter_work.early && !reuse_zoom && !minima && light_count == fighter_work.light_total &&
        !memcmp(points, fighter_work.lights, light_count * sizeof(points[0])) &&
        !memcmp(&ambient, &fighter_work.ambient, sizeof(ambient)))
        fighter_work.ready = true;
    bool queued = !fighter_work.early && previous_target && player_count == 2 && !minima &&
#ifdef VITA_STADIUM_FAST
                  !(tune.cached & 512) &&
#endif
                  visible_fighter(&models[1]) && queue_fighter(&models[2]);
#endif
    for (int i = 1; i <= player_count; ++i) {
#ifdef MANUAL_VS_HARDWARE
        if (queued && i == 2) {
            join_fighter();
            fighter_work.ready = true;
        }
#endif
        if (visible_fighter(&models[i]) && !SKIPPED(SkipFighters))
            draw_model(&models[i], offscreen, minima ? &minima[i-1] : NULL);
    }
#ifdef MANUAL_VS_HARDWARE
    fighter_work.ready = false;
#endif
#ifdef STOCK_CALLBACKS
    if (!writing) PASS_END(draw_start, fighters);
#ifdef VITA_STADIUM_FAST
    else PASS_END(draw_start, f_fighters);
#endif
    AUDIO_PUMP();
    BENCH_PHASE("objects");
    if (models[1].live && !SKIPPED(SkipObjects)) draw_live_objects();
    if (ground_count && stage_info.grkind == Gr_Kind_TMario && !SKIPPED(SkipGround)) {
#ifdef VITA_STADIUM_FAST
        ground_bound.pass = -1;
#endif
        setup_lighting(false);
        sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_LESS_EQUAL);
        sceGxmSetBackDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_LESS_EQUAL);
        drawing_target_water = true;
        draw_ground_link(HSD_GObjGXLinkHead[3], offscreen, true);
        drawing_target_water = false;
    }
    if (!writing) PASS_END(draw_start, objects);
#ifdef VITA_STADIUM_FAST
    else PASS_END(draw_start, f_objects);
#endif
#endif
    AUDIO_PUMP();
    BENCH_PHASE("particles");
#ifdef VITA_STADIUM_FAST
    // Zach's call: Fountain's 80x60 water mirror goes without particles (tune cached bit 8192).
    const bool plain_mirror = offscreen && stage_info.grkind == Gr_Kind_Izumi && (tune.cached & 8192);
#else
    const bool plain_mirror = false;
#endif
    if (!plain_mirror && !SKIPPED(SkipParticles) &&
        (hsd_804D0908[0] || hsd_804D0908[1] || hsd_804D0908[2])) particles(ctx);
#ifdef STOCK_CALLBACKS
    // Camera pass 3 draws Great Bay's non-depth-writing sea over submerged geometry.
    if (ground_count && stage_info.grkind == Gr_Kind_GreatBay && !SKIPPED(SkipGround)) {
#ifdef VITA_STADIUM_FAST
        ground_bound.pass = -1;
#endif
        sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_LESS_EQUAL);
        sceGxmSetBackDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_LESS_EQUAL);
        draw_ground_link(HSD_GObjGXLinkHead[3], offscreen, true);
    }
#endif
#ifdef MANUAL_VS_HARDWARE
    if (!writing) PASS_END(draw_start, particles);
#ifdef VITA_STADIUM_FAST
    else PASS_END(draw_start, f_particles);
#endif
#endif
    sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS);
    sceGxmSetBackDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS);
}

// Keep the display, offscreen cameras and world in separate vertex ranges.
enum { StadiumDisplayBytes = 1024 * 1024 };
static unsigned stadium_camera_bytes;
static unsigned portrait_bytes;
#ifdef VITA_TRACE_MATCH
unsigned trace_camera_bytes, trace_world_bytes, trace_display_bytes;
#endif

#ifdef STOCK_CALLBACKS
static vita2d_texture* stage_target(vita2d_texture** target, HSD_ImageDesc* desc)
{
    if (!*target) {
        *target = vita2d_create_empty_texture_rendertarget(desc->width, desc->height,
                                                          SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR);
        CHECK(*target);
        // Vita2D allocates eight-pixel rows but initializes the surface with
        // the unpadded width. The linear sampler always reads the padded pitch.
        unsigned pitch = vita2d_texture_get_stride(*target) / 4;
        if (pitch != desc->width) {
            CHECK(!sceGxmColorSurfaceInit(&(*target)->gxm_sfc, SCE_GXM_COLOR_FORMAT_A8B8G8R8,
                SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, desc->width, desc->height, pitch,
                vita2d_texture_get_datap(*target)));
        }
        vita2d_texture_set_filters(*target, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
    }
    CHECK(vita2d_texture_get_width(*target) == desc->width &&
          vita2d_texture_get_height(*target) == desc->height);
    return *target;
}

#ifdef VITA_STADIUM_FAST
// Piped match path: two frames may be on the GPU. Each frame parity owns half
// of the vertex pool, one fighter stream half and one world target, so a frame
// only has to wait for the frame before last.
static unsigned pipe_frame, pipe_cameras;
static SceGxmNotification pipe_done[2];
static bool pipe_sent[2];

static bool camera_flight;

// Bit 4 pipes Stadium, which draws its world to a target. Bit 16 also pipes
// stages that draw straight to the display.
static bool piped(void)
{
    // Venom's fog stream exceeds a half-bank. Fence each frame before
    // reusing the full vertex pool instead of overlapping two frames.
    if (ground_count && stage_info.grkind == Gr_Kind_Venom &&
        !((tune.aux & 4096) && (tune.cached & 64))) return false;
    return (tune.cached & 4) && manual_vs && menu_active != ResultsPanel &&
           (previous_target || ((tune.cached & 16) && ground_count && player_count));
}

static void pipe_retire(void)
{
    unsigned slot = pipe_frame & 1;
    if (!pipe_sent[slot]) return;
    PASS_START(wait);
    CHECK(!sceGxmNotificationWait(&pipe_done[slot]));
#ifdef MATCH_PROFILE
    match_metric(ProfileFence, sceKernelGetProcessTimeWide() - wait);
#endif
    PASS_END(wait, slot_wait);
    pipe_sent[slot] = false;
}

static void pipe_reset(void)
{
    if (pipe_sent[0] || pipe_sent[1]) vita2d_wait_rendering_done();
    pipe_sent[0] = pipe_sent[1] = false;
}
#endif

int stadium_pipe_display(void)
{
#ifdef VITA_STADIUM_FAST
    if (piped() && !previous_target)
        return pipe_cameras ? SCE_GXM_SCENE_VERTEX_WAIT_FOR_DEPENDENCY : 0;
#endif
    return -1;
}

void stadium_pool_begin(void)
{
    vita2d_pool_reset();
#ifdef VITA_STADIUM_FAST
    if (piped() && (pipe_frame & 1))
        CHECK(vita2d_pool_malloc((vita2d_pool_free_space() / 2) & ~15u));
    stage_stats.capacity = vita2d_pool_free_space();
#endif
}

static void begin_stage_target(vita2d_texture* target, unsigned clear)
{
    retire_stadium_frame();
    CHECK(!writing);
    stadium_sparks = NULL;
    writing = target;
    stadium_pool_begin();
#ifdef VITA_STADIUM_FAST
    // Nothing waits for a piped camera pass. The GPU orders it before the world scene.
    // Only passes whose vertices a later pass of this frame keeps may stay in
    // flight: every Stadium camera, and the Fountain mirror.
    camera_flight = piped() && (previous_target ||
                                (stage_info.grkind == Gr_Kind_Izumi && target == live_target));
    vita2d_start_drawing_advanced(target, camera_flight ? SCE_GXM_SCENE_FRAGMENT_SET_DEPENDENCY : 0);
    if (camera_flight) {
        // Earlier cameras of this frame are still in flight: keep their vertices.
        if (previous_target && stadium_camera_bytes) CHECK(vita2d_pool_malloc(stadium_camera_bytes));
        ++pipe_cameras;
    }
#else
    vita2d_start_drawing_advanced(target, 0);
#endif
    if (target == cloak_target && mirror_bytes) CHECK(vita2d_pool_malloc(mirror_bytes));
    if (previous_target) CHECK(vita2d_pool_malloc(StadiumDisplayBytes));
    if (stage_info.grkind == Gr_Kind_Izumi && target == live_target)
        CHECK(vita2d_pool_malloc(StadiumDisplayBytes));
    if (menu_active == ResultsPanel) CHECK(vita2d_pool_malloc(portrait_bytes));
    vita2d_set_clear_color(clear);
    vita2d_clear_screen();
}

static void end_stage_target(void)
{
    vita2d_end_drawing();
    // Portrait targets and their vertex ranges are distinct. Fence the group
    // once in results_prepare before the panel samples any of them.
    PASS_START(camera_gpu);
#ifdef VITA_STADIUM_FAST
    if (menu_active != ResultsPanel && !camera_flight) vita2d_wait_rendering_done();
    camera_flight = false;
    PASS_END(camera_gpu, gpu_cam);
#else
    if (menu_active != ResultsPanel) vita2d_wait_rendering_done();
#endif
    unsigned remaining = vita2d_pool_free_space();
    stadium_pool_begin();
    if (stage_info.grkind == Gr_Kind_Izumi &&
        (writing == live_target || (writing == cloak_target && cloak_star_batch)))
        mirror_bytes = vita2d_pool_free_space() - remaining;
    if (previous_target) {
        unsigned used = vita2d_pool_free_space() - remaining - StadiumDisplayBytes;
        if (used > stadium_camera_bytes) stadium_camera_bytes = used;
    }
    if (menu_active == ResultsPanel) portrait_bytes = vita2d_pool_free_space() - remaining;
    writing = NULL;
    GXColor clear = Camera_GetBackgroundColor();
    vita2d_set_clear_color(RGBA8(clear.r, clear.g, clear.b, 255));
}

void stock_magnify(int slot, HSD_CObj* camera, HSD_GObj* fighter, HSD_ImageDesc* desc, GXColor clear)
{
    CHECK((unsigned)slot < COUNT(magnified) && desc->width == 64 && desc->height == 64);
    int i = 1;
    while (i <= player_count && models[i].fighter != fighter->user_data) ++i;
    CHECK(i <= player_count);
    magnified_desc[slot] = desc;
    float saved[16];
    memcpy(saved, projection, sizeof(saved));
    ortho_view(projection, camera, 1);
    begin_stage_target(stage_target(&magnified[slot], desc), RGBA8(clear.r, clear.g, clear.b, clear.a));
    begin_geometry();
    setup_lighting(true);
    draw_model(&models[i], false, NULL);
    end_stage_target();
    memcpy(projection, saved, sizeof(saved));
}

static void capture_cloak(bool mirror, unsigned clear)
{
    cloak_ready = false;
    cloak_star_batch = NULL;
    for (int i = 1; i <= player_count; ++i) {
        Fighter* fp = models[i].fighter;
        if (!models[i].live || fp->is_sleeping || !fp->x2226_b5) continue;
        HSD_ImageDesc desc = {.width = 320, .height = 240};
        begin_stage_target(stage_target(&cloak_target, &desc), clear);
        cloak_capture = true;
        scene(mirror, NULL);
        cloak_capture = false;
        end_stage_target();
        cloak_ready = true;
        break;
    }
}

void stock_reflection(HSD_CObj* camera, HSD_ImageDesc* desc)
{
    CHECK(desc == live_image);
    Mtx view;
    HSD_CObjGetViewingMtx(camera, view);
    project_view(reflected, view, HSD_CObjGetFov(camera), HSD_CObjGetAspect(camera),
                 HSD_CObjGetNear(camera), HSD_CObjGetFar(camera));
    C_MTXCopy(view, mirror_view);
    // Attachments and particle billboards use the current camera, unlike the
    // fighter and ground batches which select the reflection matrix directly.
    float saved[16], billboard[16];
    Mtx saved_view;
    memcpy(saved, projection, sizeof(saved));
    memcpy(billboard, view_projection, sizeof(billboard));
    C_MTXCopy(camera_view, saved_view);
    project_view(projection, view, HSD_CObjGetFov(camera), HSD_CObjGetAspect(camera),
                 HSD_CObjGetNear(camera), HSD_CObjGetFar(camera));
    capture_cloak(true, RGBA8(255,255,255,255));
    // The original RGB565 mirror has no alpha. GXM preserves the target's clear alpha.
    begin_stage_target(stage_target(&live_target, desc), RGBA8(255,255,255,255));
    memset(zoom_geometry, 0, sizeof(zoom_geometry));
    preparing_zoom = true;
    scene(true, NULL);
    end_stage_target();
    memcpy(projection, saved, sizeof(saved));
    memcpy(view_projection, billboard, sizeof(billboard));
    C_MTXCopy(saved_view, camera_view);
    preparing_zoom = false;
    cloak_ready = false;
}

bool stock_text_pass;

void stock_stadium_text(HSD_GObj* g, HSD_ImageDesc* desc)
{
    CHECK(desc->width == 250 && desc->height == 160);
    begin_stage_target(stage_target(&stadium_text, desc), RGBA8(0,0,0,1));
    CHECK(HSD_CObjSetCurrent(g->hsd_obj));
    stock_text_pass = true;
    HSD_GObj_80390ED0(g, 7);
    notice_flush_text();
    stock_text_pass = false;
    HSD_CObjEndCurrent();
    end_stage_target();
    stadium_feed = stadium_text;
    previous_ready = true;
}

static void crop_projection(float* matrix, float x, float y, float w, float h)
{
    for (unsigned i = 0; i < 16; i += 4) {
        matrix[i] = (640 * matrix[i] + (640 - 2*x - w) * matrix[i+3]) / w;
        matrix[i+1] = (480 * matrix[i+1] + (2*y + h - 480) * matrix[i+3]) / h;
    }
}

static struct {
    HSD_ImageDesc* image;
    vita2d_texture* target;
} portraits[8];
static DisplayModel* result_models[4];
static unsigned portrait_clear;
extern ResultsData lbl_8046DBE8;

void results_prepare(void)
{
    PASS_START(portrait_start);
    // Preserve every portrait's vertices through the panel draw. Leave the
    // low end of the pool for the full-screen winner and HUD.
    portrait_bytes = ResultPanelBytes;
    ResultsData* data = &lbl_8046DBE8;
    if (!player_count) {
        HSD_GObj* fighters[4];
        int count = 0;
        for (int i = 0; i < 4; ++i) {
            if (data->x94->player_standings[i].pkind == Gm_PKind_NA) continue;
            CHECK(data->player_data[i].fighter_gobj && data->player_data[i].camera);
            fighters[count++] = data->player_data[i].fighter_gobj;
            result_models[i] = &models[count];
        }
        CHECK(count && !used);
        prepare_fighters(fighters, count, true);
    }
    setup_lighting(true);
    // The portrait and winner use the same pose and lights in this frame.
    // Only reuse world-space batches; view-dependent materials are rebuilt.
    memset(zoom_geometry, 0, sizeof(zoom_geometry));
    preparing_zoom = true;
    reuse_zoom = true;
    for (int i = 0; i < 4; ++i) {
        if (!result_models[i]) continue;
        fighter_pose(result_models[i]);
        HSD_GObj* camera = data->player_data[i].camera;
        camera->render_cb(camera, 0);
    }
    preparing_zoom = false;
    reuse_zoom = false;
    PASS_END(portrait_start, feed);
    if (portrait_bytes > ResultPanelBytes) vita2d_wait_rendering_done();
    PASS_END(portrait_start, world_wait);
}

void results_background(GXColor color)
{
    portrait_clear = RGBA8(color.r, color.g, color.b, color.a);
}

static void result_view(HSD_CObj* camera, HSD_ImageDesc* crop, int x, int y)
{
    Mtx view;
    HSD_CObjGetViewingMtx(camera, view);
    project_view(projection, view, HSD_CObjGetFov(camera), HSD_CObjGetAspect(camera),
                 HSD_CObjGetNear(camera), HSD_CObjGetFar(camera));
    if (crop) crop_projection(projection, x, y, crop->width, crop->height);
    else for (int i = 0; i < 16; i += 4) projection[i] *= PanelHalfWidth / 480.f;
}

#ifdef VITA_ONE_PLAYER
void adventure_ground(HSD_CObj* camera)
{
    result_view(camera, NULL, 0, 0);
    SceGxmContext* ctx = begin_geometry();
    ground_bound.pass = -1;
    if (normal_used) setup_lighting_from(Ground_801C498C());
    for (unsigned link = 0; link <= 7; ++link)
        draw_ground_link(HSD_GObjGXLinkHead[link], false, false);
    sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS);
    sceGxmSetBackDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS);
}
#endif

static void result_model(HSD_GObj* gobj, intptr_t pass, unsigned nodes)
{
    HSD_JObj* root = gobj->hsd_obj;
    CHECK(root && pass >= 0 && pass <= 2);
#ifdef VITA_REGULAR_ENDING
    // gm_801A9094 parents each collected trophy and its stand to a scale node.
    if (!root->id && menu_active == ClassicPanel && !nodes) {
        CHECK(!root->u.dobj && !root->next && root->child && root->child->next);
        HSD_JObjSetupMatrix(root);
        root = root->child;
    }
#endif
    result_view(HSD_CObjGetCurrent(), NULL, 0, 0);
    SceGxmContext* ctx = begin_geometry();
    HSD_Joint* desc = (HSD_Joint*)root->id;
    HSD_Archive* archive = vita_live_archive(desc);
#ifdef VITA_REGULAR_ENDING
    if (menu_active == ClassicPanel && vita_ending_model(archive)) setup_lighting(false);
#endif
    if (nodes) draw_weighted(archive, root, desc, nodes, ResultOpaque + pass);
    else draw_attached(archive, root, projection, NULL, ResultOpaque + pass);
    sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS);
    sceGxmSetBackDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS);
}

void results_effect(HSD_GObj* gobj, intptr_t pass)
{
    result_model(gobj, pass, 0);
}

#ifdef VITA_REGULAR_ENDING
void classic_staff_draw(HSD_GObj* gobj, intptr_t pass)
{
    result_model(gobj, pass, 30);
}
#endif

extern HSD_Particle* particleSort(s32, u8, HSD_Particle**, HSD_Particle**);

void camera_particles(unsigned links, unsigned pass)
{
    static u8 frame = 123;
    CHECK(menu_active == ResultsPanel || (drawing_hud && links == (1u << 1)));
    if (!pass) {
        frame = frame == 255 ? 1 : frame + 1;
        return;
    }
    SparkImage* cache = NULL;
    SceGxmContext* ctx = NULL;
    float saved_projection[16];
    Mtx saved_view;
    for (int i = 0; i < 3; ++i) {
        if (!(links & (1u << i))) continue;
        HSD_Particle *edge, *translucent;
        particleSort(i, frame, &edge, &translucent);
        HSD_Particle* first = pass == 1 ? edge : translucent;
        HSD_Particle* end = pass == 1 ? translucent : NULL;
        if (first == end) continue;
        if (!ctx) {
            if (drawing_hud) {
                memcpy(saved_projection, projection, sizeof(saved_projection));
                C_MTXCopy(camera_view, saved_view);
                memcpy(projection, hud.projection, sizeof(saved_projection));
                HSD_CObjGetViewingMtx(HSD_CObjGetCurrent(), camera_view);
            } else {
                result_view(HSD_CObjGetCurrent(), NULL, 0, 0);
            }
            ctx = begin_geometry();
            if (pass == 2) {
                sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_DISABLED);
                sceGxmSetBackDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_DISABLED);
            }
        }
        particle_link(ctx, first, end, &cache);
    }
    if (ctx) {
        if (drawing_hud) {
            memcpy(projection, saved_projection, sizeof(saved_projection));
            C_MTXCopy(saved_view, camera_view);
        }
        sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_ENABLED);
        sceGxmSetBackDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_ENABLED);
        sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS);
        sceGxmSetBackDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS);
    }
}

static void result_fighter(HSD_CObj* camera, int slot, HSD_ImageDesc* crop, int x, int y)
{
    Fighter* fp = result_models[slot]->fighter;
    // ftDrawCommon_800805C8 tests the low bit of the original packed display byte.
    if (menu_active != ClassicPanel && (fp->is_sleeping || !(fp->x21FC_flag.byte & 1) ||
        !ftLib_UpdateScreenVisibility(lbl_8046DBE8.player_data[slot].fighter_gobj))) return;
    result_view(camera, crop, x, y);
    SceGxmContext* ctx = begin_geometry();
    if (!fp->invisible && !fp->x221E_b5) {
        bool alternate = fp->is_metal || fp->x2226_b5 || fp->x2227_b3;
        ftParts_800750C8(fp, 1, false);
        ftParts_800750C8(fp, 4, false);
        ftParts_800750C8(fp, 2, alternate);
        ftParts_800750C8(fp, 0, !alternate);
        draw_model(result_models[slot], false, NULL);
    }
    HSD_JObj* accessory = fp->x20A0_accessory;
    if (accessory) draw_rigid(vita_live_archive((HSD_Joint*)accessory->id), accessory, projection);
    sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS);
    sceGxmSetBackDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS);
}

#ifdef VITA_CLASSIC_FIRST_MATCH
void classic_pose(int count)
{
    CHECK(count > 0 && count <= 4);
    if (!player_count) {
#ifdef VITA_STADIUM_FAST
        // The intro builds fighters without going through stage renderer selection.
        tune.cached |= 512;
#endif
        HSD_GObj* fighters[4];
        for (int i = 0; i < count; ++i) {
            fighters[i] = Player_GetEntity(i);
            CHECK(fighters[i]);
            result_models[i] = &models[i + 1];
        }
        prepare_fighters(fighters, count, true);
    }
    CHECK(player_count == count);
    setup_lighting(true);
    for (int i = 0; i < count; ++i) {
        AUDIO_PUMP();
        fighter_pose(result_models[i]);
    }
}

void classic_capture(HSD_CObj* camera, int slot, HSD_ImageDesc* image)
{
    CHECK(slot > 0 && slot < player_count && !portraits[slot].image);
    portraits[slot].image = image;
    // Keep the coverage in alpha. Each costume owns a separate target until
    // the intro retires; the ten sprites only borrow these three textures.
    begin_stage_target(stage_target(&portraits[slot].target, image), 0);
    result_fighter(camera, slot, image, 130, 0);
    end_stage_target();
    AUDIO_PUMP();
}

enum { ClassicTop = 128, ClassicBottom = 352 };

#ifdef VITA_CLASSIC_SMOKE
unsigned classic_tiles_drawn;

#endif

void classic_draw(HSD_CObj* camera, bool team)
{
#ifdef VITA_CLASSIC_SMOKE
    classic_tiles_drawn = 0;
#endif
    for (int i = 0; i < (team ? 1 : player_count); ++i) {
        AUDIO_PUMP();
        result_fighter(camera, i, NULL, 0, 0);
    }
    // Matte the world and portraits before link 12 draws the route, slash and names.
    float top = ClassicTop * (544.f / 480), bottom = ClassicBottom * (544.f / 480);
    vita2d_draw_rectangle(0, 0, 960, top, RGBA8(0, 0, 0, 255));
    vita2d_draw_rectangle(0, bottom, 960, 544 - bottom, RGBA8(0, 0, 0, 255));
}

void classic_tile(HSD_SObj* sprite)
{
    if (sprite->x40 & 1) return;
    CHECK(sprite->x0 && (sprite->x40 & 4));
    float sx = PanelHalfWidth / 320.f, sy = 544.f / 480.f;
    float x = sprite->x10, y = sprite->x14;
    HSD_ImageDesc* image = sprite->x0;
    float w = fminf(image->width * sprite->x1C, 640 - x);
    float top = fmaxf(y, ClassicTop);
    float bottom = fminf(y + image->height * sprite->x20, ClassicBottom);
    if (w <= 0 || bottom <= top) return;
#ifdef VITA_CLASSIC_SMOKE
    ++classic_tiles_drawn;
#endif
    vita2d_draw_texture_part_scale(results_texture(image),
                                  480 - PanelHalfWidth + x * sx, top * sy,
                                  0, (top - y) / sprite->x20, w / sprite->x1C,
                                  (bottom - top) / sprite->x20,
                                  sx * sprite->x1C, sy * sprite->x20);
}
#endif

void results_winner(HSD_CObj* camera, int slot)
{
    PASS_START(winner_start);
    reuse_zoom = true;
    result_fighter(camera, slot, NULL, 0, 0);
    reuse_zoom = false;
    PASS_END(winner_start, fighters);
}

void results_capture(int slot, HSD_ImageDesc* desc, int x, int y)
{
    CHECK(desc->format == GX_TF_RGB5A3 && x >= 0 && y >= 0 &&
          x + desc->width <= 640 && y + desc->height <= 480);
    unsigned i = slot * 2;
    if (portraits[i].image && portraits[i].image != desc) ++i;
    CHECK(!portraits[i].image || portraits[i].image == desc);
    portraits[i].image = desc;
    vita2d_texture* target = stage_target(&portraits[i].target, desc);
    // GmRst uses TEX_ALPHAMAP_NONE. Destination alpha is scratch for GXM masks.
    CHECK(!sceGxmTextureSetFormat(&target->gxm_tex, SCE_GXM_TEXTURE_FORMAT_X8U8U8U8_1BGR));
    begin_stage_target(target, portrait_clear);
    result_fighter(HSD_CObjGetCurrent(), slot, desc, x, y);
    end_stage_target();
}

vita2d_texture* results_texture(HSD_ImageDesc* desc)
{
    for (unsigned i = 0; i < COUNT(portraits); ++i)
        if (portraits[i].image == desc) return portraits[i].target;
    OSPanic(__FILE__, __LINE__, "unbound result image");
}

#ifdef VITA_TRACE_MATCH
unsigned trace_zoom_count, trace_zoom_us, trace_world_us;
#endif

void stock_stadium_scene(HSD_ImageDesc* desc, u16 x, u16 y)
{
    bool zoom = desc->width == 124 && desc->height == 80;
    CHECK(zoom || (desc->width == 640 && desc->height == 406));
    CHECK(x + desc->width <= 640 && y + desc->height <= 480);
    if (!zoom) {
        // Reuse the completed world pass rather than resetting its pool to draw it twice.
        stadium_feed = previous_ready ? previous_target : NULL;
        return;
    }
    vita2d_texture** next = &stadium_zoom_next;
#ifdef VITA_TRACE_MATCH
    uint64_t zoom_start = sceKernelGetProcessTimeWide();
#endif
    vita2d_texture** last = &stadium_zoom;
    float saved[16], billboard[16];
    memcpy(saved, projection, sizeof(saved));
    memcpy(billboard, view_projection, sizeof(billboard));
    // The main Stadium target is composited to the screen. The monitor's
    // independent fighter crop instead uses the original 640-wide projection.
    if (manual_vs && player_count) {
        for (int i = 0; i < 16; i += 4) {
            projection[i] *= screen_scale;
            view_projection[i] *= screen_scale;
        }
    }
    crop_projection(projection, x, y, desc->width, desc->height);
    crop_projection(view_projection, x, y, desc->width, desc->height);
    GXColor clear = Camera_GetBackgroundColor();
    begin_stage_target(stage_target(next, desc), RGBA8(clear.r, clear.g, clear.b, 255));
    // Only the projection changes. The world pass reserves this camera's
    // pool range, so its skinned and lit vertices survive until submission.
    preparing_zoom = true;
    memset(zoom_geometry, 0, sizeof(zoom_geometry));
    scene(true, NULL);
    preparing_zoom = false;
    end_stage_target();
    memcpy(projection, saved, sizeof(saved));
    memcpy(view_projection, billboard, sizeof(billboard));
    stadium_feed = *next;
    *next = *last;
    *last = stadium_feed;
#ifdef VITA_TRACE_MATCH
    ++trace_zoom_count;
    trace_zoom_us += sceKernelGetProcessTimeWide() - zoom_start;
#endif
    previous_ready = true;
}

static void stage_cameras(void)
{
    HSD_GObj* saved = HSD_GObj_804D7818;
    if (stage_info.grkind == Gr_Kind_PStadium) {
        HSD_GObj* display = Ground_GetMapGObj(1);
        CHECK(display && display->user_data);
        Ground* gp = display->user_data;
        int mode = gp->u.display.xE4;
        HSD_GObj* g = mode == 7 ? gp->u.display.xD8 : mode == 8 ? gp->u.display.xDC :
                       gp->u.display.xD4;
        CHECK(g && g->render_cb);
        HSD_GObj_804D7818 = g;
        g->render_cb(g, 0);
    } else if (stage_info.grkind == Gr_Kind_Izumi) {
        HSD_GObj* field = Ground_GetMapGObj(3);
        CHECK(field && field->user_data);
        HSD_GObj* g = ((Ground*)field->user_data)->u.izumi.xC8;
        CHECK(g && g->render_cb);
        HSD_GObj_804D7818 = g;
        g->render_cb(g, 0);
    }
    HSD_GObj_804D7818 = saved;
}
#endif

#if defined(VITA_STADIUM_BURST) || defined(VITA_STADIUM_480_CHECK)
void* stadium_world_pixels(void)
{
#ifdef VITA_STADIUM_FAST
    if (!previous_target) return NULL;
#endif
    CHECK(previous_ready && previous_target &&
          vita2d_texture_get_width(previous_target) == StadiumWidth &&
          vita2d_texture_get_height(previous_target) == StadiumHeight &&
          vita2d_texture_get_stride(previous_target) == StadiumWidth * 4);
    return vita2d_texture_get_datap(previous_target);
}
#endif

static void stadium_composite(void)
{
    static const float identity[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    static const vita2d_texture_vertex quad[] = {
        {-1,1,0,0,0}, {1,1,0,1,0}, {-1,-1,0,0,1},
        {-1,-1,0,0,1}, {1,1,0,1,0}, {1,-1,0,1,1}
    };
    void* out = vita2d_pool_memalign(sizeof(quad), 16);
    CHECK(out);
    memcpy(out, quad, sizeof(quad));
    demo_submit(identity, out, COUNT(quad), live_target, (GXColor){255,255,255,255}, false, true);
}

#ifdef VITA_STADIUM_PREP
static void prepare_independent(void)
{
    PASS_START(start);
    ++manual_times.prep_frames;
    prep.collecting = true;
    prep.vertex_count = prep.stage_count = 0;
    for (unsigned link = 0; link <= HSD_GObjLibInitData.gx_link_max; ++link)
        draw_ground_link(HSD_GObjGXLinkHead[link], true, false);
    draw_live_objects();
    prep.collecting = false;
    PASS_END(start, prep_us);
}
#endif

static void present_scene(uint64_t frame_start, float* minima)
{
#ifdef VITA_STADIUM_FAST
    const bool pipe = piped();
    ++present_serial;
    ground_dump = (tune.aux & 4) && manual_vs && ground_count && (present_serial == 200 || present_serial == 700);
    // Before the fighter helpers reuse the stream half of the frame before last.
    if (pipe) pipe_retire();
#endif
    // Cameras, world and HUD share one pool even when the color targets alternate.
    BENCH_PHASE("slot");
#ifdef MANUAL_VS_HARDWARE
    // The previous frame still owns the pool. Both CPUs can work on the
    // current pose in a separate stream until the first camera needs the pool.
#ifdef VITA_STADIUM_FAST
    if ((tune.cpu3 & 8) && player_count >= 2 && player_count <= 4 && (previous_target || pipe) &&
        stadium_frame_pending() && !minima && models[1].live && models[2].live)
        prepare_before_fence();
    else
#endif
    if (previous_target && stadium_frame_pending() && !minima && player_count == 2 &&
        models[1].live && models[2].live &&
#if defined(VITA_CLOAK_CONTROL) || defined(VITA_CLOAK_REFRACT)
        can_prepare(&models[1]) && can_prepare(&models[2]))
#else
        (can_prepare(&models[1]) || can_prepare(&models[2])))
#endif
        prepare_before_fence();
#endif
#ifdef VITA_STADIUM_PREP
    bool eligible = previous_target && stadium_frame_pending() && !minima &&
                    ground_count && models[1].live && stage_info.grkind == Gr_Kind_PStadium;
    if (eligible && VITA_STADIUM_PREP) prepare_independent();
#endif
    AUDIO_PUMP();
#ifdef VITA_STADIUM_FAST
    if (pipe) release_stadium_frame();
    else
#endif
    retire_stadium_frame();
    AUDIO_PUMP();
#ifdef VITA_STADIUM_PREP
    if (eligible && !VITA_STADIUM_PREP) prepare_independent();
#endif
    if (previous_target) ++ground_frame;
    BENCH_PHASE("cameras");
    PASS_START(feed_start);
    unsigned world_free = 0;
    mirror_bytes = 0;
    cloak_ready = false;
    stadium_sparks = NULL;
#ifdef STOCK_CALLBACKS
    stadium_camera_bytes = 0;
#ifdef VITA_STADIUM_FAST
    pipe_cameras = 0;
#endif
    if (hud.archive) {
        HSD_GObj* saved = HSD_GObj_804D7818;
        for (HSD_GObj* g = HSD_GObjGXLinkHead[HSD_GObjLibInitData.gx_link_max + 1]; g; g = g->next_gx) {
            if (g->render_cb != ifMagnify_802FBBDC) continue;
            HSD_GObj_804D7818 = g;
            // Offscreen cameras run before notice_begin resets the previous HUD pass.
            notice_begin_hud_camera();
            g->render_cb(g, 0);
        }
        HSD_GObj_804D7818 = saved;
    }
#endif
    if (ground_count) {
        if (previous_target) stadium_feed = previous_ready ? previous_target : NULL;
#if defined(VITA_STADIUM_FAST) && defined(STOCK_CALLBACKS)
        if (stage_info.grkind == Gr_Kind_Izumi) {
            memset(mirror_items, 0, sizeof(mirror_items));
            memset(mirror_pose, 0, sizeof(mirror_pose));
            mirror_used = 0;
        }
#endif
        notice_begin_hud_camera();
        stage_cameras();
#ifdef STOCK_CALLBACKS
        GXColor c = Camera_GetBackgroundColor();
        capture_cloak(false, RGBA8(c.r,c.g,c.b,255));
#endif
    }
    PASS_END(feed_start, feed);
    if (live_target && (previous_target || !ground_count)) {
#ifdef VITA_TRACE_MATCH
        uint64_t world_start = sceKernelGetProcessTimeWide();
#endif
        stadium_pool_begin();
#ifdef VITA_STADIUM_FAST
        vita2d_start_drawing_advanced(live_target, !previous_target ? 0 : SCE_GXM_SCENE_FRAGMENT_SET_DEPENDENCY |
                                     (pipe && pipe_cameras ? SCE_GXM_SCENE_VERTEX_WAIT_FOR_DEPENDENCY : 0));
#else
        vita2d_start_drawing_advanced(live_target, previous_target ?
                                     SCE_GXM_SCENE_FRAGMENT_SET_DEPENDENCY : 0);
#endif
        if (previous_target) {
#ifdef VITA_STADIUM_480
            unsigned w = vita2d_texture_get_width(live_target);
            unsigned h = vita2d_texture_get_height(live_target);
            CHECK(w == StadiumWidth && h == StadiumHeight &&
                  vita2d_texture_get_stride(live_target) == w * 4 &&
                  sceGxmTextureGetMagFilter(&live_target->gxm_tex) == SCE_GXM_TEXTURE_FILTER_LINEAR);
            manual_times.world_width = w;
            manual_times.world_height = h;
            // Retain the final display aspect in the camera projection.
            float x = w * .5f, y = h * .5f;
            sceGxmSetViewport(vita2d_get_context(), x, x, y, -y, 0, 1);
#endif
            world_free = vita2d_pool_free_space() - StadiumDisplayBytes;
            CHECK(vita2d_pool_malloc(StadiumDisplayBytes + stadium_camera_bytes));
            reuse_zoom = stadium_zoom && stadium_feed == stadium_zoom;
        }
        vita2d_clear_screen();
        scene(true, previous_target ? minima : NULL);
        reuse_zoom = false;
#ifdef VITA_TRACE_MATCH
        if (previous_target) {
            trace_camera_bytes = stadium_camera_bytes;
            trace_world_bytes = world_free - stadium_camera_bytes - vita2d_pool_free_space();
        }
#endif
        vita2d_end_drawing();
#ifdef VITA_STADIUM_FAST
        if (tune.serial && previous_target) {
            PASS_START(world_gpu);
            vita2d_wait_rendering_done();
            PASS_END(world_gpu, gpu_world);
        }
#endif
        // Stadium's composite waits on the GPU. Keep the final display fence
        // before the next frame reuses the world and camera vertex ranges.
        if (!previous_target) {
            PASS_START(world_fence);
            vita2d_wait_rendering_done();
            PASS_END(world_fence, world_wait);
        }
#ifdef VITA_TRACE_MATCH
        trace_world_us += sceKernelGetProcessTimeWide() - world_start;
#endif
        if (!previous_target) vita2d_pool_reset();
    }
    if (previous_target) {
        AUDIO_PUMP();
        BENCH_PHASE("composite");
#ifdef VITA_STADIUM_480
        PASS_START(composite);
#endif
        notice_begin_after_world();
#ifdef VITA_STADIUM_480
        sceGxmSetViewport(vita2d_get_context(), 480, 480, 272, -272, 0, 1);
#endif
        stadium_composite();
#ifdef VITA_STADIUM_480
        PASS_END(composite, composite_us);
        ++manual_times.upscales;
#endif
    } else {
        notice_begin();
#ifdef VITA_STADIUM_FAST
        if (!pipe) stage_stats.capacity = vita2d_pool_free_space();
#endif
        // The clear uses the reserved prefix. Keep the mirror's world-space
        // vertices alive while the main camera submits them with its projection.
        if (mirror_bytes) {
            CHECK(vita2d_pool_malloc(mirror_bytes));
            reuse_zoom = true;
        }
        scene(false, minima);
        reuse_zoom = false;
    }
#ifdef STOCK_CALLBACKS
    PASS_START(hud_start);
#ifdef MANUAL_VS_HARDWARE
    fighter_work.early = false;
    fighter_work.cloaked = NULL;
#endif
    AUDIO_PUMP();
    BENCH_PHASE("hud");
    bool show_hud = hud.archive && !SKIPPED(SkipHud);
#if defined(VITA_STADIUM_FAST) && defined(VITA_STADIUM_480_CHECK)
    if (tune.aux & 33554432) show_hud = false;
#endif
    if (show_hud) draw_match_hud();
    if (manual_vs && player_count && gm_GetDbPauseFlag(1) &&
        gmVs_GetSceneController()->state.match_result == OUTCOME_NONE &&
        !gmVs_GetSceneController()->start.x3_6) {
        extern HSD_JObj* vita_pause_pose(HSD_Archive**);
        HSD_Archive* archive;
        HSD_JObj* root = vita_pause_pose(&archive);
        SceneDesc* scene = HSD_ArchiveGetPublicAddress(archive, "ScGamPause_scene_data");
        HSD_CameraDescPerspective* cam = (HSD_CameraDescPerspective*)scene->cameras[0].desc;
        float matrix[16];
        perspective(matrix, cam->eyepos->pos, cam->interest->pos, cam->fov, cam->aspect);
        if (!(root->flags & JOBJ_HIDDEN)) CHECK(draw_rigid(archive, root, matrix));
    }
#else
    if (hud.archive) {
        for (int slot = 0; slot < hud.count; ++slot) {
            int stocks = hud.stocks ? Player_GetStocks(hud.slots[slot]) : 0;
            if (hud.stocks && stocks <= 0) continue;
            if (!hud.stocks) continue;
            if (stocks > 5) stocks = 5;
            unsigned bytes = stocks * sizeof(hud.quads[slot][0]);
            void* data = vita2d_pool_memalign(bytes,16);
            CHECK(data);
            memcpy(data,hud.quads[slot],bytes);
            demo_submit(hud.projection,data,stocks*6,hud.image[slot],(GXColor){255,255,255,255},false,false);
        }
    }
#endif
#ifdef VITA_STADIUM_PREP
    prep.mesh_count = 0;
    if (prep.stage_count) {
        memset(prep.stage, 0, sizeof(prep.stage));
        prep.stage_count = 0;
    }
#endif
    CHECK(!draw_overlay(frame_start));
#ifdef STOCK_CALLBACKS
    PASS_END(hud_start, hud);
#endif
    if (previous_target) CHECK(vita2d_pool_free_space() >= world_free);
#ifdef VITA_STADIUM_FAST
    if ((tune.aux & 256) && ground_count && manual_vs) {
        unsigned used = stage_stats.capacity - vita2d_pool_free_space();
        bool peak = used > stage_stats.peak;
        if (peak) stage_stats.peak = used;
        if (present_serial % 60 == 0 || present_serial == 1 || peak) {
            char line[224];
            snprintf(line, sizeof(line), "STAGE_AB frame=%u peak=%u capacity=%u fog=%u eligible=%u rigid=%u outside=%u culled=%u clear_vertices=%u neon=%u split=%u",
                     present_serial, stage_stats.peak, stage_stats.capacity, stage_stats.fogged,
                     stage_stats.eligible, stage_stats.draws, stage_stats.outside, stage_stats.culled,
                     stage_stats.clear_vertices, stage_stats.neon_batches, stage_stats.split_batches);
            bench_note(line);
        }
    }
#endif
#ifdef VITA_TRACE_MATCH
    if (previous_target)
        trace_display_bytes = world_free + StadiumDisplayBytes - vita2d_pool_free_space();
#endif
#ifdef VITA_STADIUM_FAST
    if (pipe) {
        // Report when this frame's last scene has left the GPU.
        unsigned slot = pipe_frame & 1;
        pipe_done[slot].address = sceGxmGetNotificationRegion() + 32 + slot;
        pipe_done[slot].value = pipe_frame + 1;
        CHECK(!sceGxmEndScene(vita2d_get_context(), NULL, &pipe_done[slot]));
        pipe_sent[slot] = true;
    } else
#endif
    vita2d_end_drawing();
#ifdef VITA_STADIUM_FAST
    if (tune.serial && previous_target) {
        PASS_START(display_gpu);
        vita2d_wait_rendering_done();
        PASS_END(display_gpu, gpu_disp);
    }
#endif
    PASS_START(display_fence);
    AUDIO_PUMP();
    BENCH_PHASE("display");
#if defined(MANUAL_VS_HARDWARE) && !defined(VITA_STADIUM_BURST) && !defined(VITA_DEBUG_FRAME_DUMP) && !defined(VITA_TRACE_MATCH)
#ifdef VITA_STADIUM_FAST
    if (manual_vs && (previous_target || pipe)) defer_stadium_frame();
#else
    if (manual_vs && previous_target) defer_stadium_frame();
#endif
    else
#endif
        vita2d_wait_rendering_done();
    PASS_END(display_fence, finish);
    bool pipeline = previous_target || (ground_count && stage_info.grkind == Gr_Kind_Izumi);
#ifdef VITA_STADIUM_FAST
    // vita2d's display queue already limits how many swaps can be pending.
    if (pipe) ++pipe_frame;
    else
#endif
    if (pipeline) CHECK(!sceGxmDisplayQueueFinish());
    BENCH_PHASE("swap");
    vita2d_swap_buffers();
#ifdef VITA_STADIUM_FAST
    if (!pipeline && !pipe) CHECK(!sceGxmDisplayQueueFinish());
#else
    if (!pipeline) CHECK(!sceGxmDisplayQueueFinish());
#endif
    PASS_END(display_fence, swap);
#ifdef VITA_DEBUG_FRAME_DUMP
    if (previous_target) CHECK(!sceGxmDisplayQueueFinish());
#endif
    if (previous_target) {
        vita2d_texture* completed = live_target;
        live_target = previous_target;
        previous_target = completed;
        previous_ready = true;
    }
}

void demo_draw(uint64_t frame_start, float* minima)
{
    camera(NULL, player_count);
    if (player_count != 2)
        for (int i = 1; i <= player_count; ++i) fighter_pose(&models[i]);
    present_scene(frame_start, minima);
}

#ifdef STOCK_CALLBACKS
void stock_screen_position(Vec3 pos, int* x, int* y)
{
    const float* p = projection;
    float w = p[3]*pos.x + p[7]*pos.y + p[11]*pos.z + p[15];
    CHECK(w > 0);
    *x = 480 * (1 + (p[0]*pos.x + p[4]*pos.y + p[8]*pos.z + p[12]) / w);
    *y = 272 * (1 - (p[1]*pos.x + p[5]*pos.y + p[9]*pos.z + p[13]) / w);
}

Fighter* shield_hide;
void shield_control(Fighter* fp)
{
    shield_hide = fp;
    present_scene(sceKernelGetProcessTimeWide(), NULL);
    shield_hide = NULL;
}

void stock_entry_detail(uint64_t start)
{
    hide_ready = true;
    present_scene(start, NULL);
    hide_ready = false;
}

void stock_article_control(uint64_t start)
{
    hide_rigid_articles = true;
    present_scene(start, NULL);
    hide_rigid_articles = false;
}

static void release_surface_range(unsigned first);

void stock_team_roster(HSD_GObj** fighters, unsigned count)
{
    static unsigned first, vertex_base, normal_base, decal_base, basis_base;
    CHECK(count && count < COUNT(models));
    if (!player_count) {
        first = used;
        vertex_base = vertices;
        normal_base = normal_used;
        decal_base = decal_used;
        basis_base = basis_used;
        hud.fighters = count;
        return;
    }
    unsigned i = 0;
    while (i < count && i < player_count) {
        Fighter* fp = fighters[i]->user_data;
        DisplayModel* model = &models[i+1];
        if (model->fighter != fp || model->bones[0].desc != fp->x108_costume_joint ||
            model->bones[0].pose != fp->parts[0].joint ||
            model->archive != CostumeListsForeachCharacter[fp->kind].costume_list[fp->costume_id].x14_archive)
            break;
        ++i;
    }
    if (i == count && count == player_count) return;

    // Classic creates and retires opponents between waves. Rewind only the
    // fighter allocation range, preserving the stage and its animation state.
    retire_stadium_frame();
    vita2d_wait_rendering_done();
    release_geometry(&fighter_indices);
    release_surface_range(first);
    memset(&models[1], 0, player_count * sizeof(models[1]));
    used = first;
    vertices = vertex_base;
    normal_used = normal_base;
    decal_used = decal_base;
    basis_used = basis_base;
#ifdef VITA_STADIUM_FAST
    skin_used = 0;
    memset(skin_cache, 0, sizeof(skin_cache));
#endif
    hud.fighters = count;
    prepare_fighters(fighters, count, true);
}

void stock_vs_present(HSD_GObj** fighters, uint64_t frame_start, unsigned* accessories, unsigned* effects)
{
    if (!player_count) {
        if (manual_vs) {
            reset_overlay();
            GXColor clear = Camera_GetBackgroundColor();
            vita2d_set_clear_color(RGBA8(clear.r,clear.g,clear.b,255));
            HSD_GObj* fog_object = Ground_801C1E84();
            fog = fog_object ? fog_object->hsd_obj : NULL;
        }
        prepare_fighters(fighters, hud.fighters, true);
    }
#ifdef VITA_STADIUM_FAST
    PASS_START(pose);
#endif
    if (manual_vs) match_camera(fighters);
    else camera(NULL, player_count);
    for (int i = 1; i <= player_count; ++i) {
        Fighter* fp = models[i].fighter;
        if (fp->is_sleeping) continue;
        // Normal costume pass from ftDrawCommon_800805C8, before native submission.
        ftParts_800750C8(fp, 1, false);
        ftParts_800750C8(fp, 4, false);
        ftParts_800750C8(fp, 2, false);
        ftParts_800750C8(fp, 0, true);
        fighter_pose(&models[i]);
    }
#ifdef VITA_STADIUM_FAST
    PASS_END(pose, t_pose);
#endif
    present_scene(frame_start, NULL);
    *accessories = accessory_draws;
    *effects = effect_draws;
}

void stock_stage_present(uint64_t frame_start)
{
    present_scene(frame_start, NULL);
}


unsigned stock_stage_start(const Vec3* spawns, int count, uint64_t frame_start, uint64_t* prepared)
{
    CHECK(!player_count && count >= 2 && count <= 4);
    reset_overlay();
    GXColor clear = Camera_GetBackgroundColor();
    vita2d_set_clear_color(RGBA8(clear.r,clear.g,clear.b,255));
    HSD_GObj* fog_object = Ground_801C1E84();
    fog = fog_object ? fog_object->hsd_obj : NULL;
    CHECK(ground_count && used);
    camera(spawns, count);
    stock_stage_present(frame_start);
    *prepared = prepared_groups;
    return used;
}
#endif

// Advance the original stage clocks between scanouts, without ticking fighters.
// The bounded demo has no yaku items, so supply just the button hit event.
void demo_castle_probe(void (*capture)(int, int, int, unsigned))
{
    unsigned seen = 0, repeated = 0;
    int phase = 0;
    CHECK(stage_info.grkind == Gr_Kind_Castle && basis_used >= 1290);
    perspective(projection, (Vec3){0,111,340}, (Vec3){0,111,0}, 31, 960.f/544);
    for (int tick = 0; tick < 40000; ++tick) {
        castle_tick();
        stage_matrices();
        int slot = castle_ground[0].u.castle3.xD0;
        if (slot == -1) continue;
        CHECK(slot >= 0 && slot < 3);
        Ground* button = stage_info.map_gobjs[20-slot]->user_data;
        Ground* platform = button->u.castle7.xD0->user_data;
        int state = platform->u.castle10.xC4;
        HSD_JObj* a = platform->u.castle10.effect_a[0];
        HSD_JObj* b = platform->u.castle10.effect_b[0];
        HSD_JObj* target = a->flags & JOBJ_HIDDEN ? b : a;
        if (!phase && button->u.castle7.xC4 != 3) continue;
        if (phase == 1 && (state != 1 || target->scale.y < .4f)) continue;
        if (phase == 2 && state != 2) continue;
        if (phase == 3 && (state != 4 || target->scale.y > .7f || platform->u.castle10.xC8)) continue;
        if (phase == 4 && button->u.castle7.xC4 != 0) continue;
        for (int i = 0; i < 5; ++i) {
            if (!platform->u.castle10.jobjs[i]) continue;
            int line = platform->u.castle10.x120[i];
            CHECK(!!(mpGetGroundCollJoint()[line].flags & CollJoint_Enabled) == (phase == 2));
        }
        if (phase > 0 && phase < 4)
            CHECK(!!(a->flags & JOBJ_HIDDEN) != !!(b->flags & JOBJ_HIDDEN));
        else CHECK((a->flags & b->flags & JOBJ_HIDDEN) != 0);
        if (!(seen & (1u << slot)) || (phase == 2 && !repeated)) {
            vita2d_pool_reset();
            notice_begin();
            begin_geometry();
            draw_model(models, false, NULL);
            vita2d_end_drawing();
            vita2d_wait_rendering_done();
            vita2d_swap_buffers();
            CHECK(!sceGxmDisplayQueueFinish());
            capture(slot, phase, tick, basis_used);
        }
        if (!phase) fn_801CFAFC(NULL, button, NULL, NULL);
        if (phase == 2 && (seen & (1u << slot))) repeated = 1;
        if (++phase == 5) {
            phase = 0;
            seen |= 1u << slot;
            if (seen == 7 && repeated) return;
        }
    }
    OSPanic(__FILE__, __LINE__, "Castle probe timeout: %u/%d", seen, phase);
}

static void release_surface_range(unsigned first)
{
    for (unsigned i = first; i < used; ++i) {
        free(batches[i].palette);
        free(batches[i].elements);
        free(batches[i].basis);
        free(batches[i].bump_uv);
        free(batches[i].texture_slots);
        free(batches[i].normals);
        if (batches[i].alpha_mask) vita2d_free_texture(batches[i].texture);
        if (batches[i].layer_op && batches[i].decal) free(batches[i].decal_uv);
    }
}

static void release_surfaces(void)
{
    release_surface_range(0);
    basis_used = 0;
}

#ifdef STOCK_CALLBACKS
void stock_release_stadium_form(UnkArchiveStruct* map)
{
    retire_stadium_frame();
    extern void title_release_archive_images(HSD_Archive*);
    extern void release_vs_archive(HSD_Archive*);
    CHECK(map && map->unk8 == 1);
    if (stadium_form.archive) {
        CHECK(stadium_form.archive == map->unk0 && ground_count > stadium_form.meshes);
        CHECK(ground_meshes[ground_count - 1].end == used);
        vita2d_wait_rendering_done();
        release_ground_meshes(stadium_form.meshes);
        release_surface_range(stadium_form.batches);
        title_release_archive_images(map->unk0);
        models[0].count = stadium_form.bones;
        models[0].draws = stadium_form.draws;
        used = stadium_form.batches;
        vertices = stadium_form.vertices;
        normal_used = stadium_form.normals;
        decal_used = stadium_form.decals;
        basis_used = stadium_form.basis;
        stadium_form.archive = NULL;
    }
    release_vs_archive(map->unk0);
}

void results_release(void)
{
    vita2d_wait_rendering_done();
#ifdef VITA_ONE_PLAYER
    release_ground_meshes(0);
#endif
    release_geometry(&fighter_indices);
    for (unsigned i = 0; i < COUNT(portraits); ++i)
        if (portraits[i].target) vita2d_free_texture(portraits[i].target);
    memset(portraits, 0, sizeof(portraits));
    memset(result_models, 0, sizeof(result_models));
    release_surfaces();
    used = vertices = decal_used = normal_used = player_count = 0;
    memset(models, 0, sizeof(models));
}
#endif

void demo_release(void)
{
#ifdef VITA_REGULAR_ENDING
    vita_reset_particle_images();
#endif
    retire_stadium_frame();
#ifdef VITA_STADIUM_FAST
#ifndef VITA_STADIUM_CLOAK
    release_ground_worker();
#endif
    pipe_reset();
#endif
#ifdef MANUAL_VS_HARDWARE
    release_fighter_worker();
#endif
#ifdef VITA_STADIUM_BURST
    extern void finish_stadium_burst(void);
    finish_stadium_burst();
#endif
    if (previous_target) CHECK(!sceGxmDisplayQueueFinish());
#ifdef STOCK_CALLBACKS
    if (manual_vs) {
        extern void vita_pause_release(void);
        vita_pause_release();
    }
#endif
    for (int i = 1; i <= player_count; ++i) {
        Fighter* fp = models[i].fighter;
        if (fp->kind == Ft_Kind_Koopa && fp->dynamics_num) {
            lb_8000FD18(&fp->dynamic_bone_sets[0].dyn_desc);
            fp->dynamics_num = 0;
        }
    }
    if (animated_count && stage_info.grkind == Gr_Kind_GreatBay) {
        for (int i = 0; i < 2; ++i)
            for (int j = 0; j < 2; ++j) HSD_AObjRemove(water[i].layer[j].aobj);
        memset(water, 0, sizeof(water));
    }
    if (stage_info.grkind == Gr_Kind_Castle)
        for (unsigned n = 0; n < animated_count; ++n) {
            int id = animated[n].id;
            HSD_GObj* obj = stage_info.map_gobjs[id];
            obj->user_data = obj->hsd_obj = NULL;
            HSD_GObjFree(obj);
            stage_info.map_gobjs[id] = NULL;
        }
#ifdef STOCK_CALLBACKS
    if (previous_target || fighter_indices.mapped) vita2d_wait_rendering_done();
    release_geometry(&fighter_indices);
#ifdef VITA_STADIUM_FAST
    item_mesh_count = item_vertex_count = 0;
#endif
    release_ground_meshes(0);
    stadium_form.archive = NULL;
    for (int i = 0; i < 6; ++i) {
        if (magnified[i]) vita2d_free_texture(magnified[i]);
        magnified[i] = NULL;
        magnified_desc[i] = NULL;
    }
    if (stadium_text) vita2d_free_texture(stadium_text);
    if (stadium_zoom) vita2d_free_texture(stadium_zoom);
    if (stadium_zoom_next) vita2d_free_texture(stadium_zoom_next);
    stadium_text = stadium_zoom = stadium_zoom_next = stadium_feed = NULL;
    prepared_groups = 0;
#endif
    while (animated_count) HSD_JObjUnref(animated[--animated_count].root);
    release_surfaces();
    vita2d_set_clear_color(RGBA8(0,0,0,255));
#ifdef VITA_STADIUM_FAST
    // Nothing is in flight here. Later fighters build their streams again.
    skin_used = 0;
    memset(skin_cache, 0, sizeof(skin_cache));
#ifndef VITA_STADIUM_BENCHMARK
    tune.cached = tune.aux = 0;
#endif
#endif
    if (live_target) vita2d_free_texture(live_target);
    if (cloak_target) vita2d_free_texture(cloak_target);
    cloak_target = NULL;
    if (previous_target) vita2d_free_texture(previous_target);
    while (cloud_count) vita2d_free_texture(clouds[--cloud_count]);
    while (panel_count) HSD_AObjRemove(panels[--panel_count].aobj);
    memset(panels, 0, sizeof(panels));
    cloud_image = NULL;
    previous_target = NULL;
    previous_ready = false;
    live_target = NULL;
    live_image = NULL;
    reflection_start = background_end = used = vertices = decal_used = basis_used = 0;
    normal_used = 0;
    player_count = 0;
    stars = NULL;
    memset(models, 0, sizeof(models));
    title_release();
    if (hud.archive && !hud.preloaded) lbArchive_80016EFC(hud.archive);
    memset(&hud, 0, sizeof(hud));
}

static void frame_item(DisplayModel* model, float x)
{
    Vec3 min = {1e6f,1e6f,1e6f}, max = {-1e6f,-1e6f,-1e6f};
    for (unsigned i = model->first; i < model->end; ++i) {
        Batch* b = &batches[i];
        Mtx matrices[10] = {0};
        unsigned count = palette(model, b, matrices);
        for (unsigned j = b->first; j < b->first + b->count; ++j) {
            unsigned slot = indices[j]/3;
            CHECK(slot < count);
            Vec3 v, src = {positions[j][0],positions[j][1],positions[j][2]};
            C_MTXMultVec(matrices[slot], &src, &v);
            min.x = fminf(min.x,v.x); min.y = fminf(min.y,v.y); min.z = fminf(min.z,v.z);
            max.x = fmaxf(max.x,v.x); max.y = fmaxf(max.y,v.y); max.z = fmaxf(max.z,v.z);
        }
    }
    float extent = fmaxf(max.x-min.x, max.y-min.y);
    CHECK(extent > 0 && isfinite(extent));
    float s = 22/extent;
    Mtx fit;
    C_MTXScale(fit, s,s,s);
    fit[0][3] = x - s*(min.x+max.x)*.5f;
    fit[1][3] = -s*(min.y+max.y)*.5f;
    fit[2][3] = -s*(min.z+max.z)*.5f;
    for (unsigned i = 0; i < model->count; ++i) {
        Bone* b = &model->bones[i];
        C_MTXConcat(fit, b->world, b->world);
        if (b->desc->mtx) C_MTXConcat(fit, b->skin, b->skin);
    }
}

unsigned demo_item_view(int angle)
{
    static const int groups[][3] = {
        {It_Kind_Box, It_Kind_Heart, It_Kind_Freeze},
        {It_Kind_BombHei, It_Kind_Tomato, It_Kind_StarRod},
        {It_Kind_Link_Bomb, It_Kind_CLink_Bomb, It_Kind_Capsule},
        {It_PKind_Suikun, It_PKind_Metamon, It_Kind_Freeze},
    };
    unsigned group = angle / 2;
    CHECK(group < COUNT(groups));
    bool preloaded[2] = {false};
    CHECK(!used && !vertices && !basis_used && !live_target);
    perspective(projection, (Vec3){0,0,100}, (Vec3){0}, 30, 960.f/544);
    for (unsigned i = 0; i < COUNT(groups[0]); ++i) {
        Mtx world;
        float size = group ? 1 : i == 2 ? 2.6f : 1.25f;
        Vec3 scale = {size,size,size}, rotate = {.20f,angle & 1 ? .62f : -.28f,0};
        Vec3 pos = {((int)i-1)*31.5f,0,0};
        HSD_MtxSRT(world, &scale, &rotate, &pos, NULL);
        if (group == 2 && i < 2) {
            preloaded[i] = lbArchive_80016F80(&models[i].archive, i ? "PlCl.dat" : "PlLk.dat");
            CHECK(models[i].archive);
        }
        prepare_item(&models[i], groups[group][i], world);
        if (group) frame_item(&models[i], pos.x);
    }
    unsigned peak = basis_used;
    vita2d_set_clear_color(RGBA8(26,36,52,255));
    vita2d_pool_reset();
    notice_begin();
    SceGxmContext* ctx = begin_geometry();
    for (unsigned i = 0; i < COUNT(groups[0]); ++i) draw_model(&models[i], false, NULL);
    sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS);
    sceGxmSetBackDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS);
    vita2d_end_drawing();
    vita2d_wait_rendering_done();
    vita2d_swap_buffers();
    CHECK(!sceGxmDisplayQueueFinish());
    release_surfaces();
    title_release();
    if (group == 2)
        for (unsigned i = 0; i < 2; ++i)
            if (!preloaded[i]) lbArchive_80016EFC(models[i].archive);
    vita2d_set_clear_color(RGBA8(0,0,0,255));
    memset(models, 0, sizeof(models));
    used = vertices = basis_used = 0;
    return peak;
}
