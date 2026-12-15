/* Native shader smoke test (macOS): renders planets, rings, clouds, halos,
 * relief maps, sky backdrop, belt quads and catalogue stars offscreen with the
 * real GLSL 330 shader strings, sphere/ring meshes and textures through a CGL
 * OpenGL 3.2+ core context (no window needed), then checks the pixels.
 * Run with `make test-native-shaders` (macOS only). */
#define GL_SILENCE_DEPRECATION
#include <OpenGL/OpenGL.h>
#include <OpenGL/gl3.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "render/render_resources.c" /* for the exact shader strings */

static void *xmalloc(size_t size)
{
    void *p = malloc(size);
    if (!p) { fprintf(stderr, "out of memory (%zu bytes)\n", size); exit(1); }
    return p;
}

static unsigned char *read_entire_file(const char *path, size_t *out_len)
{
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "cannot open %s (run from repo root)\n", path); exit(1); }
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); fprintf(stderr, "fseek failed: %s\n", path); exit(1); }
    long n = ftell(f);
    if (n <= 0 || fseek(f, 0, SEEK_SET) != 0) { fclose(f); fprintf(stderr, "empty/invalid file: %s\n", path); exit(1); }
    unsigned char *bytes = xmalloc((size_t)n);
    if (fread(bytes, 1, (size_t)n, f) != (size_t)n) { free(bytes); fclose(f); fprintf(stderr, "short read: %s\n", path); exit(1); }
    fclose(f);
    *out_len = (size_t)n;
    return bytes;
}

static GLuint compile_shader(GLenum type, const char *src)
{
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetShaderInfoLog(s, sizeof(log), NULL, log);
        fprintf(stderr, "shader compile failed: %s\n", log);
        exit(1);
    }
    return s;
}

static void check_link(GLuint program, const char *label)
{
    GLint linked = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (!linked) {
        char log[2048];
        glGetProgramInfoLog(program, sizeof(log), NULL, log);
        fprintf(stderr, "%s link failed: %s\n", label, log);
        exit(1);
    }
}

static GLint uniform_loc(GLuint program, const char *name)
{
    GLint loc = glGetUniformLocation(program, name);
    if (loc < 0) {
        fprintf(stderr, "missing uniform %s\n", name);
        exit(1);
    }
    return loc;
}

static GLuint make_solid_tex(unsigned char r, unsigned char g, unsigned char b, unsigned char a)
{
    unsigned char texel[4] = {r, g, b, a};
    GLint prev_unit = GL_TEXTURE0, prev_tex = 0;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &prev_unit);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev_tex);
    GLuint t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, texel);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D, (GLuint)prev_tex);
    glActiveTexture((GLenum)prev_unit);
    return t;
}

static GLuint texture_from(const char *path)
{
    size_t n = 0;
    unsigned char *bytes = read_entire_file(path, &n);
    DecodedImage im;
    if (!render_decode_image(bytes, n, &im)) { fprintf(stderr, "decode %s\n", path); exit(1); }
    GLint prev_unit = GL_TEXTURE0, prev_tex = 0;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &prev_unit);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev_tex);
    GLuint t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    GLenum fmt = im.channels == 4 ? GL_RGBA : GL_RGB;
    glTexImage2D(GL_TEXTURE_2D, 0, (GLint)fmt, im.width, im.height, 0, fmt, GL_UNSIGNED_BYTE, im.pixels);
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindTexture(GL_TEXTURE_2D, (GLuint)prev_tex);
    glActiveTexture((GLenum)prev_unit);
    render_free_image(&im);
    free(bytes);
    return t;
}

static double luma(const unsigned char *px, int w, int h, int x, int y)
{
    double sum = 0; int n = 0;
    for (int dy = -4; dy <= 4; ++dy) for (int dx = -4; dx <= 4; ++dx) {
        const unsigned char *p = &px[((h - 1 - (y + dy)) * w + (x + dx)) * 4];
        sum += 0.2126 * p[0] + 0.7152 * p[1] + 0.0722 * p[2]; ++n;
    }
    return sum / n;
}

/* Column-major 4x4 helpers. */
static void perspective(float *m, float fovy, float aspect, float n, float f)
{
    float t = 1.0f / tanf(fovy / 2); for (int i = 0; i < 16; ++i) m[i] = 0;
    m[0] = t / aspect; m[5] = t; m[10] = (f + n) / (n - f); m[11] = -1; m[14] = 2 * f * n / (n - f);
}

static void mat4_mul(float *out, const float *a, const float *b)
{
    for (int i = 0; i < 16; ++i) out[i] = 0;
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r)
            for (int k = 0; k < 4; ++k)
                out[c * 4 + r] += a[k * 4 + r] * b[c * 4 + k];
}

int main(void)
{
    CGLPixelFormatAttribute attributes[] = {kCGLPFAOpenGLProfile, (CGLPixelFormatAttribute)kCGLOGLPVersion_3_2_Core, 0};
    CGLPixelFormatObj pf; GLint npf; CGLContextObj ctx;
    CGLError error = CGLChoosePixelFormat(attributes, &pf, &npf);
    if (error || !pf) { fprintf(stderr, "CGLChoosePixelFormat failed: %s\n", CGLErrorString(error)); return 1; }
    error = CGLCreateContext(pf, NULL, &ctx);
    CGLDestroyPixelFormat(pf);
    if (error) { fprintf(stderr, "CGLCreateContext failed: %s\n", CGLErrorString(error)); return 1; }
    if ((error = CGLSetCurrentContext(ctx))) {
        fprintf(stderr, "CGLSetCurrentContext failed: %s\n", CGLErrorString(error));
        CGLDestroyContext(ctx);
        return 1;
    }

    const int W = 640, H = 640;
    int failures = 0;
    #define EXPECT(cond, what) do { if (!(cond)) { fprintf(stderr, "FAIL: %s\n", what); ++failures; } } while (0)

    GLuint fbo, color, depth;
    glGenFramebuffers(1, &fbo); glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glGenRenderbuffers(1, &color); glBindRenderbuffer(GL_RENDERBUFFER, color); glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, W, H);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, color);
    glGenRenderbuffers(1, &depth); glBindRenderbuffer(GL_RENDERBUFFER, depth); glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, W, H);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth);
    glViewport(0, 0, W, H); glClearColor(3/255.f, 5/255.f, 10/255.f, 1); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST); glEnable(GL_CULL_FACE);

    /* Main body lighting shader pair. */
    GLuint prog = glCreateProgram();
    {
        GLuint vs = compile_shader(GL_VERTEX_SHADER, vertex_shader);
        static char fragment_source[sizeof(fragment_shader) + sizeof(fragment_shader_lit) + sizeof(fragment_shader_shadows)];
        snprintf(fragment_source, sizeof(fragment_source), "%s%s%s", fragment_shader, fragment_shader_lit, fragment_shader_shadows);
        GLuint fs = compile_shader(GL_FRAGMENT_SHADER, fragment_source);
        glAttachShader(prog, vs); glAttachShader(prog, fs);
        glBindAttribLocation(prog, 0, "vertexPosition");
        glBindAttribLocation(prog, 1, "vertexTexCoord");
        glBindAttribLocation(prog, 2, "vertexNormal");
        glLinkProgram(prog);
        check_link(prog, "main shader");
        glDetachShader(prog, vs); glDetachShader(prog, fs);
        glDeleteShader(vs); glDeleteShader(fs);
    }

    /* Persistent 1x1 white texture kept bound on unused sampler units so Metal
     * OpenGL never warns about unbound textures. */
    GLuint white_tex = make_solid_tex(255, 255, 255, 255);
    glUseProgram(prog);

    /* 1. Belt shader pair (A121): compile, link, draw a test asteroid quad and
     * verify it lands at the exact screen pixel predicted by render_belt_position. */
    {
        GLuint belt = glCreateProgram();
        GLuint bvs = compile_shader(GL_VERTEX_SHADER, belt_vertex_shader);
        GLuint bfs = compile_shader(GL_FRAGMENT_SHADER, belt_fragment_shader);
        glAttachShader(belt, bvs); glAttachShader(belt, bfs);
        glBindAttribLocation(belt, 0, "vertexPosition");
        glBindAttribLocation(belt, 1, "vertexTexCoord");
        glBindAttribLocation(belt, 2, "vertexNormal");
        glBindAttribLocation(belt, 3, "vertexColor");
        glBindAttribLocation(belt, 5, "vertexTexCoord2");
        glLinkProgram(belt);
        check_link(belt, "belt shader");
        glDetachShader(belt, bvs); glDetachShader(belt, bfs);
        glDeleteShader(bvs); glDeleteShader(bfs);

        RenderBeltBody b = {.a_au = 2.5f, .e = 0.1f, .inclination = 0.12f, .node = 0.4f, .periapsis = 0.8f,
            .mean_anomaly0 = 1.1f, .kind = RENDER_BELT_MAIN};
        float days = 120.0f;
        float mm = (float)render_belt_mean_motion(b.a_au);
        Vec3d pos_au = render_belt_position(&b, days);
        /* Place sunOffset so the asteroid lands right at (0, 0, -5) in view space. */
        float au_units = 10.0f;
        float sun_off[3] = {(float)(-pos_au.x * au_units), (float)(-pos_au.y * au_units), (float)(-pos_au.z * au_units - 5.0)};
        float bp[3], bq[3];
        render_belt_basis(&b, bp, bq);
        float bv[12] = {bp[0],bp[1],bp[2], bp[0],bp[1],bp[2], bp[0],bp[1],bp[2], bp[0],bp[1],bp[2]};
        float buv[8] = {b.a_au,b.e, b.a_au,b.e, b.a_au,b.e, b.a_au,b.e};
        float buv2[8] = {b.mean_anomaly0,mm, b.mean_anomaly0,mm, b.mean_anomaly0,mm, b.mean_anomaly0,mm};
        float bnor[12] = {bq[0],bq[1],bq[2], bq[0],bq[1],bq[2], bq[0],bq[1],bq[2], bq[0],bq[1],bq[2]};
        unsigned char bcol[16] = {
            0, 0, b.kind, 255,
            255, 0, b.kind, 255,
            255, 255, b.kind, 255,
            0, 255, b.kind, 255
        };
        unsigned short bidx[6] = {0, 1, 2, 0, 2, 3};
        GLuint bvao, bvb[6]; glGenVertexArrays(1, &bvao); glBindVertexArray(bvao); glGenBuffers(6, bvb);
        glBindBuffer(GL_ARRAY_BUFFER, bvb[0]); glBufferData(GL_ARRAY_BUFFER, sizeof(bv), bv, GL_STATIC_DRAW); glVertexAttribPointer(0, 3, GL_FLOAT, 0, 0, 0); glEnableVertexAttribArray(0);
        glBindBuffer(GL_ARRAY_BUFFER, bvb[1]); glBufferData(GL_ARRAY_BUFFER, sizeof(buv), buv, GL_STATIC_DRAW); glVertexAttribPointer(1, 2, GL_FLOAT, 0, 0, 0); glEnableVertexAttribArray(1);
        glBindBuffer(GL_ARRAY_BUFFER, bvb[2]); glBufferData(GL_ARRAY_BUFFER, sizeof(bnor), bnor, GL_STATIC_DRAW); glVertexAttribPointer(2, 3, GL_FLOAT, 0, 0, 0); glEnableVertexAttribArray(2);
        glBindBuffer(GL_ARRAY_BUFFER, bvb[3]); glBufferData(GL_ARRAY_BUFFER, sizeof(bcol), bcol, GL_STATIC_DRAW); glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, 0, 0); glEnableVertexAttribArray(3);
        glBindBuffer(GL_ARRAY_BUFFER, bvb[4]); glBufferData(GL_ARRAY_BUFFER, sizeof(buv2), buv2, GL_STATIC_DRAW); glVertexAttribPointer(5, 2, GL_FLOAT, 0, 0, 0); glEnableVertexAttribArray(5);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, bvb[5]); glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(bidx), bidx, GL_STATIC_DRAW);
        float bproj[16]; perspective(bproj, 0.75f, 1.0f, 0.1f, 50.0f);
        glUseProgram(belt);
        glDisable(GL_CULL_FACE); glDisable(GL_DEPTH_TEST);
        glUniformMatrix4fv(uniform_loc(belt, "mvp"), 1, 0, bproj);
        glUniform1f(uniform_loc(belt, "days"), days);
        glUniform3fv(uniform_loc(belt, "sunOffset"), 1, sun_off);
        glUniform1f(uniform_loc(belt, "auUnits"), au_units);
        glUniform2f(uniform_loc(belt, "viewport"), (float)W, (float)H);
        glUniform1f(uniform_loc(belt, "pointSize"), 8.0f);
        glUniform1f(uniform_loc(belt, "focal"), (float)H / (2.0f * tanf(0.75f * 0.5f)));
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, 0);
        unsigned char bpx[4] = {0}, bbg[4] = {0};
        glReadPixels(W / 2, H / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, bpx);
        glReadPixels(10, 10, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, bbg);
        printf("belt quad center rgb: (%u,%u,%u) bg (%u,%u,%u)\n", bpx[0], bpx[1], bpx[2], bbg[0], bbg[1], bbg[2]);
        EXPECT(bpx[0] > 30 && bbg[0] == 0, "belt shader places asteroid quad at render_belt_position");
        glEnable(GL_CULL_FACE); glEnable(GL_DEPTH_TEST);
        glClearColor(3/255.f, 5/255.f, 10/255.f, 1);
        glDeleteBuffers(6, bvb); glDeleteVertexArrays(1, &bvao);
        glDeleteProgram(belt);
    }

    /* 2. Catalogue star shader pair (A165) and telescopic starGain uniform. */
    {
        GLuint stars = glCreateProgram();
        GLuint svs = compile_shader(GL_VERTEX_SHADER, star_vertex_shader);
        GLuint sfs = compile_shader(GL_FRAGMENT_SHADER, star_fragment_shader);
        glAttachShader(stars, svs); glAttachShader(stars, sfs);
        glBindAttribLocation(stars, 0, "vertexPosition");
        glBindAttribLocation(stars, 1, "vertexTexCoord");
        glBindAttribLocation(stars, 2, "vertexNormal");
        glBindAttribLocation(stars, 3, "vertexColor");
        glLinkProgram(stars);
        check_link(stars, "stars shader");
        glDetachShader(stars, svs); glDetachShader(stars, sfs);
        glDeleteShader(svs); glDeleteShader(sfs);

        GLint loc_star_gain = uniform_loc(stars, "starGain");
        RenderStarLook faint8 = render_star_look(8.0f, 0.65f);
        float sv[12] = {0,0,-1, 0,0,-1, 0,0,-1, 0,0,-1};
        float suv[8] = {-1,-1, 1,-1, 1,1, -1,1};
        float snor[12] = {
            faint8.radius_px * 1.25f, faint8.intensity, 0,
            faint8.radius_px * 1.25f, faint8.intensity, 0,
            faint8.radius_px * 1.25f, faint8.intensity, 0,
            faint8.radius_px * 1.25f, faint8.intensity, 0
        };
        unsigned char scol[16] = {
            (unsigned char)(faint8.r * 255), (unsigned char)(faint8.g * 255), (unsigned char)(faint8.b * 255), 255,
            (unsigned char)(faint8.r * 255), (unsigned char)(faint8.g * 255), (unsigned char)(faint8.b * 255), 255,
            (unsigned char)(faint8.r * 255), (unsigned char)(faint8.g * 255), (unsigned char)(faint8.b * 255), 255,
            (unsigned char)(faint8.r * 255), (unsigned char)(faint8.g * 255), (unsigned char)(faint8.b * 255), 255
        };
        unsigned short sidx[6] = {0, 1, 2, 0, 2, 3};
        GLuint svao, svb[5]; glGenVertexArrays(1, &svao); glBindVertexArray(svao); glGenBuffers(5, svb);
        glBindBuffer(GL_ARRAY_BUFFER, svb[0]); glBufferData(GL_ARRAY_BUFFER, sizeof(sv), sv, GL_STATIC_DRAW); glVertexAttribPointer(0, 3, GL_FLOAT, 0, 0, 0); glEnableVertexAttribArray(0);
        glBindBuffer(GL_ARRAY_BUFFER, svb[1]); glBufferData(GL_ARRAY_BUFFER, sizeof(suv), suv, GL_STATIC_DRAW); glVertexAttribPointer(1, 2, GL_FLOAT, 0, 0, 0); glEnableVertexAttribArray(1);
        glBindBuffer(GL_ARRAY_BUFFER, svb[2]); glBufferData(GL_ARRAY_BUFFER, sizeof(snor), snor, GL_STATIC_DRAW); glVertexAttribPointer(2, 3, GL_FLOAT, 0, 0, 0); glEnableVertexAttribArray(2);
        glBindBuffer(GL_ARRAY_BUFFER, svb[3]); glBufferData(GL_ARRAY_BUFFER, sizeof(scol), scol, GL_STATIC_DRAW); glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, 0, 0); glEnableVertexAttribArray(3);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, svb[4]); glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(sidx), sidx, GL_STATIC_DRAW);
        float sproj[16]; perspective(sproj, 0.75f, 1.0f, 0.1f, 50.0f);
        glUseProgram(stars);
        glDisable(GL_CULL_FACE); glDisable(GL_DEPTH_TEST);
        glUniformMatrix4fv(uniform_loc(stars, "mvp"), 1, 0, sproj);
        glUniform3f(uniform_loc(stars, "eye"), 0, 0, 0);
        glUniform1f(uniform_loc(stars, "radius"), 10.0f);
        glUniform2f(uniform_loc(stars, "viewport"), (float)W, (float)H);
        glUniform1f(uniform_loc(stars, "pixelScale"), 2.0f);
        glClearColor(0, 0, 0, 1);
        unsigned char spx1[4] = {0}, spx35[4] = {0};
        glUniform1f(loc_star_gain, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, 0);
        glReadPixels(W / 2, H / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, spx1);
        glUniform1f(loc_star_gain, 3.5f);
        glClear(GL_COLOR_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, 0);
        glReadPixels(W / 2, H / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, spx35);
        double star_wide = 0.2126 * spx1[0] + 0.7152 * spx1[1] + 0.0722 * spx1[2];
        double star_tele = 0.2126 * spx35[0] + 0.7152 * spx35[1] + 0.0722 * spx35[2];
        printf("V=8 star luma: gain1 %.0f gain3.5 %.0f\n", star_wide, star_tele);
        EXPECT(star_wide > 10.0 && star_wide < 40.0 && star_tele > 75.0 && star_tele > star_wide * 2.5,
            "telescopic starGain lifts V=8 star cleanly");
        glEnable(GL_CULL_FACE); glEnable(GL_DEPTH_TEST);
        glClearColor(3/255.f, 5/255.f, 10/255.f, 1);
        glDeleteBuffers(5, svb); glDeleteVertexArrays(1, &svao);
        glDeleteProgram(stars);
        glUseProgram(prog);
    }

    int slices = 96, rings = 48;
    size_t nv = render_sphere_vertex_count(slices, rings), ni = render_sphere_index_count(slices, rings);
    float *pos = xmalloc(nv * 12), *nor = xmalloc(nv * 12), *uv = xmalloc(nv * 8);
    unsigned short *idx = xmalloc(ni * 2);
    render_build_sphere(slices, rings, pos, nor, uv, idx);
    GLuint vao, vb[4]; glGenVertexArrays(1, &vao); glBindVertexArray(vao); glGenBuffers(4, vb);
    glBindBuffer(GL_ARRAY_BUFFER, vb[0]); glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(nv * 12), pos, GL_STATIC_DRAW); glVertexAttribPointer(0, 3, GL_FLOAT, 0, 0, 0); glEnableVertexAttribArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, vb[1]); glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(nv * 8), uv, GL_STATIC_DRAW); glVertexAttribPointer(1, 2, GL_FLOAT, 0, 0, 0); glEnableVertexAttribArray(1);
    glBindBuffer(GL_ARRAY_BUFFER, vb[2]); glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(nv * 12), nor, GL_STATIC_DRAW); glVertexAttribPointer(2, 3, GL_FLOAT, 0, 0, 0); glEnableVertexAttribArray(2);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, vb[3]); glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)(ni * 2), idx, GL_STATIC_DRAW);

    GLuint earth_day = texture_from("assets/textures/earth_day.jpg");
    GLuint earth_night = texture_from("assets/textures/earth_night.jpg");
    GLuint saturn_ring_tex = texture_from("assets/textures/saturn_ring.png");
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, earth_day);
    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, earth_night);
    glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, saturn_ring_tex);
    glUniform1i(uniform_loc(prog, "texture0"), 0);
    glUniform1i(uniform_loc(prog, "texture1"), 1);
    glUniform1i(uniform_loc(prog, "texture2"), 2);

    GLint u_mvp = uniform_loc(prog, "mvp");
    GLint u_model = uniform_loc(prog, "matModel");
    GLint u_normal = uniform_loc(prog, "matNormal");
    GLint u_diffuse = uniform_loc(prog, "colDiffuse");
    GLint u_mode = uniform_loc(prog, "mode");
    GLint u_light = uniform_loc(prog, "lightDir");
    GLint u_view_local = uniform_loc(prog, "viewLocal");
    GLint u_atmo = uniform_loc(prog, "atmosphere");
    GLint u_night = uniform_loc(prog, "nightLights");
    GLint u_ring_sh = uniform_loc(prog, "ringShadow");
    GLint u_body_r = uniform_loc(prog, "bodyRadius");
    GLint u_ring_n = uniform_loc(prog, "ringNormal");
    GLint u_ring_rad = uniform_loc(prog, "ringRadii");
    GLint u_ring_dust = uniform_loc(prog, "ringDust");
    GLint u_occ = uniform_loc(prog, "occluders");
    GLint u_occ_cnt = uniform_loc(prog, "occluderCount");
    GLint u_sun_r = uniform_loc(prog, "sunRadius");
    GLint u_shine = uniform_loc(prog, "shine");
    GLint u_shine_col = uniform_loc(prog, "shineColor");
    GLint u_cloud_sh = uniform_loc(prog, "cloudShadow");
    GLint u_relief = uniform_loc(prog, "relief");
    GLint u_ice = uniform_loc(prog, "iceSheen");

    /* 3. Earth at the origin (and far-offset precision check): camera on +Z,
     * Sun toward +X/+Z. */
    float proj[16]; perspective(proj, 0.75f, 1.0f, 0.1f, 50.0f);
    float view[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,-3.2f,1};
    float mvp[16]; mat4_mul(mvp, proj, view);
    float a = -(90.0f + 30.0f) * 3.14159265f / 180.0f;
    float model[16] = {cosf(a),0,-sinf(a),0, 0,1,0,0, sinf(a),0,cosf(a),0, 0,0,0,1};
    float mvp2[16]; mat4_mul(mvp2, mvp, model);

    glUniformMatrix4fv(u_mvp, 1, 0, mvp2);
    glUniformMatrix4fv(u_model, 1, 0, model);
    glUniformMatrix4fv(u_normal, 1, 0, model);
    glUniform4f(u_diffuse, 1, 1, 1, 1);
    glUniform1f(u_mode, 0.0f);
    float lx = 0.80f, lz = 0.60f;
    glUniform3f(u_light, lx, 0.0f, lz);
    glUniform3f(u_view_local, 0, 0, 3.2f);
    RenderAtmosphere air = render_atmosphere_for_body(BODY_ID_EARTH);
    glUniform4f(u_atmo, air.r, air.g, air.b, air.strength);
    glUniform1f(u_night, 1.0f);
    glUniform1f(u_ring_sh, 0.0f);
    glUniform1f(u_body_r, 1.0f);
    glUniform3f(u_ring_n, 0.0f, 1.0f, 0.0f);
    glUniform2f(u_ring_rad, 1.15f, 2.42f);
    glUniform1f(u_ring_dust, 0.05f);
    glUniform4f(u_shine, 0, 1, 0, 0);
    glUniform3f(u_shine_col, 1, 1, 1);
    glUniform1f(u_cloud_sh, 0.0f);
    glUniform1f(u_relief, 0.0f);
    glUniform1f(u_ice, 0.0f);
    glUniform1f(u_sun_r, 0.0047f);

    unsigned char *eclipsed = xmalloc((size_t)W * H * 4);
    {
        /* Eclipse (SPEC A111): body-local caster offset 10 units sunward, radius 2. */
        float caster[4] = {lx * 10.0f, 0.0f, lz * 10.0f, 2.0f};
        glUniform4fv(u_occ, 1, caster);
        glUniform1f(u_occ_cnt, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, eclipsed);
        glUniform1f(u_occ_cnt, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
    }

    unsigned char *px = xmalloc((size_t)W * H * 4);
    glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px);
    if (glGetError() != GL_NO_ERROR) { fputs("GL error during render\n", stderr); return 1; }
    #define LUMA(x, y) luma(px, W, H, (x), (y))
    double background = LUMA(20, 20), day = LUMA(400, 330), night = LUMA(150, 330), glint = LUMA(453, 318);
    double africa_r = 0, africa_b = 0;
    for (int dy = -6; dy <= 6; ++dy) for (int dx = -6; dx <= 6; ++dx) {
        const unsigned char *p = &px[((H - 1 - (300 + dy)) * W + (290 + dx)) * 4];
        africa_r += p[0]; africa_b += p[2];
    }
    double eclipsed_day = luma(eclipsed, W, H, 400, 330);
    printf("GL %s | background %.0f day %.0f night %.0f glint %.0f eclipsed %.0f\n", glGetString(GL_VERSION), background, day, night, glint, eclipsed_day);
    EXPECT(background < 20, "space behind the planet stays dark");
    EXPECT(day > night * 1.8, "the sunward side is clearly brighter than the far side (Lambert lighting)");
    EXPECT(glint > day, "the ocean sun glint is brighter than the surrounding sea");
    EXPECT(eclipsed_day < day * 0.35, "a sunward caster puts the day side in umbra (eclipse shadows)");
    EXPECT(africa_r > africa_b, "30 E faces the camera: central Africa reads land-coloured, so the map is not mirrored");

    /* 4. Airless regolith (A160): lunar-Lambert stays bright to the limb. */
    {
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, white_tex);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, white_tex);
        glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, white_tex);
        glUniform4f(u_atmo, 0, 0, 0, 0);
        glUniform1f(u_night, 0.0f);
        glUniform3f(u_light, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        unsigned char *airless = xmalloc((size_t)W * H * 4);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, airless);
        double centre = luma(airless, W, H, 320, 320), limb = luma(airless, W, H, 320 + 241, 320);
        printf("airless full phase: centre %.0f limb %.0f\n", centre, limb);
        EXPECT(limb > centre * 0.85, "an airless body at full phase stays bright to its limb (lunar-Lambert)");
        free(airless);
    }

    /* 5. SHADE_HALO (mode = 5) hugs outer limb and dims under eclipse. */
    {
        unsigned char *halo_px = xmalloc((size_t)W * H * 4), *halo_ecl = xmalloc((size_t)W * H * 4);
        float halo_scale = 1.035f;
        float halo_model[16] = {halo_scale,0,0,0, 0,halo_scale,0,0, 0,0,halo_scale,0, 0,0,0,1};
        float halo_mvp[16]; mat4_mul(halo_mvp, mvp, halo_model);
        glUniformMatrix4fv(u_mvp, 1, 0, halo_mvp);
        glUniformMatrix4fv(u_model, 1, 0, halo_model);
        glUniformMatrix4fv(u_normal, 1, 0, halo_model);
        glUniform1f(u_mode, 5.0f);
        RenderAtmosphere titan = render_atmosphere_for_body(BODY_ID_TITAN);
        glUniform4f(u_atmo, titan.r, titan.g, titan.b, titan.strength);
        glUniform3f(u_light, lx, 0.0f, lz);
        glUniform1f(u_occ_cnt, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, halo_px);

        float caster[4] = {lx * 10.0f, 0.0f, lz * 10.0f, 2.0f};
        glUniform4fv(u_occ, 1, caster);
        glUniform1f(u_occ_cnt, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, halo_ecl);

        double outer_limb = luma(halo_px, W, H, 588, 320), inner_disc = luma(halo_px, W, H, 540, 320);
        double eclipsed_limb = luma(halo_ecl, W, H, 588, 320);
        printf("halo: limb %.0f inner %.0f eclipsed %.0f\n", outer_limb, inner_disc, eclipsed_limb);
        EXPECT(outer_limb > 25 && inner_disc < outer_limb * 0.25, "SHADE_HALO hugs the outer limb without an interior ring blowout");
        EXPECT(eclipsed_limb < 6, "SHADE_HALO dims during an eclipse");
        free(halo_px); free(halo_ecl);
    }

    /* 6. SHADE_CLOUDS (mode = 2) + overcast cloud masking on real earth_day & earth_night. */
    {
        glUniformMatrix4fv(u_mvp, 1, 0, mvp2);
        glUniformMatrix4fv(u_model, 1, 0, model);
        glUniformMatrix4fv(u_normal, 1, 0, model);
        glUniform1f(u_mode, 2.0f);
        glUniform4f(u_atmo, air.r, air.g, air.b, air.strength);
        glUniform3f(u_light, lx, 0.0f, lz);
        glUniform1f(u_occ_cnt, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        unsigned char *clouds_lit = xmalloc((size_t)W * H * 4), *clouds_ecl = xmalloc((size_t)W * H * 4);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, clouds_lit);
        float caster[4] = {lx * 10.0f, 0.0f, lz * 10.0f, 2.0f};
        glUniform4fv(u_occ, 1, caster);
        glUniform1f(u_occ_cnt, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, clouds_ecl);
        double cloud_day = luma(clouds_lit, W, H, 400, 330), cloud_eclipsed = luma(clouds_ecl, W, H, 400, 330);
        printf("clouds: day %.0f eclipsed %.0f\n", cloud_day, cloud_eclipsed);
        EXPECT(cloud_day > 120 && cloud_eclipsed < 25, "SHADE_CLOUDS dims in eclipse umbra");

        glUniform1f(u_mode, 0.0f);
        glUniform1f(u_occ_cnt, 0.0f);
        glUniform1f(u_night, 1.0f);
        glUniform1f(u_cloud_sh, 1.0f);
        glUniform1f(u_body_r, 1.0f);
        glUniform3f(u_ring_n, 0.0f, 1.0f, 0.0f);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, earth_day);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, earth_night);
        glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, white_tex);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        unsigned char *cloudy_earth = xmalloc((size_t)W * H * 4);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, cloudy_earth);

        glUniform1f(u_cloud_sh, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        unsigned char *clear_earth = xmalloc((size_t)W * H * 4);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, clear_earth);
        double cloudy_glint = luma(cloudy_earth, W, H, 453, 318), clear_glint = luma(clear_earth, W, H, 453, 318);
        /* Measure night-side sum over real city lights (x in [70..170], y in [220..420]). */
        double clear_city = 0, cloudy_city = 0;
        for (int y = 220; y <= 420; y += 2) for (int x = 70; x <= 170; x += 2) {
            const unsigned char *pc = &clear_earth[((H - 1 - y) * W + x) * 4];
            const unsigned char *po = &cloudy_earth[((H - 1 - y) * W + x) * 4];
            clear_city += pc[0] + pc[1] + pc[2];
            cloudy_city += po[0] + po[1] + po[2];
        }
        printf("cloud masking: glint clear %.0f cloudy %.0f | real city lights clear %.0f cloudy %.0f\n",
            clear_glint, cloudy_glint, clear_city, cloudy_city);
        EXPECT(cloudy_glint < clear_glint * 0.4, "overcast clouds suppress Earth ocean specular glint");
        EXPECT(cloudy_city < clear_city * 0.85, "overcast clouds attenuate real Earth night city lights");
        free(clouds_lit); free(clouds_ecl); free(cloudy_earth); free(clear_earth);
    }

    /* 7. Per-axis texture wrap on Uranus north pole. */
    {
        GLuint uranus = texture_from("assets/textures/uranus.jpg");
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, uranus);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, white_tex);
        glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, white_tex);
        glActiveTexture(GL_TEXTURE0);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        float pole_model[16] = {1,0,0,0, 0,0,1,0, 0,-1,0,0, 0,0,0,1};
        float pole_mvp[16]; mat4_mul(pole_mvp, mvp, pole_model);
        glUniformMatrix4fv(u_mvp, 1, 0, pole_mvp);
        glUniformMatrix4fv(u_model, 1, 0, pole_model);
        glUniformMatrix4fv(u_normal, 1, 0, pole_model);
        glUniform1f(u_mode, 0.0f);
        glUniform1f(u_night, 0.0f);
        glUniform1f(u_cloud_sh, 0.0f);
        RenderAtmosphere uair = render_atmosphere_for_body(BODY_ID_URANUS);
        glUniform4f(u_atmo, uair.r, uair.g, uair.b, uair.strength);
        glUniform3f(u_light, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        unsigned char *uranus_px = xmalloc((size_t)W * H * 4);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, uranus_px);
        double pole_luma = luma(uranus_px, W, H, 320, 320), ring_luma = luma(uranus_px, W, H, 355, 320);
        printf("uranus pole: center %.0f near-pole %.0f\n", pole_luma, ring_luma);
        EXPECT(pole_luma >= ring_luma - 5, "clamped T wrap eliminates Uranus north-pole dark spot");
        free(uranus_px); glDeleteTextures(1, &uranus);
    }

    /* 8. Sun photosphere (mode = 1) + SHADE_SKY (mode = 4) + Saturn rings (mode = 3)
     * + Saturn planet-surface ring shadow (mode = 0) + icy sheen + anti-solar NaN guard
     * + Vesta relief delta + night-side Lommel-Seeliger guard + Mars nGeom guard. */
    {
        GLuint gray_tex = make_solid_tex(200, 200, 200, 255);
        GLuint sun_tex = texture_from("assets/textures/sun.jpg");
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, sun_tex);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, white_tex);
        glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, white_tex);
        glUniformMatrix4fv(u_mvp, 1, 0, mvp2);
        glUniformMatrix4fv(u_model, 1, 0, model);
        glUniformMatrix4fv(u_normal, 1, 0, model);
        glUniform1f(u_mode, 1.0f);
        glUniform1f(u_night, 0.0f);
        glUniform1f(u_ring_sh, 0.0f);
        glUniform1f(u_cloud_sh, 0.0f);
        glUniform1f(u_relief, 0.0f);
        glUniform1f(u_occ_cnt, 0.0f);
        glUniform4f(u_atmo, 0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        unsigned char *sun_px = xmalloc((size_t)W * H * 4);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, sun_px);
        double sun_center = luma(sun_px, W, H, 320, 320), sun_limb = luma(sun_px, W, H, 320 + 250, 320);
        printf("sun photosphere: center %.0f limb %.0f\n", sun_center, sun_limb);
        EXPECT(sun_center > sun_limb * 1.15 && sun_limb > 60, "Sun photosphere keeps center-to-limb darkening");
        free(sun_px); glDeleteTextures(1, &sun_tex);

        /* SHADE_SKY (mode = 4): JPEG grain below 0.035 clamps to black; bright stars stay bright. */
        GLuint grain_tex = make_solid_tex(5, 5, 5, 255);
        GLuint bright_tex = make_solid_tex(230, 230, 230, 255);
        glUniform1f(u_mode, 4.0f);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, grain_tex);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        unsigned char sky_grain[4] = {255, 255, 255, 255}, sky_star[4] = {0};
        glReadPixels(W / 2, H / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, sky_grain);
        glBindTexture(GL_TEXTURE_2D, bright_tex);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        glReadPixels(W / 2, H / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, sky_star);
        printf("SHADE_SKY: grain (%u,%u,%u) bright (%u,%u,%u)\n",
            sky_grain[0], sky_grain[1], sky_grain[2], sky_star[0], sky_star[1], sky_star[2]);
        EXPECT(sky_grain[0] == 0 && sky_grain[1] == 0 && sky_grain[2] == 0, "SHADE_SKY crushes dark JPEG grain to black");
        EXPECT(sky_star[0] > 200, "SHADE_SKY preserves bright Milky Way stars");
        glDeleteTextures(1, &grain_tex); glDeleteTextures(1, &bright_tex);

        /* Saturn rings (mode = 3). */
        int rseg = 64;
        size_t rnv = render_ring_vertex_count(rseg), rni = render_ring_index_count(rseg);
        float *rpos = xmalloc(rnv * 12), *rnor = xmalloc(rnv * 12), *ruv = xmalloc(rnv * 8);
        unsigned short *ridx = xmalloc(rni * 2);
        render_build_ring(rseg, 1.15f, 2.42f, rpos, rnor, ruv, ridx);
        GLuint rvao, rvb[4]; glGenVertexArrays(1, &rvao); glBindVertexArray(rvao); glGenBuffers(4, rvb);
        glBindBuffer(GL_ARRAY_BUFFER, rvb[0]); glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(rnv * 12), rpos, GL_STATIC_DRAW); glVertexAttribPointer(0, 3, GL_FLOAT, 0, 0, 0); glEnableVertexAttribArray(0);
        glBindBuffer(GL_ARRAY_BUFFER, rvb[1]); glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(rnv * 8), ruv, GL_STATIC_DRAW); glVertexAttribPointer(1, 2, GL_FLOAT, 0, 0, 0); glEnableVertexAttribArray(1);
        glBindBuffer(GL_ARRAY_BUFFER, rvb[2]); glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(rnv * 12), rnor, GL_STATIC_DRAW); glVertexAttribPointer(2, 3, GL_FLOAT, 0, 0, 0); glEnableVertexAttribArray(2);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, rvb[3]); glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)(rni * 2), ridx, GL_STATIC_DRAW);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, saturn_ring_tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        float tilt = -45.0f * 3.14159265f / 180.0f;
        float rmod[16] = {1,0,0,0, 0,cosf(tilt),sinf(tilt),0, 0,-sinf(tilt),cosf(tilt),0, 0,0,0,1};
        float rview[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,-6.0f,1};
        float rmvp[16], rmvp2[16];
        mat4_mul(rmvp, proj, rview);
        mat4_mul(rmvp2, rmvp, rmod);
        glDisable(GL_CULL_FACE);
        glUniformMatrix4fv(u_mvp, 1, 0, rmvp2);
        glUniformMatrix4fv(u_model, 1, 0, rmod);
        glUniformMatrix4fv(u_normal, 1, 0, rmod);
        glUniform3f(u_view_local, 0, 0, 6.0f);
        glUniform1f(u_mode, 3.0f);
        glUniform1f(u_ring_sh, 1.0f);
        glUniform1f(u_body_r, 1.0f);
        glUniform1f(u_ring_dust, 0.05f);
        glUniform3f(u_light, 0.90f, 0.0f, 0.436f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)rni, GL_UNSIGNED_SHORT, 0);
        unsigned char *ring_side = xmalloc((size_t)W * H * 4);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, ring_side);
        glUniform3f(u_light, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)rni, GL_UNSIGNED_SHORT, 0);
        unsigned char *ring_opp = xmalloc((size_t)W * H * 4);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, ring_opp);
        glUniform3f(u_light, 0.0f, 0.50f, 0.866f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)rni, GL_UNSIGNED_SHORT, 0);
        unsigned char *ring_sh = xmalloc((size_t)W * H * 4);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, ring_sh);
        glUniform3f(u_light, 0.99824f, -0.04194f, 0.04194f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)rni, GL_UNSIGNED_SHORT, 0);
        unsigned char *ring_low = xmalloc((size_t)W * H * 4);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, ring_low);
        double b_side = luma(ring_side, W, H, 320 + 242, 320), b_opp = luma(ring_opp, W, H, 320 + 242, 320);
        double b_lit_ansa = luma(ring_sh, W, H, 320 + 242, 320), b_umbra = luma(ring_sh, W, H, 320, 320 + 141);
        double b_low34 = luma(ring_low, W, H, 320 + 242, 320);
        const unsigned char *bp = &ring_opp[((H - 1 - 320) * W + (320 + 242)) * 4];
        printf("saturn B-ring: side %.0f opp %.0f low3.4 %.0f ansa %.0f umbra %.0f rgb (%u,%u,%u)\n",
            b_side, b_opp, b_low34, b_lit_ansa, b_umbra, bp[0], bp[1], bp[2]);
        EXPECT(b_side > 110 && b_opp > b_side * 1.1 && b_opp < 252, "Saturn B-ring calibrated above dull 0.19 with Seeliger opposition surge and no clipping");
        EXPECT(b_low34 > 120, "Saturn icy particles stay luminous at 3.4 deg 2026 solar elevation");
        EXPECT(bp[0] > bp[2], "Saturn ring renders warm icy cream/tan");
        EXPECT(b_lit_ansa > 100 && b_umbra < b_lit_ansa * 0.2, "Saturn casts crisp ring shadow behind planet");
        free(ring_side); free(ring_opp); free(ring_sh); free(ring_low);
        glDeleteBuffers(4, rvb); glDeleteVertexArrays(1, &rvao);
        free(rpos); free(rnor); free(ruv); free(ridx);
        glEnable(GL_CULL_FACE);

        /* Saturn ring shadow cast ON Saturn's southern hemisphere (mode = 0, ringShadow = 1). */
        glBindVertexArray(vao);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, gray_tex);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, white_tex);
        glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, saturn_ring_tex);
        glUniformMatrix4fv(u_mvp, 1, 0, mvp2);
        glUniformMatrix4fv(u_model, 1, 0, model);
        glUniformMatrix4fv(u_normal, 1, 0, model);
        glUniform3f(u_view_local, 0, 0, 3.2f);
        glUniform1f(u_mode, 0.0f);
        glUniform1f(u_ring_sh, 1.0f);
        glUniform1f(u_body_r, 1.0f);
        glUniform3f(u_ring_n, 0.0f, 1.0f, 0.0f);
        glUniform2f(u_ring_rad, 1.15f, 2.42f);
        RenderAtmosphere sat_air = render_atmosphere_for_body(BODY_ID_SATURN);
        glUniform4f(u_atmo, sat_air.r, sat_air.g, sat_air.b, sat_air.strength);
        /* Sun elevated 25 deg north (+Y, +Z): casts ring shadow across southern disc (y > 320). */
        glUniform3f(u_light, 0.0f, 0.4226f, 0.9063f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        unsigned char *ring_on_planet = xmalloc((size_t)W * H * 4);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, ring_on_planet);
        /* Compare with ringShadow = 0 (dusty ring skips surface shadow). */
        glUniform1f(u_ring_sh, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        unsigned char *no_ring_sh = xmalloc((size_t)W * H * 4);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, no_ring_sh);
        double sat_sh_min = 255.0, sat_nosh_at_min = 255.0;
        for (int y = 340; y <= 520; y += 4) {
            double v_sh = luma(ring_on_planet, W, H, 320, y);
            if (v_sh < sat_sh_min) { sat_sh_min = v_sh; sat_nosh_at_min = luma(no_ring_sh, W, H, 320, y); }
        }
        printf("ring shadow on planet: shadowed %.0f unshadowed %.0f\n", sat_sh_min, sat_nosh_at_min);
        EXPECT(sat_sh_min < sat_nosh_at_min * 0.65, "ringShadow=1 casts a clear shadow band across Saturn's disc");
        free(ring_on_planet); free(no_ring_sh);

        /* Icy sheen (iceSheen > 0) vs matte (0) on sphere VAO. */
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, gray_tex);
        glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, white_tex);
        glUniform4f(u_atmo, 0, 0, 0, 0);
        glUniform3f(u_light, lx, 0.0f, lz);
        glUniform1f(u_ice, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        unsigned char *matte_px = xmalloc((size_t)W * H * 4);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, matte_px);
        glUniform1f(u_ice, render_icy_sheen_for_body(BODY_ID_ENCELADUS));
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        unsigned char *icy_px = xmalloc((size_t)W * H * 4);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, icy_px);
        double matte_spec = luma(matte_px, W, H, 453, 318), icy_spec = luma(icy_px, W, H, 453, 318);
        printf("icy sheen: matte %.0f enceladus %.0f\n", matte_spec, icy_spec);
        EXPECT(icy_spec > matte_spec + 4.0, "iceSheen adds subtle specular glint at icy specular angle");
        free(matte_px); free(icy_px);

        /* Anti-solar opposition (lightDir = -v at disc center): Earth glint and
         * iceSheen must never produce NaN corruption. */
        glUniform3f(u_light, 0.0f, 0.0f, -1.0f);
        glUniform1f(u_night, 1.0f);
        glUniform1f(u_ice, 0.45f);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, earth_day);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, make_solid_tex(0, 0, 0, 255));
        GLuint black_tex = 0; glGetIntegerv(GL_TEXTURE_BINDING_2D, (GLint *)&black_tex);
        glClearColor(0.5f, 0.5f, 0.5f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        unsigned char opp_px[4] = {255, 255, 255, 255};
        glReadPixels(W / 2, H / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, opp_px);
        printf("anti-solar opposition center rgb: (%u,%u,%u)\n", opp_px[0], opp_px[1], opp_px[2]);
        EXPECT(opp_px[0] < 30 && opp_px[1] < 30 && opp_px[2] < 30,
            "anti-solar lightDir + v == 0 stays dark and NaN-free for Earth and iceSheen");
        glClearColor(3/255.f, 5/255.f, 10/255.f, 1);
        glUniform1f(u_night, 0.0f);
        glUniform1f(u_ice, 0.0f);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, white_tex);
        glDeleteTextures(1, &black_tex);

        /* Vesta Dawn DTM relief map: compare relief=0 vs relief=1 along the
         * terminator so a broken relief branch cannot pass silently. */
        GLuint vesta_alb = texture_from("assets/textures/vesta.jpg");
        GLuint vesta_rel = texture_from("assets/textures/vesta_relief.jpg");
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, vesta_alb);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, vesta_rel);
        glUniform3f(u_light, lx, 0.0f, lz);
        glUniform3f(u_ring_n, 0.0f, 1.0f, 0.0f);
        glUniform4f(u_atmo, 0, 0, 0, 0);
        glUniform1f(u_relief, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        unsigned char *vesta_flat = xmalloc((size_t)W * H * 4);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, vesta_flat);
        glUniform1f(u_relief, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        unsigned char *vesta_px = xmalloc((size_t)W * H * 4);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, vesta_px);
        double v_day = luma(vesta_px, W, H, 400, 320), v_night = luma(vesta_px, W, H, 150, 320);
        double max_term_delta = 0.0;
        for (int y = 200; y <= 440; y += 2) for (int x = 180; x <= 310; x += 2) {
            const unsigned char *p0 = &vesta_flat[((H - 1 - y) * W + x) * 4];
            const unsigned char *p1 = &vesta_px[((H - 1 - y) * W + x) * 4];
            double d = fabs((double)p1[0] - (double)p0[0]);
            if (d > max_term_delta) max_term_delta = d;
        }
        printf("vesta relief: day %.0f night %.0f max-terminator-delta %.0f\n", v_day, v_night, max_term_delta);
        EXPECT(glGetError() == GL_NO_ERROR && v_day > v_night * 2.0, "Vesta Dawn DTM relief renders with day/night contrast");
        EXPECT(max_term_delta >= 8.0, "Vesta relief=1 visibly modulates terminator lighting vs relief=0");
        free(vesta_flat); free(vesta_px);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, white_tex);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, white_tex);
        glDeleteTextures(1, &vesta_rel); glDeleteTextures(1, &vesta_alb);

        /* P0 regression: airless body (Moon/Mercury/Vesta) with steep sunward
         * relief slope (east = +1 -> RGB (255,128,128)) MUST stay dark on the
         * night side even after Lommel-Seeliger regolith shading. */
        GLuint steep_rel = make_solid_tex(255, 128, 128, 255);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, gray_tex);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, steep_rel);
        glUniform1f(u_relief, 1.0f);
        glUniform3f(u_light, 0.98f, 0.0f, 0.20f);
        glUniform4f(u_atmo, 0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        unsigned char *airless_night = xmalloc((size_t)W * H * 4);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, airless_night);
        double crater_night = luma(airless_night, W, H, 150, 320);
        printf("airless steep-slope night luma: %.1f\n", crater_night);
        EXPECT(crater_night < 22.0, "relief night-side terminator guard runs after Lommel-Seeliger");
        free(airless_night);

        /* P1 regression: Mars (relief=1, atmosphere.a=0.18) uses geometric
         * normal nGeom for atmospheric dusk, limb darkening, and Fresnel rim
         * (so a steep slope at disc center does NOT gain false rim glow or dusk). */
        RenderAtmosphere mars_air = render_atmosphere_for_body(BODY_ID_MARS);
        GLuint flat_rel = make_solid_tex(128, 128, 255, 255);
        glUniform4f(u_atmo, mars_air.r, mars_air.g, mars_air.b, mars_air.strength);
        /* Sun at +X/+Z (45 deg): steep east slope tilts almost perpendicular to view (+Z). */
        glUniform3f(u_light, 0.7071f, 0.0f, 0.7071f);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, flat_rel);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        unsigned char mars_flat[4] = {0}, mars_steep[4] = {0};
        glReadPixels(W / 2, H / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, mars_flat);
        /* Tilt normal purely toward +Y (north): dot(n, lightDir) stays identical
         * while dot(n, v) drops toward 0; with nGeom fix, center pixel must match flat! */
        GLuint north_rel = make_solid_tex(128, 250, 150, 255);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, north_rel);
        glUniform3f(u_light, 0.0f, 0.0f, 1.0f);
        /* With lightDir=(0,0,1), tilted north slope lowers ndl slightly, so instead
         * compare red/blue ratio (dusk/rim would shift color if n was used instead of nGeom):
         * at geometric=1, dusk=exp(-(1/0.12)^2)=0 and rim=0 ONLY if nGeom is used! */
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        glReadPixels(W / 2, H / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, mars_steep);
        /* Under flat_rel at lightDir=(0,0,1): gray_tex is neutral R==G==B. */
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, flat_rel);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        glReadPixels(W / 2, H / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, mars_flat);
        printf("mars nGeom check: flat (%u,%u,%u) steep-north (%u,%u,%u)\n",
            mars_flat[0], mars_flat[1], mars_flat[2], mars_steep[0], mars_steep[1], mars_steep[2]);
        /* If steep-north triggered false dusk/rim glow, R - B would jump sharply (>15). */
        EXPECT(abs((int)mars_steep[0] - (int)mars_steep[2]) <= 4,
            "Mars atmospheric dusk/rim uses geometric normal nGeom (no false mid-disc reddening/rim)");
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, white_tex);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, white_tex);
        glDeleteTextures(1, &steep_rel); glDeleteTextures(1, &flat_rel); glDeleteTextures(1, &north_rel);
        glDeleteTextures(1, &gray_tex);
        glUniform1f(u_relief, 0.0f);

        /* 9. Real faint-star SST2 decode & loader rejection (including with valid star_shader.id). */
        size_t faint_len = 0;
        unsigned char *faint_raw = read_entire_file("assets/sky/stars_faint.bin", &faint_len);
        size_t faint_count = 0;
        EXPECT(render_faint_stars_header(faint_raw, faint_len, RENDER_FAINT_STAR_CAPACITY, &faint_count) && faint_count > 30000,
            "pinned SST2 stars_faint.bin header decodes");
        RenderFaintStar *faint_stars = xmalloc(faint_count * sizeof(*faint_stars));
        EXPECT(render_faint_stars_decode(faint_raw, faint_len, faint_stars, faint_count) == faint_count,
            "pinned SST2 stars_faint.bin records decode cleanly");
        free(faint_stars);
        free(faint_raw);

        RenderResources fake_res = {0};
        fake_res.star_shader.id = 1; /* exercise parser path, not early unready return */
        EXPECT(!renderer_load_faint_stars_memory(&fake_res, (const unsigned char *)"BAD!", 4),
            "faint-star loader rejects bad header even when star_shader is ready");
    }

    if (getenv("SOLAR_SHADER_PPM")) {
        FILE *out = fopen(getenv("SOLAR_SHADER_PPM"), "wb");
        if (!out) { fprintf(stderr, "cannot open SOLAR_SHADER_PPM\n"); ++failures; }
        else {
            fprintf(out, "P6 %d %d 255\n", W, H);
            for (int y = H - 1; y >= 0; --y) for (int x = 0; x < W; ++x) fwrite(&px[(y * W + x) * 4], 1, 3, out);
            fclose(out);
        }
    }

    EXPECT(glGetError() == GL_NO_ERROR, "zero GL errors across all native shader checks");

    /* Release every allocation and GL/CGL handle cleanly. */
    free(eclipsed); free(px);
    free(pos); free(nor); free(uv); free(idx);
    glDeleteTextures(1, &earth_day);
    glDeleteTextures(1, &earth_night);
    glDeleteTextures(1, &saturn_ring_tex);
    glDeleteTextures(1, &white_tex);
    glDeleteBuffers(4, vb);
    glDeleteVertexArrays(1, &vao);
    glDeleteProgram(prog);
    glDeleteRenderbuffers(1, &color);
    glDeleteRenderbuffers(1, &depth);
    glDeleteFramebuffers(1, &fbo);
    CGLSetCurrentContext(NULL);
    CGLDestroyContext(ctx);

    if (!failures) puts("native shader smoke test passed");
    return failures ? 1 : 0;
}
