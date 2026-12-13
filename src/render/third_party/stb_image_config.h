#ifndef SOLAR_STB_IMAGE_CONFIG_H
#define SOLAR_STB_IMAGE_CONFIG_H

/* Shared stb_image configuration for both embedded (default) and split
 * (-DSOLAR_EXTERNAL_STB_IMAGE_IMPL, e.g. CodeQL) builds. STB_IMAGE_STATIC
 * keeps every stbi_* symbol internal so this private copy cannot collide with
 * the stb_image linked inside raylib; only JPEG and PNG from memory are built. */

#include "../image_decode.h"

#define STB_IMAGE_STATIC
#define STBI_MAX_DIMENSIONS RENDER_IMAGE_MAX_EDGE
#define STBI_ASSERT(x) ((void)0)
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
/* STBI_ONLY_* drops the other decoders, but the GIF entry point is declared
 * before that switch takes effect; GCC then warns about a static function that
 * is declared and never defined. Disabling GIF up front removes it. */
#define STBI_NO_GIF
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_FAILURE_STRINGS

#ifdef SOLAR_EXTERNAL_STB_IMAGE_IMPL
int solar_stbi_info_from_memory(const unsigned char *buffer, int len, int *x, int *y, int *comp);
unsigned char *solar_stbi_load_from_memory(const unsigned char *buffer, int len, int *x, int *y, int *comp, int req_comp);
void solar_stbi_image_free(void *pixels);
#endif

#endif
