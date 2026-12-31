// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
struct indexed { uint8_t *idx; uint32_t *pal; int pal_h, shift, cols; };
int indexed_make(const uint32_t *px, int w, int h, struct indexed *o);
char *indexed_shader(const char *src);
