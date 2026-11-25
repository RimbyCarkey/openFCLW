#include "rev45-scene.h"

enum { RESOURCE_COUNT = 8, RESOURCE_BYTES = 2048, DISPLAY_LIST = 2, MAX_DEPTH = 8 };

struct Resource {
    uint16_t id, total, received;
    uint8_t bytes[RESOURCE_BYTES];
};

static struct Resource resources[RESOURCE_COUNT] __attribute__((section(".scene")));

typedef struct {
    const uint8_t *p, *end;
    bool failed;
} cfw_reader;

static cfw_reader cfw_reader_init(const uint8_t *data, size_t size)
{
    return (cfw_reader){data, data + size, false};
}

static const uint8_t *cfw_read_bytes(cfw_reader *r, size_t size)
{
    if (size > (size_t)(r->end - r->p)) {
        r->failed = true;
        return NULL;
    }
    const uint8_t *data = r->p;
    r->p += size;
    return data;
}

static uint32_t cfw_read_u8(cfw_reader *r)
{
    const uint8_t *value = cfw_read_bytes(r, 1);
    return value ? *value : 0;
}

static uint16_t read16(cfw_reader *r)
{
    uint32_t low = cfw_read_u8(r);
    return low | (cfw_read_u8(r) << 8);
}

#define READ_U8(r) cfw_read_u8(&(r))
#define READ_REMAINING(r) ((size_t)((r).end - (r).p))
#define CFW_EXPR_FADE_ONE SCENE_FADE_ONE
typedef struct { uint16_t fade; bool moving, read; } cfw_expression_fade;
#include "rev45-expression.inc"

void scene_enable_fpu(void)
{
#if defined(__arm__) || defined(__thumb__)
    *(volatile uint32_t *)0xe000ed88 |= 0xfu << 20;
    __asm volatile("dsb\n isb" ::: "memory");
#endif
}

void scene_resources_reset(void)
{
    for (unsigned i = 0; i < RESOURCE_COUNT; ++i) resources[i].total = 0;
}

static struct Resource *resource_for(uint16_t id)
{
    for (unsigned i = 0; i < RESOURCE_COUNT; ++i) {
        if (resources[i].total && resources[i].id == id) return &resources[i];
    }
    return NULL;
}

bool scene_resource_record(const uint8_t *record, size_t size)
{
    if (size < 3 || (record[0] != 21 && record[0] != 22)) return false;
    cfw_reader r = cfw_reader_init(record + 1, size - 1);
    unsigned count = read16(&r);
    if (count > RESOURCE_COUNT) return false;
    struct Upload {
        struct Resource *slot;
        const uint8_t *data;
        uint16_t id, total, offset, length;
    } batch[RESOURCE_COUNT];
    unsigned reserved = 0;

    for (unsigned i = 0; i < count; ++i) {
        uint16_t id = read16(&r);
        if (id >= 512) return false;
        for (unsigned j = 0; j < i; ++j) if (batch[j].id == id) return false;
        struct Resource *slot = resource_for(id);
        batch[i] = (struct Upload){.slot = slot, .id = id};
        if (record[0] == 22) continue;
        uint16_t total = read16(&r);
        if (read16(&r) || total < 3 || total > RESOURCE_BYTES) return false;
        uint16_t offset = read16(&r), length = read16(&r);
        const uint8_t *data = cfw_read_bytes(&r, length);
        if (!data || !length || (unsigned)offset + length > total) return false;
        if (!slot) {
            for (unsigned j = 0; j < RESOURCE_COUNT; ++j) {
                if (resources[j].total || (reserved & (1u << j))) continue;
                slot = &resources[j];
                reserved |= 1u << j;
                break;
            }
            if (!slot) return false;
        }
        if (!offset && data[0] != DISPLAY_LIST) return false;
        if (offset) {
            if (slot->total != total || offset > slot->received) return false;
            if (offset < slot->received) {
                if ((unsigned)offset + length > slot->received) return false;
                for (unsigned j = 0; j < length; ++j) {
                    if (data[j] != slot->bytes[offset + j]) return false;
                }
                length = 0;
            }
        } else if (total == slot->total && length <= slot->received) {
            unsigned j = 0;
            while (j < length && data[j] == slot->bytes[j]) ++j;
            if (j == length) length = 0;
        }
        batch[i] = (struct Upload){slot, data, id, total, offset, length};
    }

    if (r.failed || READ_REMAINING(r)) return false;
    for (unsigned i = 0; i < count; ++i) {
        struct Upload *item = &batch[i];
        if (!item->slot) continue;
        if (record[0] == 22) {
            item->slot->total = 0;
        } else if (item->length) {
            item->slot->id = item->id;
            item->slot->total = item->total;
            item->slot->received = item->offset + item->length;
            for (unsigned j = 0; j < item->length; ++j) {
                item->slot->bytes[item->offset + j] = item->data[j];
            }
        }
    }
    return true;
}

struct Bounds { int x0, y0, x1, y1, shift; };

struct Draw {
    struct SceneSurface surface;
    struct SceneFrame frame;
    cfw_expression_fade screen;
    unsigned remaining, depth;
    uint16_t ancestors[MAX_DEPTH];
    bool apply;
};

static int max(int a, int b) { return a > b ? a : b; }
static int min(int a, int b) { return a < b ? a : b; }

static void line(struct SceneSurface surface, struct Bounds clip, int x, int y,
                 int end_x, int end_y, uint8_t color)
{
    if (x < -4096 || x > 4096 || y < -4096 || y > 4096 ||
        end_x < -4096 || end_x > 4096 || end_y < -4096 || end_y > 4096) return;
    x += clip.shift;
    end_x += clip.shift;
    int dx = max(end_x - x, x - end_x), dy = min(end_y - y, y - end_y);
    int step_x = x < end_x ? 1 : -1, step_y = y < end_y ? 1 : -1;
    int error = dx + dy;
    if (clip.x0 >= clip.x1 || clip.y0 >= clip.y1 ||
        max(x, end_x) < clip.x0 || min(x, end_x) >= clip.x1 ||
        max(y, end_y) < clip.y0 || min(y, end_y) >= clip.y1) return;
    for (;;) {
        if (x >= clip.x0 && x < clip.x1 && y >= clip.y0 && y < clip.y1) {
            surface.pixels[(size_t)y * surface.stride + x] = color;
        }
        if (x == end_x && y == end_y) return;
        int twice = 2 * error;
        if (twice >= dy) { error += dy; x += step_x; }
        if (twice <= dx) { error += dx; y += step_y; }
    }
}

static bool sequence(struct Draw *draw, cfw_reader reader, struct Bounds clip);

static bool list(struct Draw *draw, uint16_t id, struct Bounds clip)
{
    struct Resource *resource = resource_for(id);
    if (!resource || resource->received != resource->total || draw->depth == MAX_DEPTH) return false;
    for (unsigned i = 0; i < draw->depth; ++i) if (draw->ancestors[i] == id) return false;
    draw->ancestors[draw->depth++] = id;
    bool valid = sequence(draw, cfw_reader_init(resource->bytes + 1, resource->total - 1), clip);
    --draw->depth;
    return valid;
}

static bool call(struct Draw *draw, cfw_reader r, struct Bounds clip)
{
    enum { DEPTH = 2, FIXED_CLIP = 4, ANIMATED_CLIP = 8 };
    unsigned op = READ_U8(r), flags = READ_U8(r);
    if (flags & ~(DEPTH | FIXED_CLIP | ANIMATED_CLIP)) return false;
    if (flags & DEPTH) {
        int depth = (int8_t)READ_U8(r) + (int)draw->surface.right;
        int half = (depth - (depth < 0)) / 2;
        clip.shift += draw->surface.right ? -half : half;
    }
    cfw_expression_frame frame = {draw->frame.elapsed, false, &draw->screen};
    if (flags & (FIXED_CLIP | ANIMATED_CLIP)) {
        if ((flags & FIXED_CLIP) && (flags & ANIMATED_CLIP)) return false;
        int x, y, w, h;
        if (flags & ANIMATED_CLIP) {
            x = cfw_read_extended(&r, &frame);
            y = cfw_read_extended(&r, &frame);
            w = cfw_read_extended(&r, &frame);
            h = cfw_read_extended(&r, &frame);
            if (x < INT16_MIN || x > INT16_MAX || y < INT16_MIN || y > INT16_MAX ||
                w < 0 || w > UINT16_MAX || h < 0 || h > UINT16_MAX) x = y = w = h = 0;
        } else {
            x = (int16_t)read16(&r);
            y = (int16_t)read16(&r);
            w = read16(&r);
            h = read16(&r);
        }
        x += clip.shift;
        clip = (struct Bounds){max(clip.x0, x), max(clip.y0, y), min(clip.x1, x + w),
                               min(clip.y1, y + h), clip.shift};
    }

    if (op == 7) {
        uint16_t id = read16(&r);
        draw->frame.pending |= frame.animation_pending;
        return !r.failed && !READ_REMAINING(r) && list(draw, id, clip);
    }
    if (op != 9 && op != 10) return false;
    int x = 0, y = 0, end_x = 0, end_y = 0;
    if (op == 10) {
        x = cfw_read_extended(&r, &frame);
        y = cfw_read_extended(&r, &frame);
        end_x = cfw_read_extended(&r, &frame);
        end_y = cfw_read_extended(&r, &frame);
    }
    unsigned color = READ_U8(r);
    if (r.failed || READ_REMAINING(r) || color > 15) return false;
    draw->frame.pending |= frame.animation_pending;
    if (!draw->apply) return true;
    if (op == 10) {
        line(draw->surface, clip, x, y, end_x, end_y, color * 17u);
    } else {
        for (int row = clip.y0; row < clip.y1; ++row) {
            for (int col = clip.x0; col < clip.x1; ++col) {
                draw->surface.pixels[(size_t)row * draw->surface.stride + col] = color * 17u;
            }
        }
    }
    return true;
}

static bool sequence(struct Draw *draw, cfw_reader r, struct Bounds clip)
{
    unsigned count = read16(&r);
    for (unsigned i = 0; i < count; ++i) {
        size_t size = read16(&r);
        const uint8_t *bytes = cfw_read_bytes(&r, size);
        if (!bytes || !draw->remaining) return false;
        --draw->remaining;
        if (!call(draw, cfw_reader_init(bytes, size), clip)) return false;
    }
    return !r.failed && !READ_REMAINING(r);
}

static bool render(uint16_t root, const uint8_t *data, size_t size, struct SceneSurface surface,
                   struct SceneFrame *frame)
{
    struct Bounds clip = {0, 0, surface.width, surface.height, 0};
    struct Draw draw = {.surface = surface, .frame = *frame,
                        .screen = {frame->fade, frame->moving, false}};
    for (unsigned pass = 0; pass < (surface.pixels ? 2u : 1u); ++pass) {
        draw.apply = pass != 0;
        draw.remaining = 4096;
        bool ok = data ? sequence(&draw, cfw_reader_init(data, size), clip) : list(&draw, root, clip);
        if (!ok) return false;
    }
    draw.frame.reads_fade |= draw.screen.read;
    *frame = draw.frame;
    return true;
}

bool scene_draw(const uint8_t *data, size_t size, struct SceneSurface surface, struct SceneFrame *frame)
{
    return render(SCENE_NO_ROOT, data, size, surface, frame);
}

bool scene_render_root(uint16_t root, struct SceneSurface surface, struct SceneFrame *frame)
{
    return render(root, NULL, 0, surface, frame);
}

static unsigned gain_for(unsigned level)
{
    return (level * SCENE_FADE_ONE + 50u) / 100u;
}

struct SceneLight scene_light(const struct SceneFade *fade, uint32_t now)
{
    if (!fade->active) return (struct SceneLight){SCENE_FADE_ONE, SCENE_FADE_ONE, false};

    int target = fade->visible ? SCENE_FADE_ONE : 0;
    unsigned gain_target = gain_for(fade->visible ? fade->desired : 2);
    int phase = target, gain = (int)gain_target;
    uint32_t elapsed = now - fade->start, gain_elapsed = now - fade->gain_start;
    if (fade->waiting) {
        phase = fade->from;
        gain = fade->gain_from;
    } else {
        if (elapsed < fade->duration) {
            phase = fade->from + (target - fade->from) * (int)elapsed / (int)fade->duration;
        }
        if (gain_elapsed < fade->gain_duration) {
            unsigned t = gain_elapsed * SCENE_FADE_ONE / fade->gain_duration;
            unsigned eased = t * t * (3072u - 2u * t) / (1024u * 1024u);
            gain = fade->gain_from + (gain - fade->gain_from) * (int)eased / SCENE_FADE_ONE;
        }
    }
    if (!fade->visible && !phase) gain = 0;
    return (struct SceneLight){phase, gain, fade->waiting || phase != target};
}

bool scene_fade_request(struct SceneFade *fade, const uint8_t *record, size_t size, uint32_t now)
{
    if (size != 6 || record[0] != 30 || record[1] != 1 ||
        record[2] < 2 || record[2] > 100 || record[3] > 1) return false;
    unsigned duration = record[4] | ((unsigned)record[5] << 8);
    if (duration > 3000) return false;

    if (!fade->active) *fade = (struct SceneFade){.active = true};
    struct SceneLight light = scene_light(fade, now);
    bool visible = record[3];
    if (visible != fade->visible) {
        fade->from = light.phase;
        fade->start = now;
        fade->duration = duration;
        fade->waiting = visible;
    }
    if (visible != fade->visible || (visible && record[2] != fade->desired)) {
        fade->gain_from = light.gain;
        fade->gain_start = now;
        fade->gain_duration = duration;
    }
    fade->visible = visible;
    fade->desired = record[2];
    return true;
}

bool scene_allow_present(struct SceneFade *fade, uint32_t now)
{
    if (fade->waiting) {
        fade->waiting = false;
        fade->start = fade->gain_start = now;
    }
    return !fade->active || fade->visible;
}
