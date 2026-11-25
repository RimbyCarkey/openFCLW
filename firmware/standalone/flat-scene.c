#include "rev45-scene.h"

bool display_write_band(const uint8_t *rle, size_t length, unsigned y, unsigned rows);

static unsigned word(const uint8_t *data)
{
    return data[0] | ((unsigned)data[1] << 8);
}

/* One stock Faceclaw DRAW sequence with a compact full-width bounding box.
 * The lab app composes the layers and stereo offsets before sending bands. */
static bool scene_draw_band(const uint8_t *payload, size_t length, unsigned *next_row)
{
    if (length < 13 || payload[0] != 26 || word(payload + 1) != 1
        || word(payload + 3) != length - 5 || payload[5] != 1 || payload[6] != 0
        || payload[7] != 0 || payload[8] != 0 || payload[10] != 144) {
        return false;
    }
    unsigned y = payload[9] * 2u;
    unsigned rows = payload[11] * 2u;
    if (!rows || y + rows > 288 || (y != 0 && y != *next_row)
        || !display_write_band(payload + 12, length - 12, y, rows)) {
        return false;
    }
    *next_row = y + rows;
    return true;
}

struct SceneSurface display_scene_surface(bool right);
void display_scene_seed(bool from_front);
bool display_scene_gain(uint16_t gain);
bool display_present_scene(uint32_t id, uint16_t gain);

static struct {
    struct SceneFade fade;
    uint32_t origin, last_refresh;
    uint16_t root, phase, gain;
    unsigned next_row;
    bool live, has_frame, staged, direct, replay, pending, reads_fade;
} scene;

void scene_session_reset(void)
{
    if (scene.live) scene_resources_reset();
    scene.live = scene.has_frame = scene.staged = scene.direct = scene.replay = false;
    scene.next_row = 0;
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
    if (!display_present_scene(++*frame_id, light.gain)) return false;
    scene.has_frame = true;
    scene.last_refresh = now;
    scene.phase = light.phase;
    scene.gain = light.gain;
    scene.replay = root;
    scene.pending = frame.pending;
    scene.reads_fade = frame.reads_fade;
    if (present) {
        scene.staged = scene.direct = false;
        scene.next_row = 0;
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
    case 21:
    case 22:
        if (!scene_resource_record(body, size)) return SCENE_REJECTED;
        scene.staged = true;
        break;
    case 26:
        if (!scene.direct && scene_draw_band(body, size, &scene.next_row)) {
            scene.staged = true;
            break;
        }
        if (scene.next_row || scene.root != SCENE_NO_ROOT) return SCENE_REJECTED;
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
        uint16_t root = word(body + 1);
        surface.pixels = NULL;
        if (root != SCENE_NO_ROOT && !scene_render_root(root, surface, &frame)) return SCENE_REJECTED;
        scene.root = root;
        scene.staged = true;
        break;
    }
    case 28:
        if (size != 1 || (scene.root == SCENE_NO_ROOT && scene.next_row != 288 && !scene.direct)) {
            return SCENE_REJECTED;
        }
        if (scene.root != SCENE_NO_ROOT) {
            surface.pixels = NULL;
            if (!scene_render_root(scene.root, surface, &frame)) return SCENE_REJECTED;
        }
        if (!scene_allow_present(&scene.fade, now)) return SCENE_ACCEPTED;
        scene.origin = now;
        return refresh(now, frame_id, right, true) ? SCENE_PRESENTED : SCENE_OUTPUT_ERROR;
    case 30:
        if (!scene_fade_request(&scene.fade, body, size, now)) return SCENE_REJECTED;
        break;
    default:
        return SCENE_REJECTED;
    }
    return SCENE_ACCEPTED;
}
