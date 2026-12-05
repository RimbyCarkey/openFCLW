/* Apollo510 stereo display entry points and panel state. */
#include "panel.h"
#include "rev45-scene.h"

#include "../panel/panel-power.inc"

static uint8_t staging[WIDTH * HEIGHT] __attribute__((section(".staging"), aligned(16)));
static uint8_t *front = frames, *back = staging;
static bool active;
#ifdef FACECLAW_FULL_PANEL
_Static_assert(sizeof(staging) >= FULL_PANEL_WIDTH * FULL_PANEL_HEIGHT / 2u,
               "Existing staging buffers must hold a packed full-panel frame");
static bool front_packed;
#else
#define front_packed false
#endif
static bool pmic_ready;
#ifdef PHYSICAL_AMBIENT_LIVE
static uint16_t ambient_scene_gain;
static uint16_t physical_ambient_pixel_gain(uint16_t gain);
#ifdef PHYSICAL_AMBIENT_PANEL_LUMINANCE
static void physical_ambient_reset_level(void);
#endif
#endif
volatile uint32_t physical_visible_checksum;

#if defined(FACECLAW_PHYSICAL_BATTERY) || defined(FACECLAW_CASE_UART_REPLY)
#include "physical-battery.inc"
#endif

#ifdef FACECLAW_FRESH_BOARD_ADC
bool physical_board_detect(void);
uint32_t physical_board_value(void);
#endif

bool display_start(void)
{
#ifdef FACECLAW_FRESH_BOARD_ADC
    const bool identified = physical_board_detect();
    panel_report.board = physical_board_value();
    if (!identified) return false;
#else
    panel_report.board = REG(0x2007763c);
    if ((panel_report.board & 0xffffu) != 0x0501u) return false;
#endif
    PADKEY = 0x73;
    GPIO_PIN(22) = GPIO_PIN(23) = 0x4200;
    PADKEY = 0;
    POWER |= 1u << 8;
    unsigned wait = MAX_WAIT;
    while (!(PWR_STATUS & (1u << 8)) && --wait) {}
    if (!wait) return false;
    IOM(0x118) = 0x773b2201u;
    IOM(0x11c) = (IOM(0x11c) & ~1u) | 0x10;
    IOM(0x200) = 0;
    IOM(0x2c0) = 0x3f270;
    IOM(0x2c4) = 0x6b;
    uint8_t status;
    pmic_ready = iom_read(0x0434, &status);
    if (pmic_ready) feed_existing_watchdog();
#ifdef FACECLAW_PHYSICAL_BATTERY
    uint8_t percentage, charging;
    (void)physical_battery_sample(&percentage, &charging);
#endif
    return pmic_ready;
}

void physical_watchdog_poll(void)
{
    if (pmic_ready) feed_existing_watchdog();
}

#ifdef PHYSICAL_POWER_STATUS
bool physical_read_power_status(uint8_t status[4])
{
    /* Read pointers only: VBUS, charging state, charger error reason and sensor. */
    return pmic_ready && iom_read(0x0207u, status) && iom_read(0x0334u, status + 1)
        && iom_read(0x0336u, status + 2) && iom_read(0x0337u, status + 3);
}
#endif

#ifdef PHYSICAL_UNDOCK_TRACE
bool physical_read_vbus_event(uint8_t *events, uint8_t *vbus)
{
    /* EVENTSVBUSIN0SET is readable. Leave event latches untouched. */
    return pmic_ready && iom_read(0x0016u, events) && iom_read(0x0207u, vbus);
}
#endif

#ifdef PHYSICAL_PANEL_TIMING
#include "panel-timing.inc"
#endif

static bool enable_panel(void)
{
    if (active) return true;
#ifdef PHYSICAL_PANEL_TIMING
    panel_timing_begin();
#endif
    panel_pins();
    changed = 0;
    buck_on = switch_on = false;
    if (power_on() && panel_wait(3)) {
        RESET_SET = 1u << 14;
        if (!panel_wait(15)) {
            power_off();
            return false;
        }
        REG(0x40010444) = 1u << 4;
#ifdef PHYSICAL_PANEL_TIMING
        panel_timing_record(PANEL_POWER, panel_timing_started);
#endif
        panel_configure(0);
        if (panel_start()) {
#ifdef PHYSICAL_AMBIENT_PANEL_LUMINANCE
            physical_ambient_reset_level();
#endif
            active = true;
            return true;
        }
    }
    power_off();
    return false;
}

void physical_display_stop(void)
{
#ifdef PHYSICAL_AMBIENT_LIVE
    ambient_scene_gain = 0;
    panel_discard_staged();
#endif
    if (!active) return;
    (void)panel_present_gain(front, 0);
    power_off();
    active = false;
}

#ifdef PHYSICAL_TOUCH_LOCAL_PANEL_OFF
volatile struct {
    uint32_t off_checks, on_checks, off_status, on_status;
} physical_local_panel_power_report;

bool physical_display_confirm_power(bool enabled)
{
    uint8_t buck, load_switch;
    if (!pmic_read(0x0434, &buck) || !pmic_read(0x0804, &load_switch)) return false;
    uint32_t status = (uint32_t)buck << 8 | load_switch;
    if (enabled) {
        physical_local_panel_power_report.on_status = status;
        if (!active || (status & 0x040cu) != 0x0404u) return false;
        ++physical_local_panel_power_report.on_checks;
    } else {
        physical_local_panel_power_report.off_status = status;
        if (active || (status & 0x040cu) != 0) return false;
        ++physical_local_panel_power_report.off_checks;
    }
    return true;
}

bool physical_display_cycle_off(void)
{
    physical_display_stop();
    return panel_report.cleanup == 1 && panel_wait(30) && physical_display_confirm_power(false);
}
#endif

static bool present_pixels(const uint8_t *pixels, uint16_t gain, bool packed)
{
#ifdef FACECLAW_FULL_PANEL
    if (packed) return panel_present_packed(pixels, gain);
#else
    (void)packed;
#endif
    return panel_present_gain(pixels, gain);
}

#ifdef PHYSICAL_AMBIENT_SYNC
static bool stage_front_gain(uint16_t gain)
{
#ifdef FACECLAW_FULL_PANEL
    if (front_packed) return panel_stage_packed(front, gain);
#endif
    return panel_stage_gain(front, gain);
}
#endif

static bool show(const uint8_t *pixels, uint16_t gain, bool packed)
{
    if (!gain && !active) return true;
    if (!enable_panel()) return false;
#ifdef PHYSICAL_PANEL_TIMING
    uint32_t frame_started = panel_timing_now();
#endif
#ifdef PHYSICAL_AMBIENT_LIVE
    panel_discard_staged();
    if (!present_pixels(pixels, physical_ambient_pixel_gain(gain), packed)) return false;
    ambient_scene_gain = gain;
#else
    if (!present_pixels(pixels, (gain * 272u + 512u) / 1024u, packed)) return false;
#endif
#ifdef PHYSICAL_PANEL_TIMING
    panel_timing_finish(frame_started);
#endif
    ++panel_report.frames;
    if (gain) physical_visible_checksum = panel_payload_signature;
    return true;
}

bool display_submit(bool visible, uint32_t id)
{
    (void)id;
    if (visible) return show(front, 1024, front_packed);
    physical_display_stop();
    return true;
}

struct SceneSurface display_scene_surface(bool right)
{
    return (struct SceneSurface){back, WIDTH, HEIGHT, WIDTH, right};
}

void display_scene_seed(bool from_front)
{
    for (size_t i = 0; i < WIDTH * HEIGHT; ++i) back[i] = from_front && !front_packed ? front[i] : 0;
}

bool display_scene_gain(uint16_t gain)
{
    return show(front, gain, front_packed);
}

bool display_present_scene_gain(uint32_t id, uint16_t gain)
{
    (void)id;
    if (!show(back, gain, false)) return false;
#ifdef FACECLAW_FULL_PANEL
    front_packed = false;
#endif
    uint8_t *previous = front;
    front = back;
    back = previous;
    return true;
}

#ifdef FACECLAW_FULL_PANEL
bool display_present_full_scene_gain(uint16_t gain)
{
    if (!show(back, gain, true)) return false;
    uint8_t *previous = front;
    front = back;
    back = previous;
    front_packed = true;
    return true;
}
#endif

#include "display-band.inc"

#ifdef PHYSICAL_AMBIENT_DISPLAY
#include "physical-ambient-display.inc"
#endif
