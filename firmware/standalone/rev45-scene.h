#ifndef FACECLAW_REV45_SCENE_H
#define FACECLAW_REV45_SCENE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { SCENE_FADE_ONE = 1024, SCENE_NO_ROOT = 65535 };

struct SceneSurface {
    uint8_t *pixels;
    uint16_t width, height, stride;
    bool right;
};

struct SceneFrame {
    uint32_t elapsed;
    uint16_t fade;
    bool moving, reads_fade, pending;
};

struct SceneFade {
    uint32_t start, gain_start;
    uint16_t from, duration, gain_from, gain_duration;
    uint8_t desired;
    bool active, visible, waiting;
};

struct SceneLight {
    uint16_t phase, gain;
    bool moving;
};

void scene_enable_fpu(void);
void scene_resources_reset(void);
bool scene_resource_record(const uint8_t *record, size_t size);
bool scene_draw(const uint8_t *data, size_t size, struct SceneSurface surface,
                struct SceneFrame *frame);
bool scene_render_root(uint16_t root, struct SceneSurface surface, struct SceneFrame *frame);
bool scene_fade_request(struct SceneFade *fade, const uint8_t *record, size_t size, uint32_t now);
struct SceneLight scene_light(const struct SceneFade *fade, uint32_t now);
bool scene_allow_present(struct SceneFade *fade, uint32_t now);

enum SceneResult { SCENE_REJECTED, SCENE_ACCEPTED, SCENE_PRESENTED, SCENE_OUTPUT_ERROR, SCENE_CACHE_MISS };
void scene_session_reset(void);
bool scene_session_poll(uint32_t now, uint32_t *frame_id, bool right);
enum SceneResult scene_session_record(const uint8_t *body, size_t size, uint32_t now,
                                      uint32_t *frame_id, bool right);

#endif
