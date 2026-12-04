#include "rev45-scene.h"

bool scene_draw_band(const uint8_t *payload, size_t length, volatile unsigned *next_row);
struct SceneSurface display_scene_surface(bool right);
void display_scene_seed(bool from_front);
bool display_scene_gain(uint16_t gain);
bool display_present_scene_gain(uint32_t id, uint16_t gain);
#ifdef FACECLAW_HACK_LAB
bool scene_draw_hack_lab(const uint8_t *body, size_t size, struct SceneSurface surface);
extern volatile uint32_t physical_visible_checksum;
volatile uint32_t hack_lab_report[6];
static bool hack_staged;
#endif

static struct {
    struct SceneFade fade;
    uint32_t origin, last_refresh;
    uint16_t root, phase, gain;
#ifndef FACECLAW_SCENE_ROW_OBSERVATION
    unsigned next_row;
#endif
    bool live, has_frame, staged, direct, replay, pending, reads_fade;
} scene;

#ifdef FACECLAW_SCENE_ROW_OBSERVATION
/* Blackwall reads this fixture symbol to inject a loss during a staged frame. */
volatile unsigned scene_next_row;
#define STAGED_ROW scene_next_row
#else
#define STAGED_ROW scene.next_row
#endif

#ifdef FACECLAW_SCENE_CACHE
/* The physical layout has 14,288 bytes after staging and existing scene slots.
 * Keep the storage and metadata together here, outside control BSS and stack. */
enum { CACHE_KEY_BYTES = 8, CACHE_HOME_BYTES = 5400, CACHE_GRID_BYTES = 8752 };
struct CachedScene {
    uint8_t key[CACHE_KEY_BYTES];
    uint16_t used;
    bool valid;
};
static struct {
    struct CachedScene entry[2];
    uint8_t home[CACHE_HOME_BYTES], grid[CACHE_GRID_BYTES];
    uint8_t pending, selected; /* zero or the slot plus one */
} cache __attribute__((section(".scene")));
_Static_assert(sizeof(cache) <= 14288, "Physical scene cache exceeds available staging space");

static uint8_t *cache_bytes(unsigned slot)
{
    return slot == 0 ? cache.home : cache.grid;
}

static void cache_append(const uint8_t *body, size_t size)
{
    if (!cache.pending) return;
    unsigned slot = cache.pending - 1;
    struct CachedScene *entry = &cache.entry[slot];
    unsigned capacity = slot == 0 ? CACHE_HOME_BYTES : CACHE_GRID_BYTES;
    if ((entry->used && !body[9]) || entry->used + size + 2 > capacity) {
        cache.pending = 0;
        return;
    }
    uint8_t *out = cache_bytes(slot) + entry->used;
    out[0] = (uint8_t)size;
    out[1] = (uint8_t)(size >> 8);
    for (size_t i = 0; i < size; ++i) out[i + 2] = body[i];
    entry->used += size + 2;
}

static enum SceneResult cache_control(const uint8_t *body, size_t size)
{
    if (size < 2 || body[1] >= 2) return SCENE_REJECTED;
    unsigned slot = body[1];
    struct CachedScene *entry = &cache.entry[slot];
    if (body[0] == 33) {
        if (size != 2) return SCENE_REJECTED;
        entry->valid = false;
        if (cache.pending == slot + 1) cache.pending = 0;
        if (cache.selected == slot + 1) {
            cache.selected = 0;
            scene.staged = false;
            STAGED_ROW = 0;
        }
        return SCENE_ACCEPTED;
    }
    if (size != 2 + CACHE_KEY_BYTES || STAGED_ROW || scene.direct || scene.root != SCENE_NO_ROOT)
        return SCENE_REJECTED;
    cache.pending = 0;
    if (body[0] == 31) {
        for (unsigned i = 0; i < CACHE_KEY_BYTES; ++i) entry->key[i] = body[i + 2];
        entry->used = 0;
        entry->valid = false;
        cache.pending = slot + 1;
        return SCENE_ACCEPTED;
    }
    if (!entry->valid) return SCENE_CACHE_MISS;
    for (unsigned i = 0; i < CACHE_KEY_BYTES; ++i) {
        if (entry->key[i] != body[i + 2]) return SCENE_CACHE_MISS;
    }
    const uint8_t *data = cache_bytes(slot);
    unsigned at = 0;
    while (at + 2 <= entry->used) {
        unsigned length = data[at] | (unsigned)data[at + 1] << 8;
        at += 2;
        if (length > entry->used - at || !scene_draw_band(data + at, length, &STAGED_ROW)) break;
        at += length;
    }
    if (STAGED_ROW != 288 || at != entry->used) {
        entry->valid = false;
        STAGED_ROW = 0;
        return SCENE_CACHE_MISS;
    }
    cache.selected = slot + 1;
    scene.staged = true;
    return SCENE_ACCEPTED;
}
#endif

void scene_session_reset(void)
{
    if (scene.live) scene_resources_reset();
#ifdef FACECLAW_SCENE_CACHE
    cache.entry[0].valid = cache.entry[1].valid = false;
    cache.pending = cache.selected = 0;
#endif
#ifdef FACECLAW_HACK_LAB
    hack_staged = false;
#endif
    scene.live = scene.has_frame = scene.staged = scene.direct = scene.replay = false;
    STAGED_ROW = 0;
    scene.root = SCENE_NO_ROOT;
    scene.fade = (struct SceneFade){0};
}

static bool refresh(uint32_t now, uint32_t *frame_id, bool right, bool present)
{
    struct SceneLight light = scene_light(&scene.fade, now);
    struct SceneFrame frame = {
        .elapsed = now - scene.origin, .fade = light.phase, .moving = light.moving,
    };
    bool root = scene.root != SCENE_NO_ROOT;
    if (root) {
        display_scene_seed(false);
        if (!scene_render_root(scene.root, display_scene_surface(right), &frame)) return false;
    }
    if (!display_present_scene_gain(++*frame_id, light.gain)) return false;
    scene.has_frame = true;
    scene.last_refresh = now;
    scene.phase = light.phase;
    scene.gain = light.gain;
    scene.replay = root;
    scene.pending = frame.pending;
    scene.reads_fade = frame.reads_fade;
    if (present) {
        scene.staged = scene.direct = false;
        STAGED_ROW = 0;
    }
    return true;
}

bool scene_session_poll(uint32_t now, uint32_t *frame_id, bool right)
{
    if (!scene.has_frame || now - scene.last_refresh < 40) return true;
    struct SceneLight light = scene_light(&scene.fade, now);
    if (light.phase && !scene.fade.waiting && scene.replay && !scene.staged &&
        (scene.pending || (scene.reads_fade && light.phase != scene.phase))) {
        return refresh(now, frame_id, right, false);
    }
    if (light.gain == scene.gain) return true;
    if (!display_scene_gain(light.gain)) return false;
    scene.gain = light.gain;
    scene.last_refresh = now;
    return true;
}

enum SceneResult scene_session_record(const uint8_t *body, size_t size, uint32_t now,
                                      uint32_t *frame_id, bool right)
{
    if (!size) return SCENE_REJECTED;
    if (!scene.live) {
        scene_enable_fpu();
        scene_resources_reset();
        scene.root = SCENE_NO_ROOT;
        scene.gain = SCENE_FADE_ONE;
        scene.origin = now;
        scene.live = true;
    }
    struct SceneSurface surface = display_scene_surface(right);
    struct SceneFrame frame = {.elapsed = now - scene.origin, .fade = scene_light(&scene.fade, now).phase};

    switch (body[0]) {
#ifdef FACECLAW_SCENE_CACHE
    case 31:
    case 32:
    case 33:
#ifdef FACECLAW_HACK_LAB
        if (body[0] == 32) hack_staged = false;
#endif
        return cache_control(body, size);
#endif
#ifdef FACECLAW_HACK_LAB
    case 34: {
        struct SceneSurface validate = surface;
        validate.pixels = NULL;
        if (STAGED_ROW || scene.root != SCENE_NO_ROOT || !scene_draw_hack_lab(body, size, validate))
            return SCENE_REJECTED;
        display_scene_seed(false);
        if (!scene_draw_hack_lab(body, size, surface)) return SCENE_REJECTED;
        hack_staged = true;
        scene.staged = scene.direct = true;
        break;
    }
#endif
    case 21:
    case 22:
        if (!scene_resource_record(body, size)) return SCENE_REJECTED;
        scene.staged = true;
        break;
    case 26:
#ifdef FACECLAW_HACK_LAB
        hack_staged = false;
#endif
        if (!scene.direct && scene_draw_band(body, size, &STAGED_ROW)) {
            scene.staged = true;
#ifdef FACECLAW_SCENE_CACHE
            cache.selected = 0;
            cache_append(body, size);
#endif
            break;
        }
        if (STAGED_ROW || scene.root != SCENE_NO_ROOT) return SCENE_REJECTED;
        if (!scene.direct) {
            struct SceneSurface validate = surface;
            validate.pixels = NULL;
            if (!scene_draw(body + 1, size - 1, validate, &frame)) return SCENE_REJECTED;
            display_scene_seed(scene.has_frame);
        }
        if (!scene_draw(body + 1, size - 1, surface, &frame)) return SCENE_REJECTED;
        scene.staged = scene.direct = true;
        break;
    case 27: {
        if (size != 3) return SCENE_REJECTED;
        uint16_t root = (uint16_t)(body[1] | ((unsigned)body[2] << 8));
        surface.pixels = NULL;
        if (root != SCENE_NO_ROOT && !scene_render_root(root, surface, &frame)) return SCENE_REJECTED;
        scene.root = root;
        scene.staged = true;
        break;
    }
    case 28:
        if (size != 1 || (scene.root == SCENE_NO_ROOT && STAGED_ROW != 288 && !scene.direct)) {
            return SCENE_REJECTED;
        }
        if (scene.root != SCENE_NO_ROOT) {
            surface.pixels = NULL;
            if (!scene_render_root(scene.root, surface, &frame)) return SCENE_REJECTED;
        }
        if (!scene_allow_present(&scene.fade, now)) return SCENE_ACCEPTED;
        scene.origin = now;
#ifdef FACECLAW_SCENE_CACHE
        const bool complete = STAGED_ROW == 288;
#ifdef FACECLAW_HACK_LAB
        const unsigned lab_source = hack_staged ? 2u : cache.selected ? 1u : 0u;
#endif
        if (!refresh(now, frame_id, right, true)) return SCENE_OUTPUT_ERROR;
#ifdef FACECLAW_HACK_LAB
        hack_lab_report[lab_source] = physical_visible_checksum;
        ++hack_lab_report[lab_source + 3];
        hack_staged = false;
#endif
        if (cache.pending) cache.entry[cache.pending - 1].valid = complete;
        cache.pending = cache.selected = 0;
        return SCENE_PRESENTED;
#else
        return refresh(now, frame_id, right, true) ? SCENE_PRESENTED : SCENE_OUTPUT_ERROR;
#endif
    case 30:
        if (!scene_fade_request(&scene.fade, body, size, now)) return SCENE_REJECTED;
        break;
    default:
        return SCENE_REJECTED;
    }
    return SCENE_ACCEPTED;
}
