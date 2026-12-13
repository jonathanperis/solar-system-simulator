#include "image_decode.h"

#include <limits.h>
#include <stdlib.h>

#include "third_party/stb_image_config.h"

#ifndef SOLAR_EXTERNAL_STB_IMAGE_IMPL
/* Vendored stb_image (see src/render/third_party/README.md). Compiled inline
 * by default so standalone targets need only image_decode.c; define
 * SOLAR_EXTERNAL_STB_IMAGE_IMPL and link third_party/stb_image_impl.c when
 * static analysis should inspect this file separately from stb_image.h. */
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
#include "third_party/stb_image.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

static int solar_stbi_info_from_memory(const unsigned char *buffer, int len, int *x, int *y, int *comp)
{
    return stbi_info_from_memory(buffer, len, x, y, comp);
}

static unsigned char *solar_stbi_load_from_memory(const unsigned char *buffer, int len, int *x, int *y, int *comp, int req_comp)
{
    return stbi_load_from_memory(buffer, len, x, y, comp, req_comp);
}

static void solar_stbi_image_free(void *pixels)
{
    stbi_image_free(pixels);
}
#endif

static bool dimensions_allowed(int width, int height)
{
    if (width <= 0 || height <= 0 || width > RENDER_IMAGE_MAX_EDGE || height > RENDER_IMAGE_MAX_EDGE) return false;
    return (size_t)width * (size_t)height <= (size_t)RENDER_IMAGE_MAX_PIXELS;
}

bool render_decode_image(const unsigned char *bytes, size_t length, DecodedImage *out)
{
    if (!out) return false;
    *out = (DecodedImage){0};
    /* stb_image takes an int length; anything larger is not one of our maps. */
    if (!bytes || length == 0 || length > (size_t)INT_MAX) return false;
    int width = 0, height = 0, channels = 0;
    /* Read the header first so an oversized image is refused before stb
     * allocates width * height * channels bytes for it. */
    if (!solar_stbi_info_from_memory(bytes, (int)length, &width, &height, &channels)) return false;
    if (!dimensions_allowed(width, height)) return false;
    /* Keep alpha only where the file has it (ring opacity); JPEGs stay RGB. */
    int wanted = channels == 2 || channels == 4 ? 4 : 3;
    int decoded_w = 0, decoded_h = 0, decoded_ch = 0;
    unsigned char *pixels = solar_stbi_load_from_memory(bytes, (int)length, &decoded_w, &decoded_h, &decoded_ch, wanted);
    if (!pixels) return false;
    if (!dimensions_allowed(decoded_w, decoded_h)) {
        solar_stbi_image_free(pixels);
        return false;
    }
    *out = (DecodedImage){pixels, decoded_w, decoded_h, wanted};
    return true;
}

void render_free_image(DecodedImage *image)
{
    if (!image) return;
    if (image->pixels) solar_stbi_image_free(image->pixels);
    *image = (DecodedImage){0};
}
