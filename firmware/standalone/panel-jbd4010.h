#ifndef FACECLAW_PANEL_JBD4010_H
#define FACECLAW_PANEL_JBD4010_H

#include <stdbool.h>
#include <stdint.h>

bool panel_start(void);
bool panel_present(const uint8_t *l8);

#endif
