#include "require_assert.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "render/image_decode.h"

static unsigned char *read_file(const char *path, size_t *length)
{
    FILE *file = fopen(path, "rb");
    if (!file) {
        fprintf(stderr, "cannot open fixture %s (run from repo root)\n", path);
        assert(file != NULL);
    }
    assert(fseek(file, 0, SEEK_END) == 0);
    long size = ftell(file);
    assert(size > 0);
    assert(fseek(file, 0, SEEK_SET) == 0);
    unsigned char *data = malloc((size_t)size);
    assert(data != NULL);
    *length = fread(data, 1, (size_t)size, file);
    assert(*length == (size_t)size);
    fclose(file);
    return data;
}

static uint32_t png_crc32(const unsigned char *buf, size_t len)
{
    uint32_t crc = 0xffffffffu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= buf[i];
        for (int b = 0; b < 8; ++b) crc = (crc >> 1) ^ (0xedb88320u & (uint32_t)-(int)(crc & 1u));
    }
    return crc ^ 0xffffffffu;
}

static void put_be32(unsigned char *p, uint32_t v)
{
    p[0] = (unsigned char)((v >> 24) & 0xffu);
    p[1] = (unsigned char)((v >> 16) & 0xffu);
    p[2] = (unsigned char)((v >> 8) & 0xffu);
    p[3] = (unsigned char)(v & 0xffu);
}

static size_t append_png_chunk(unsigned char *dst, const char type[4], const unsigned char *data, uint32_t len)
{
    put_be32(dst, len);
    memcpy(dst + 4, type, 4);
    if (len > 0) memcpy(dst + 8, data, len);
    uint32_t crc = png_crc32(dst + 4, 4 + len);
    put_be32(dst + 8 + len, crc);
    return 12 + len;
}

/* Build a valid minimal uncompressed 1x1 PNG (color_type: 0 = gray, 4 = gray+alpha). */
static size_t build_1x1_png(unsigned char *out, unsigned char color_type, const unsigned char *pixel, size_t bpp)
{
    static const unsigned char sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    memcpy(out, sig, 8);
    size_t pos = 8;

    unsigned char ihdr[13] = {0};
    put_be32(ihdr + 0, 1);
    put_be32(ihdr + 4, 1);
    ihdr[8] = 8; /* bit depth */
    ihdr[9] = color_type;
    pos += append_png_chunk(out + pos, "IHDR", ihdr, 13);

    /* Uncompressed zlib stream wrapping [filter=0, pixel...]. */
    unsigned char raw[5];
    raw[0] = 0;
    memcpy(raw + 1, pixel, bpp);
    size_t raw_len = 1 + bpp;
    uint32_t s1 = 1, s2 = 0;
    for (size_t i = 0; i < raw_len; ++i) {
        s1 = (s1 + raw[i]) % 65521u;
        s2 = (s2 + s1) % 65521u;
    }
    unsigned char zbuf[16];
    size_t zlen = 0;
    zbuf[zlen++] = 0x78; /* zlib CMF */
    zbuf[zlen++] = 0x01; /* zlib FLG */
    zbuf[zlen++] = 0x01; /* final stored block */
    zbuf[zlen++] = (unsigned char)(raw_len & 0xffu);
    zbuf[zlen++] = 0;
    zbuf[zlen++] = (unsigned char)(~raw_len & 0xffu);
    zbuf[zlen++] = 0xff;
    memcpy(zbuf + zlen, raw, raw_len);
    zlen += raw_len;
    put_be32(zbuf + zlen, (s2 << 16) | s1);
    zlen += 4;
    pos += append_png_chunk(out + pos, "IDAT", zbuf, (uint32_t)zlen);
    pos += append_png_chunk(out + pos, "IEND", NULL, 0);
    return pos;
}

static size_t build_ihdr_only_png(unsigned char *out, uint32_t w, uint32_t h)
{
    static const unsigned char sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    memcpy(out, sig, 8);
    unsigned char ihdr[13] = {0};
    put_be32(ihdr + 0, w);
    put_be32(ihdr + 4, h);
    ihdr[8] = 8;
    ihdr[9] = 6; /* RGBA */
    size_t pos = 8;
    pos += append_png_chunk(out + pos, "IHDR", ihdr, 13);
    pos += append_png_chunk(out + pos, "IEND", NULL, 0);
    return pos;
}

static void test_decodes_rgb_jpeg_and_rgba_png(void)
{
    size_t length;
    unsigned char *jpeg = read_file("tests/fixtures/texture_rgb.jpg", &length);
    DecodedImage image;
    assert(render_decode_image(jpeg, length, &image));
    assert(image.width == 8 && image.height == 4 && image.channels == 3);
    /* JPEG is lossy: the solid (200, 40, 20) fixture decodes within a few levels. */
    assert(abs(image.pixels[0] - 200) < 8 && abs(image.pixels[1] - 40) < 8 && abs(image.pixels[2] - 20) < 8);
    render_free_image(&image);
    assert(image.pixels == NULL);

    size_t jpeg_length = length;
    unsigned char *png = read_file("tests/fixtures/texture_rgba.png", &length);
    assert(render_decode_image(png, length, &image));
    assert(image.width == 4 && image.height == 2 && image.channels == 4);
    assert(image.pixels[0] == 10 && image.pixels[1] == 200 && image.pixels[2] == 30 && image.pixels[3] == 128);
    render_free_image(&image);

    /* A JPEG cut off partway through its image data must never read past the
     * buffer (ASan proves bounds safety), and must satisfy strict postconditions
     * either way. A cut inside the header must fail outright. */
    assert(jpeg_length > 400);
    bool partial_ok = render_decode_image(jpeg, jpeg_length - 200, &image);
    if (partial_ok) {
        assert(image.pixels != NULL && image.width == 8 && image.height == 4 && image.channels == 3);
        render_free_image(&image);
    } else {
        assert(image.pixels == NULL);
    }
    assert(!render_decode_image(jpeg, 40, &image));
    assert(image.pixels == NULL);
    free(jpeg);
    free(png);
}

static void test_expands_1ch_and_2ch_png_and_rejects_corrupt_png(void)
{
    unsigned char png[128];
    DecodedImage image;

    /* 1-channel grayscale -> expands to 3-channel RGB. */
    const unsigned char gray[1] = {123};
    size_t len1 = build_1x1_png(png, 0, gray, 1);
    assert(render_decode_image(png, len1, &image));
    assert(image.width == 1 && image.height == 1 && image.channels == 3);
    assert(image.pixels[0] == 123 && image.pixels[1] == 123 && image.pixels[2] == 123);
    render_free_image(&image);

    /* 2-channel grayscale+alpha -> expands to 4-channel RGBA. */
    const unsigned char ga[2] = {77, 199};
    size_t len2 = build_1x1_png(png, 4, ga, 2);
    assert(render_decode_image(png, len2, &image));
    assert(image.width == 1 && image.height == 1 && image.channels == 4);
    assert(image.pixels[0] == 77 && image.pixels[1] == 77 && image.pixels[2] == 77 && image.pixels[3] == 199);
    render_free_image(&image);

    /* Truncated / corrupt zlib header PNG fails cleanly without leaking. */
    assert(!render_decode_image(png, len2 - 14, &image));
    assert(image.pixels == NULL);
    /* Corrupt zlib CMF/FLG header inside IDAT (at offset 8 + 25 + 8 = 41). */
    png[41] ^= 0xffu;
    assert(!render_decode_image(png, len2, &image));
    assert(image.pixels == NULL);
}

static void test_rejects_oversized_dos_disabled_formats_and_nulls(void)
{
    unsigned char png[128];
    DecodedImage image;

    /* Edge > RENDER_IMAGE_MAX_EDGE (8192) refused before allocation. */
    size_t n = build_ihdr_only_png(png, RENDER_IMAGE_MAX_EDGE + 1, 1);
    assert(!render_decode_image(png, n, &image) && image.pixels == NULL);
    n = build_ihdr_only_png(png, 1, RENDER_IMAGE_MAX_EDGE + 1);
    assert(!render_decode_image(png, n, &image) && image.pixels == NULL);
    n = build_ihdr_only_png(png, 100000, 100000);
    assert(!render_decode_image(png, n, &image) && image.pixels == NULL);

    /* Edges <= 8192 but total pixels > RENDER_IMAGE_MAX_PIXELS (16M) refused. */
    n = build_ihdr_only_png(png, 8192, 4096);
    assert(!render_decode_image(png, n, &image) && image.pixels == NULL);

    /* Disabled formats: minimal 1x1 GIF89a and 1x1 BMP must be rejected. */
    static const unsigned char gif1x1[] = {
        'G','I','F','8','9','a', 1,0, 1,0, 0x80,0,0, 0,0,0, 255,255,255,
        0x2c, 0,0,0,0, 1,0,1,0, 0, 2, 2, 0x44, 0x01, 0, 0x3b
    };
    static const unsigned char bmp1x1[] = {
        'B','M', 58,0,0,0, 0,0, 0,0, 54,0,0,0,
        40,0,0,0, 1,0,0,0, 1,0,0,0, 1,0, 24,0, 0,0,0,0, 4,0,0,0,
        0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0, 0xff,0x00,0x00,0x00
    };
    assert(!render_decode_image(gif1x1, sizeof(gif1x1), &image) && image.pixels == NULL);
    assert(!render_decode_image(bmp1x1, sizeof(bmp1x1), &image) && image.pixels == NULL);

    /* Garbage, empty, and NULL guards. */
    const unsigned char garbage[] = "definitely not an image";
    assert(!render_decode_image(garbage, sizeof(garbage), &image));
    assert(!render_decode_image(NULL, 10, &image));
    assert(!render_decode_image(garbage, 0, &image));
    assert(!render_decode_image(garbage, sizeof(garbage), NULL));
    render_free_image(&image);
    render_free_image(NULL);
}

int main(void)
{
    test_decodes_rgb_jpeg_and_rgba_png();
    test_expands_1ch_and_2ch_png_and_rejects_corrupt_png();
    test_rejects_oversized_dos_disabled_formats_and_nulls();
    puts("test_image_decode passed");
    return 0;
}
