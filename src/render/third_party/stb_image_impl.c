/* Separate translation unit for vendored stb_image.h (see README.md).
 * Compiling image_decode.c with -DSOLAR_EXTERNAL_STB_IMAGE_IMPL and linking
 * this file keeps stbi_* symbols file-static (no collision with raylib's
 * stb_image) while allowing static analysers such as CodeQL to trace
 * first-party image_decode.c without scanning vendored stb_image.h. */

#ifndef SOLAR_EXTERNAL_STB_IMAGE_IMPL
#define SOLAR_EXTERNAL_STB_IMAGE_IMPL 1
#endif
#include "stb_image_config.h"

#define STB_IMAGE_IMPLEMENTATION
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wimplicit-fallthrough"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#pragma GCC diagnostic ignored "-Wtype-limits"
#pragma GCC diagnostic ignored "-Wmisleading-indentation"
#endif
#include "stb_image.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

int solar_stbi_info_from_memory(const unsigned char *buffer, int len, int *x, int *y, int *comp)
{
    return stbi_info_from_memory(buffer, len, x, y, comp);
}

unsigned char *solar_stbi_load_from_memory(const unsigned char *buffer, int len, int *x, int *y, int *comp, int req_comp)
{
    return stbi_load_from_memory(buffer, len, x, y, comp, req_comp);
}

void solar_stbi_image_free(void *pixels)
{
    stbi_image_free(pixels);
}
