/* Native shader smoke test (macOS): renders Earth offscreen with the real
 * GLSL 330 shader strings, sphere mesh and textures through a CGL OpenGL 3.2+
 * core context (no window needed), then checks the pixels. CI's native job
 * only compiles the shader text; this proves what it actually draws.
 * Run with `make test-native-shaders` (macOS only). */
#define GL_SILENCE_DEPRECATION
#include <OpenGL/OpenGL.h>
#include <OpenGL/gl3.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "render/render_resources.c" /* for the exact shader strings */

static GLuint compile(GLenum type, const char *src)
{
    GLuint s = glCreateShader(type); glShaderSource(s, 1, &src, NULL); glCompileShader(s);
    GLint ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) { char log[2048]; glGetShaderInfoLog(s, 2048, NULL, log); fprintf(stderr, "%s\n", log); exit(1); }
    return s;
}

static GLuint texture_from(const char *path)
{
    FILE *f = fopen(path, "rb"); fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *bytes = malloc((size_t)n); fread(bytes, 1, (size_t)n, f); fclose(f);
    DecodedImage im; if (!render_decode_image(bytes, (size_t)n, &im)) { fprintf(stderr, "decode %s\n", path); exit(1); }
    GLuint t; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, im.channels == 4 ? GL_RGBA : GL_RGB, im.width, im.height, 0, im.channels == 4 ? GL_RGBA : GL_RGB, GL_UNSIGNED_BYTE, im.pixels);
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    render_free_image(&im); free(bytes);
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

int main(void)
{
    CGLPixelFormatAttribute attributes[] = {kCGLPFAOpenGLProfile, (CGLPixelFormatAttribute)kCGLOGLPVersion_3_2_Core, 0};
    CGLPixelFormatObj pf; GLint npf; CGLContextObj ctx;
    /* This target exists to exercise the real shaders, so a missing context
     * is a failure, not a silent pass. */
    CGLError error = CGLChoosePixelFormat(attributes, &pf, &npf);
    if (error || !pf) { fprintf(stderr, "CGLChoosePixelFormat failed: %s\n", CGLErrorString(error)); return 1; }
    error = CGLCreateContext(pf, NULL, &ctx);
    CGLDestroyPixelFormat(pf);
    if (error) { fprintf(stderr, "CGLCreateContext failed: %s\n", CGLErrorString(error)); return 1; }
    if ((error = CGLSetCurrentContext(ctx))) { fprintf(stderr, "CGLSetCurrentContext failed: %s\n", CGLErrorString(error)); return 1; }
    const int W = 640, H = 640;
    GLuint fbo, color, depth; glGenFramebuffers(1, &fbo); glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glGenRenderbuffers(1, &color); glBindRenderbuffer(GL_RENDERBUFFER, color); glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, W, H);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, color);
    glGenRenderbuffers(1, &depth); glBindRenderbuffer(GL_RENDERBUFFER, depth); glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, W, H);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth);
    glViewport(0, 0, W, H); glClearColor(3/255.f, 5/255.f, 10/255.f, 1); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT); glEnable(GL_DEPTH_TEST); glEnable(GL_CULL_FACE);

    GLuint prog = glCreateProgram();
    glAttachShader(prog, compile(GL_VERTEX_SHADER, vertex_shader)); {
        /* The fragment shader spans two literals (C's string-length limit),
         * joined exactly as renderer_resources_init does. */
        static char fragment_source[sizeof(fragment_shader) + sizeof(fragment_shader_lit) + sizeof(fragment_shader_shadows)];
        snprintf(fragment_source, sizeof(fragment_source), "%s%s%s", fragment_shader, fragment_shader_lit, fragment_shader_shadows);
        glAttachShader(prog, compile(GL_FRAGMENT_SHADER, fragment_source));
    }
    glBindAttribLocation(prog, 0, "vertexPosition"); glBindAttribLocation(prog, 1, "vertexTexCoord"); glBindAttribLocation(prog, 2, "vertexNormal");
    glLinkProgram(prog); glUseProgram(prog);
    {
        /* The small-body cloud's shader pair (A121) must compile and link too. */
        GLuint belt = glCreateProgram();
        glAttachShader(belt, compile(GL_VERTEX_SHADER, belt_vertex_shader));
        glAttachShader(belt, compile(GL_FRAGMENT_SHADER, belt_fragment_shader));
        glBindAttribLocation(belt, 0, "vertexPosition"); glBindAttribLocation(belt, 1, "vertexTexCoord");
        glBindAttribLocation(belt, 2, "vertexNormal"); glBindAttribLocation(belt, 5, "vertexTexCoord2");
        glLinkProgram(belt);
        GLint linked = 0; glGetProgramiv(belt, GL_LINK_STATUS, &linked);
        if (!linked) { char log[2048]; glGetProgramInfoLog(belt, 2048, NULL, log); fprintf(stderr, "belt link: %s\n", log); return 1; }
        glDeleteProgram(belt);
        /* So must the catalogue stars' pair (A165) and telescopic starGain uniform. */
        GLuint stars = glCreateProgram();
        glAttachShader(stars, compile(GL_VERTEX_SHADER, star_vertex_shader));
        glAttachShader(stars, compile(GL_FRAGMENT_SHADER, star_fragment_shader));
        glBindAttribLocation(stars, 0, "vertexPosition"); glBindAttribLocation(stars, 1, "vertexTexCoord");
        glBindAttribLocation(stars, 2, "vertexNormal"); glBindAttribLocation(stars, 3, "vertexColor");
        glLinkProgram(stars);
        glGetProgramiv(stars, GL_LINK_STATUS, &linked);
        if (!linked) { char log[2048]; glGetProgramInfoLog(stars, 2048, NULL, log); fprintf(stderr, "stars link: %s\n", log); return 1; }
        GLint loc_star_gain = glGetUniformLocation(stars, "starGain");
        if (loc_star_gain < 0) { fprintf(stderr, "star_vertex_shader missing uniform starGain\n"); return 1; }
        /* Draw one V=8.0 star straight ahead and compare wide-field (1.0) vs telescopic (3.5) gain. */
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
        glUniformMatrix4fv(glGetUniformLocation(stars, "mvp"), 1, 0, sproj);
        glUniform3f(glGetUniformLocation(stars, "eye"), 0, 0, 0);
        glUniform1f(glGetUniformLocation(stars, "radius"), 10.0f);
        glUniform2f(glGetUniformLocation(stars, "viewport"), (float)W, (float)H);
        glUniform1f(glGetUniformLocation(stars, "pixelScale"), 2.0f);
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
        if (!(star_wide > 10.0 && star_wide < 40.0 && star_tele > 75.0 && star_tele > star_wide * 2.5)) {
            fprintf(stderr, "FAIL: telescopic starGain did not lift V=8 star cleanly (wide %.0f tele %.0f)\n", star_wide, star_tele);
            return 1;
        }
        glEnable(GL_CULL_FACE); glEnable(GL_DEPTH_TEST);
        glClearColor(3/255.f, 5/255.f, 10/255.f, 1);
        glDeleteBuffers(5, svb); glDeleteVertexArrays(1, &svao);
        glDeleteProgram(stars);
        glUseProgram(prog);
    }

    int slices = 96, rings = 48; size_t nv = render_sphere_vertex_count(slices, rings), ni = render_sphere_index_count(slices, rings);
    float *pos = malloc(nv * 12), *nor = malloc(nv * 12), *uv = malloc(nv * 8); unsigned short *idx = malloc(ni * 2);
    render_build_sphere(slices, rings, pos, nor, uv, idx);
    GLuint vao, vb[4]; glGenVertexArrays(1, &vao); glBindVertexArray(vao); glGenBuffers(4, vb);
    glBindBuffer(GL_ARRAY_BUFFER, vb[0]); glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(nv * 12), pos, GL_STATIC_DRAW); glVertexAttribPointer(0, 3, GL_FLOAT, 0, 0, 0); glEnableVertexAttribArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, vb[1]); glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(nv * 8), uv, GL_STATIC_DRAW); glVertexAttribPointer(1, 2, GL_FLOAT, 0, 0, 0); glEnableVertexAttribArray(1);
    glBindBuffer(GL_ARRAY_BUFFER, vb[2]); glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(nv * 12), nor, GL_STATIC_DRAW); glVertexAttribPointer(2, 3, GL_FLOAT, 0, 0, 0); glEnableVertexAttribArray(2);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, vb[3]); glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)(ni * 2), idx, GL_STATIC_DRAW);

    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, texture_from("assets/textures/earth_day.jpg"));
    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, texture_from("assets/textures/earth_night.jpg"));
    glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, texture_from("assets/textures/saturn_ring.png"));
    glUniform1i(glGetUniformLocation(prog, "texture0"), 0); glUniform1i(glGetUniformLocation(prog, "texture1"), 1); glUniform1i(glGetUniformLocation(prog, "texture2"), 2);

    /* Earth at the origin, camera on +Z, Sun toward +X/+Z: a gibbous phase
     * with the terminator on the left. Model = identity (prime meridian +X). */
    float proj[16]; perspective(proj, 0.75f, 1.0f, 0.1f, 50.0f);
    float view[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,-3.2f,1};
    float mvp[16] = {0}; for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r) for (int k = 0; k < 4; ++k) mvp[c*4+r] += proj[k*4+r] * view[c*4+k];
    /* Rotate the body so longitude 30 E faces the camera (+Z). */
    float a = -(90.0f + 30.0f) * 3.14159265f / 180.0f, model[16] = {cosf(a),0,-sinf(a),0, 0,1,0,0, sinf(a),0,cosf(a),0, 0,0,0,1};
    float mvp2[16] = {0}; for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r) for (int k = 0; k < 4; ++k) mvp2[c*4+r] += mvp[k*4+r] * model[c*4+k];
    glUniformMatrix4fv(glGetUniformLocation(prog, "mvp"), 1, 0, mvp2);
    glUniformMatrix4fv(glGetUniformLocation(prog, "matModel"), 1, 0, model);
    glUniformMatrix4fv(glGetUniformLocation(prog, "matNormal"), 1, 0, model);
    glUniform4f(glGetUniformLocation(prog, "colDiffuse"), 1, 1, 1, 1);
    glUniform1f(glGetUniformLocation(prog, "mode"), 0);
    float lx = 0.80f, lz = 0.60f; glUniform3f(glGetUniformLocation(prog, "lightDir"), lx, 0.0f, lz);
    glUniform3f(glGetUniformLocation(prog, "viewPos"), 0, 0, 3.2f);
    RenderAtmosphere air = render_atmosphere_for_body(BODY_ID_EARTH);
    glUniform4f(glGetUniformLocation(prog, "atmosphere"), air.r, air.g, air.b, air.strength);
    glUniform1f(glGetUniformLocation(prog, "nightLights"), 1);
    glUniform1f(glGetUniformLocation(prog, "ringShadow"), 0);
    glUniform1f(glGetUniformLocation(prog, "occluderCount"), 0);
    glUniform1f(glGetUniformLocation(prog, "sunRadius"), 0.0047f);
    glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
    unsigned char *eclipsed = malloc((size_t)W * H * 4);
    {
        /* Eclipse (SPEC A111): a sphere of radius 2 ten units sunward puts the
         * whole disc in its umbra. Rendered separately, then the main frame
         * is redrawn so the checks below see the uneclipsed Earth. */
        float caster[4] = {lx * 10.0f, 0.0f, lz * 10.0f, 2.0f};
        glUniform4fv(glGetUniformLocation(prog, "occluders"), 1, caster);
        glUniform1f(glGetUniformLocation(prog, "occluderCount"), 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, eclipsed);
        glUniform1f(glGetUniformLocation(prog, "occluderCount"), 0);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
    }

    unsigned char *px = malloc((size_t)W * H * 4); glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px);
    if (glGetError() != GL_NO_ERROR) { fputs("GL error during render\n", stderr); return 1; }
    /* Mean brightness of a small square around (x, y) in image coordinates
     * (y down); glReadPixels rows run bottom-up. */
    #define LUMA(x, y) luma(px, W, H, (x), (y))
    double background = LUMA(20, 20), day = LUMA(400, 330), night = LUMA(150, 330), glint = LUMA(453, 318);
    double africa_r = 0, africa_b = 0;
    for (int dy = -6; dy <= 6; ++dy) for (int dx = -6; dx <= 6; ++dx) {
        const unsigned char *p = &px[((H - 1 - (300 + dy)) * W + (290 + dx)) * 4];
        africa_r += p[0]; africa_b += p[2];
    }
    double eclipsed_day = luma(eclipsed, W, H, 400, 330);
    printf("GL %s | background %.0f day %.0f night %.0f glint %.0f eclipsed %.0f\n", glGetString(GL_VERSION), background, day, night, glint, eclipsed_day);
    int failures = 0;
    #define EXPECT(cond, what) do { if (!(cond)) { fprintf(stderr, "FAIL: %s\n", what); ++failures; } } while (0)
    EXPECT(background < 20, "space behind the planet stays dark");
    EXPECT(day > night * 1.8, "the sunward side is clearly brighter than the far side (Lambert lighting)");
    EXPECT(glint > day, "the ocean sun glint is brighter than the surrounding sea");
    EXPECT(eclipsed_day < day * 0.35, "a sunward caster puts the day side in umbra (eclipse shadows)");
    EXPECT(africa_r > africa_b, "30 E faces the camera: central Africa reads land-coloured, so the map is not mirrored");
    {
        /* Airless regolith (A160): a white airless sphere at full phase (Sun
         * behind the camera) keeps its limb nearly as bright as its centre
         * (lunar-Lambert); pure Lambert would fall to about 0.7 in display
         * values at 0.9 of the disc radius (~268 px here). */
        GLuint white; unsigned char texel[4] = {255, 255, 255, 255};
        glGenTextures(1, &white); glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, white);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, texel);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glUniform4f(glGetUniformLocation(prog, "atmosphere"), 0, 0, 0, 0);
        glUniform1f(glGetUniformLocation(prog, "nightLights"), 0);
        glUniform3f(glGetUniformLocation(prog, "lightDir"), 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        unsigned char *airless = malloc((size_t)W * H * 4);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, airless);
        double centre = luma(airless, W, H, 320, 320), limb = luma(airless, W, H, 320 + 241, 320);
        printf("airless full phase: centre %.0f limb %.0f\n", centre, limb);
        EXPECT(limb > centre * 0.85, "an airless body at full phase stays bright to its limb (lunar-Lambert)");
        free(airless);
        glDeleteTextures(1, &white);
    }
    {
        /* SHADE_HALO (mode = 5) in linear light: hugs outer limb cleanly (no
         * wide detached ring inside the disc) and dims under eclipse shadow. */
        unsigned char *halo_px = malloc((size_t)W * H * 4), *halo_ecl = malloc((size_t)W * H * 4);
        GLuint white; unsigned char texel[4] = {255, 255, 255, 255};
        glGenTextures(1, &white); glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, white);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, texel);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        float halo_scale = 1.035f;
        float halo_model[16] = {halo_scale,0,0,0, 0,halo_scale,0,0, 0,0,halo_scale,0, 0,0,0,1};
        float halo_mvp[16] = {0}; for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r) for (int k = 0; k < 4; ++k) halo_mvp[c*4+r] += mvp[k*4+r] * halo_model[c*4+k];
        glUniformMatrix4fv(glGetUniformLocation(prog, "mvp"), 1, 0, halo_mvp);
        glUniformMatrix4fv(glGetUniformLocation(prog, "matModel"), 1, 0, halo_model);
        glUniformMatrix4fv(glGetUniformLocation(prog, "matNormal"), 1, 0, halo_model);
        glUniform1f(glGetUniformLocation(prog, "mode"), 5.0f);
        RenderAtmosphere titan = render_atmosphere_for_body(BODY_ID_TITAN);
        glUniform4f(glGetUniformLocation(prog, "atmosphere"), titan.r, titan.g, titan.b, titan.strength);
        glUniform3f(glGetUniformLocation(prog, "lightDir"), lx, 0.0f, lz);
        glUniform1f(glGetUniformLocation(prog, "occluderCount"), 0);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, halo_px);

        float caster[4] = {lx * 10.0f, 0.0f, lz * 10.0f, 2.0f};
        glUniform4fv(glGetUniformLocation(prog, "occluders"), 1, caster);
        glUniform1f(glGetUniformLocation(prog, "occluderCount"), 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, halo_ecl);

        double outer_limb = luma(halo_px, W, H, 588, 320), inner_disc = luma(halo_px, W, H, 540, 320);
        double eclipsed_limb = luma(halo_ecl, W, H, 588, 320);
        printf("halo: limb %.0f inner %.0f eclipsed %.0f\n", outer_limb, inner_disc, eclipsed_limb);
        EXPECT(outer_limb > 25 && inner_disc < outer_limb * 0.25, "SHADE_HALO hugs the outer limb without an interior ring blowout");
        EXPECT(eclipsed_limb < 6, "SHADE_HALO dims during an eclipse");
        free(halo_px); free(halo_ecl); glDeleteTextures(1, &white);
    }
    {
        /* SHADE_CLOUDS (mode = 2) dims in eclipse and shows dusk/limb shading;
         * Earth cloud masking suppresses ocean glint and night city lights. */
        GLuint white; unsigned char texel[4] = {255, 255, 255, 255};
        glGenTextures(1, &white); glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, white);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, texel);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glUniformMatrix4fv(glGetUniformLocation(prog, "mvp"), 1, 0, mvp2);
        glUniformMatrix4fv(glGetUniformLocation(prog, "matModel"), 1, 0, model);
        glUniformMatrix4fv(glGetUniformLocation(prog, "matNormal"), 1, 0, model);
        glUniform1f(glGetUniformLocation(prog, "mode"), 2.0f);
        glUniform4f(glGetUniformLocation(prog, "atmosphere"), air.r, air.g, air.b, air.strength);
        glUniform3f(glGetUniformLocation(prog, "lightDir"), lx, 0.0f, lz);
        glUniform1f(glGetUniformLocation(prog, "occluderCount"), 0);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        unsigned char *clouds_lit = malloc((size_t)W * H * 4), *clouds_ecl = malloc((size_t)W * H * 4);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, clouds_lit);
        float caster[4] = {lx * 10.0f, 0.0f, lz * 10.0f, 2.0f};
        glUniform4fv(glGetUniformLocation(prog, "occluders"), 1, caster);
        glUniform1f(glGetUniformLocation(prog, "occluderCount"), 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, clouds_ecl);
        double cloud_day = luma(clouds_lit, W, H, 400, 330), cloud_eclipsed = luma(clouds_ecl, W, H, 400, 330);
        printf("clouds: day %.0f eclipsed %.0f\n", cloud_day, cloud_eclipsed);
        EXPECT(cloud_day > 120 && cloud_eclipsed < 25, "SHADE_CLOUDS dims in eclipse umbra");

        /* Earth glint & night city lights under solid cloud cover (texture2 = white). */
        glUniform1f(glGetUniformLocation(prog, "mode"), 0.0f);
        glUniform1f(glGetUniformLocation(prog, "occluderCount"), 0);
        glUniform1f(glGetUniformLocation(prog, "nightLights"), 1.0f);
        glUniform1f(glGetUniformLocation(prog, "cloudShadow"), 1.0f);
        glUniform1f(glGetUniformLocation(prog, "bodyRadius"), 1.0f);
        glUniform3f(glGetUniformLocation(prog, "ringNormal"), 0.0f, 1.0f, 0.0f);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, texture_from("assets/textures/earth_day.jpg"));
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, white);
        glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, white);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        unsigned char *cloudy_earth = malloc((size_t)W * H * 4);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, cloudy_earth);
        double cloudy_glint = luma(cloudy_earth, W, H, 453, 318), cloudy_night = luma(cloudy_earth, W, H, 85, 320);

        glUniform1f(glGetUniformLocation(prog, "cloudShadow"), 0.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        unsigned char *clear_earth = malloc((size_t)W * H * 4);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, clear_earth);
        double clear_glint = luma(clear_earth, W, H, 453, 318), clear_night = luma(clear_earth, W, H, 85, 320);
        printf("cloud masking: glint clear %.0f cloudy %.0f | night clear %.0f cloudy %.0f\n",
            clear_glint, cloudy_glint, clear_night, cloudy_night);
        EXPECT(cloudy_glint < clear_glint * 0.4, "overcast clouds suppress Earth ocean specular glint");
        EXPECT(cloudy_night < clear_night * 0.7, "overcast clouds attenuate night city lights");
        free(clouds_lit); free(clouds_ecl); free(cloudy_earth); free(clear_earth);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, 0);
        glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, 0);
        glDeleteTextures(1, &white);
    }
    {
        /* Per-axis texture wrap: S repeats in longitude, T clamps at the poles
         * so Uranus's north pole shows no dark spot bled from the south pole. */
        GLuint uranus = texture_from("assets/textures/uranus.jpg");
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, uranus);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, uranus);
        glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, uranus);
        glActiveTexture(GL_TEXTURE0);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        /* Rotate +Y (north pole) toward +Z (camera). */
        float pole_model[16] = {1,0,0,0, 0,0,1,0, 0,-1,0,0, 0,0,0,1};
        float pole_mvp[16] = {0}; for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r) for (int k = 0; k < 4; ++k) pole_mvp[c*4+r] += mvp[k*4+r] * pole_model[c*4+k];
        glUniformMatrix4fv(glGetUniformLocation(prog, "mvp"), 1, 0, pole_mvp);
        glUniformMatrix4fv(glGetUniformLocation(prog, "matModel"), 1, 0, pole_model);
        glUniformMatrix4fv(glGetUniformLocation(prog, "matNormal"), 1, 0, pole_model);
        glUniform1f(glGetUniformLocation(prog, "mode"), 0.0f);
        glUniform1f(glGetUniformLocation(prog, "nightLights"), 0.0f);
        glUniform1f(glGetUniformLocation(prog, "cloudShadow"), 0.0f);
        RenderAtmosphere uair = render_atmosphere_for_body(BODY_ID_URANUS);
        glUniform4f(glGetUniformLocation(prog, "atmosphere"), uair.r, uair.g, uair.b, uair.strength);
        glUniform3f(glGetUniformLocation(prog, "lightDir"), 0.0f, 0.0f, 1.0f);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, uranus);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        unsigned char *uranus_px = malloc((size_t)W * H * 4);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, uranus_px);
        double pole_luma = luma(uranus_px, W, H, 320, 320), ring_luma = luma(uranus_px, W, H, 355, 320);
        printf("uranus pole: center %.0f near-pole %.0f\n", pole_luma, ring_luma);
        EXPECT(pole_luma >= ring_luma - 5, "clamped T wrap eliminates Uranus north-pole dark spot");
        free(uranus_px); glDeleteTextures(1, &uranus);
    }
    {
        /* Milestone C shader checks:
         * 1. Sun photosphere (mode = 1): limb darkening + lifted granulation contrast (0.28).
         * 2. Saturn ring radiance (mode = 3): lit icy cream/tan calibration, tight penumbra,
         *    and Seeliger opposition surge when view aligns with lightDir.
         * 3. Icy Fresnel/Blinn sheen (iceSheen > 0) boosts Europa/Enceladus specular angle. */
        GLuint white; unsigned char texel[4] = {200, 200, 200, 255};
        glGenTextures(1, &white);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, white);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, texel);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, white);
        glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, white);
        glActiveTexture(GL_TEXTURE0);
        GLuint sun_tex = texture_from("assets/textures/sun.jpg");
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, sun_tex);
        glUniformMatrix4fv(glGetUniformLocation(prog, "mvp"), 1, 0, mvp2);
        glUniformMatrix4fv(glGetUniformLocation(prog, "matModel"), 1, 0, model);
        glUniformMatrix4fv(glGetUniformLocation(prog, "matNormal"), 1, 0, model);
        glUniform1f(glGetUniformLocation(prog, "mode"), 1.0f);
        glUniform1f(glGetUniformLocation(prog, "nightLights"), 0.0f);
        glUniform1f(glGetUniformLocation(prog, "ringShadow"), 0.0f);
        glUniform1f(glGetUniformLocation(prog, "cloudShadow"), 0.0f);
        glUniform1f(glGetUniformLocation(prog, "relief"), 0.0f);
        glUniform1f(glGetUniformLocation(prog, "occluderCount"), 0.0f);
        glUniform4f(glGetUniformLocation(prog, "atmosphere"), 0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        unsigned char *sun_px = malloc((size_t)W * H * 4);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, sun_px);
        double sun_center = luma(sun_px, W, H, 320, 320), sun_limb = luma(sun_px, W, H, 320 + 250, 320);
        printf("sun photosphere: center %.0f limb %.0f\n", sun_center, sun_limb);
        EXPECT(sun_center > sun_limb * 1.15 && sun_limb > 60, "Sun photosphere keeps center-to-limb darkening");
        free(sun_px); glDeleteTextures(1, &sun_tex);

        /* Saturn rings (mode = 3) with B-ring texels facing camera (+Z). */
        int rseg = 64;
        size_t rnv = render_ring_vertex_count(rseg), rni = render_ring_index_count(rseg);
        float *rpos = malloc(rnv * 12), *rnor = malloc(rnv * 12), *ruv = malloc(rnv * 8);
        unsigned short *ridx = malloc(rni * 2);
        render_build_ring(rseg, 1.15f, 2.42f, rpos, rnor, ruv, ridx);
        GLuint rvao, rvb[4]; glGenVertexArrays(1, &rvao); glBindVertexArray(rvao); glGenBuffers(4, rvb);
        glBindBuffer(GL_ARRAY_BUFFER, rvb[0]); glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(rnv * 12), rpos, GL_STATIC_DRAW); glVertexAttribPointer(0, 3, GL_FLOAT, 0, 0, 0); glEnableVertexAttribArray(0);
        glBindBuffer(GL_ARRAY_BUFFER, rvb[1]); glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(rnv * 8), ruv, GL_STATIC_DRAW); glVertexAttribPointer(1, 2, GL_FLOAT, 0, 0, 0); glEnableVertexAttribArray(1);
        glBindBuffer(GL_ARRAY_BUFFER, rvb[2]); glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(rnv * 12), rnor, GL_STATIC_DRAW); glVertexAttribPointer(2, 3, GL_FLOAT, 0, 0, 0); glEnableVertexAttribArray(2);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, rvb[3]); glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)(rni * 2), ridx, GL_STATIC_DRAW);
        GLuint ring_tex = texture_from("assets/textures/saturn_ring.png");
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, ring_tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        /* Tilt ring plane so +Z edge tilts toward (+Y, +Z) and -Z back edge sits at (-Y, -Z). */
        float tilt = -45.0f * 3.14159265f / 180.0f;
        float rmod[16] = {1,0,0,0, 0,cosf(tilt),sinf(tilt),0, 0,-sinf(tilt),cosf(tilt),0, 0,0,0,1};
        float rview[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,-6.0f,1};
        float rmvp[16] = {0}, rmvp2[16] = {0};
        for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r) for (int k = 0; k < 4; ++k) rmvp[c*4+r] += proj[k*4+r] * rview[c*4+k];
        for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r) for (int k = 0; k < 4; ++k) rmvp2[c*4+r] += rmvp[k*4+r] * rmod[c*4+k];
        glDisable(GL_CULL_FACE);
        glUniformMatrix4fv(glGetUniformLocation(prog, "mvp"), 1, 0, rmvp2);
        glUniformMatrix4fv(glGetUniformLocation(prog, "matModel"), 1, 0, rmod);
        glUniformMatrix4fv(glGetUniformLocation(prog, "matNormal"), 1, 0, rmod);
        glUniform3f(glGetUniformLocation(prog, "viewPos"), 0, 0, 6.0f);
        glUniform1f(glGetUniformLocation(prog, "mode"), 3.0f);
        glUniform1f(glGetUniformLocation(prog, "ringShadow"), 1.0f);
        glUniform3f(glGetUniformLocation(prog, "bodyCenter"), 0, 0, 0);
        glUniform1f(glGetUniformLocation(prog, "bodyRadius"), 1.0f);
        glUniform1f(glGetUniformLocation(prog, "ringDust"), 0.05f);
        /* Side light vs opposition light vs shadow-casting light (bottom-back B-ring falls in Saturn's shadow). */
        glUniform3f(glGetUniformLocation(prog, "lightDir"), 0.90f, 0.0f, 0.436f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)rni, GL_UNSIGNED_SHORT, 0);
        unsigned char *ring_side = malloc((size_t)W * H * 4);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, ring_side);
        glUniform3f(glGetUniformLocation(prog, "lightDir"), 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)rni, GL_UNSIGNED_SHORT, 0);
        unsigned char *ring_opp = malloc((size_t)W * H * 4);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, ring_opp);
        glUniform3f(glGetUniformLocation(prog, "lightDir"), 0.0f, 0.50f, 0.866f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)rni, GL_UNSIGNED_SHORT, 0);
        unsigned char *ring_sh = malloc((size_t)W * H * 4);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, ring_sh);
        /* Low 3.4 deg 2026 solar elevation above the ring plane (lit side). */
        glUniform3f(glGetUniformLocation(prog, "lightDir"), 0.99824f, -0.04194f, 0.04194f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)rni, GL_UNSIGNED_SHORT, 0);
        unsigned char *ring_low = malloc((size_t)W * H * 4);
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
        glDeleteTextures(1, &ring_tex);
        glDeleteBuffers(4, rvb); glDeleteVertexArrays(1, &rvao);
        free(rpos); free(rnor); free(ruv); free(ridx);
        glEnable(GL_CULL_FACE);

        /* Icy sheen (iceSheen > 0) vs matte (0) on sphere VAO. */
        glBindVertexArray(vao);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, white);
        glUniformMatrix4fv(glGetUniformLocation(prog, "mvp"), 1, 0, mvp2);
        glUniformMatrix4fv(glGetUniformLocation(prog, "matModel"), 1, 0, model);
        glUniformMatrix4fv(glGetUniformLocation(prog, "matNormal"), 1, 0, model);
        glUniform3f(glGetUniformLocation(prog, "viewPos"), 0, 0, 3.2f);
        glUniform1f(glGetUniformLocation(prog, "mode"), 0.0f);
        glUniform1f(glGetUniformLocation(prog, "ringShadow"), 0.0f);
        glUniform3f(glGetUniformLocation(prog, "lightDir"), lx, 0.0f, lz);
        GLint loc_ice = glGetUniformLocation(prog, "iceSheen");
        EXPECT(loc_ice >= 0, "shader exposes iceSheen uniform");
        glUniform1f(loc_ice, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        unsigned char *matte_px = malloc((size_t)W * H * 4);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, matte_px);
        glUniform1f(loc_ice, render_icy_sheen_for_body(BODY_ID_ENCELADUS));
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        unsigned char *icy_px = malloc((size_t)W * H * 4);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, icy_px);
        double matte_spec = luma(matte_px, W, H, 453, 318), icy_spec = luma(icy_px, W, H, 453, 318);
        printf("icy sheen: matte %.0f enceladus %.0f\n", matte_spec, icy_spec);
        EXPECT(icy_spec > matte_spec + 4.0, "iceSheen adds subtle specular glint at icy specular angle");
        free(matte_px); free(icy_px);
        glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, 0);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, 0);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, 0);
        glDeleteTextures(1, &white);

        /* Vesta Dawn DTM relief map (slot 31, C9): loads, decodes and renders
         * cleanly through the tangent-space relief branch (relief = 1). */
        glActiveTexture(GL_TEXTURE0);
        GLuint vesta_alb = texture_from("assets/textures/vesta.jpg");
        glActiveTexture(GL_TEXTURE1);
        GLuint vesta_rel = texture_from("assets/textures/vesta_relief.jpg");
        glUniform1f(glGetUniformLocation(prog, "iceSheen"), 0.0f);
        glUniform1f(glGetUniformLocation(prog, "nightLights"), 0.0f);
        glUniform1f(glGetUniformLocation(prog, "relief"), 1.0f);
        glUniform3f(glGetUniformLocation(prog, "ringNormal"), 0.0f, 1.0f, 0.0f);
        glUniform4f(glGetUniformLocation(prog, "atmosphere"), 0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawElements(GL_TRIANGLES, (GLsizei)ni, GL_UNSIGNED_SHORT, 0);
        unsigned char *vesta_px = malloc((size_t)W * H * 4);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, vesta_px);
        double v_day = luma(vesta_px, W, H, 400, 320), v_night = luma(vesta_px, W, H, 150, 320);
        printf("vesta relief: day %.0f night %.0f\n", v_day, v_night);
        EXPECT(glGetError() == GL_NO_ERROR && v_day > v_night * 2.0, "Vesta Dawn DTM relief renders with day/night contrast");
        free(vesta_px);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, 0); glDeleteTextures(1, &vesta_rel);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, 0); glDeleteTextures(1, &vesta_alb);
        glUniform1f(glGetUniformLocation(prog, "relief"), 0.0f);

        /* Faint-star loader rejects invalid/uninitialized resources cleanly. */
        RenderResources empty_res = {0};
        EXPECT(!renderer_load_faint_stars_memory(&empty_res, (const unsigned char *)"BAD", 3),
            "faint-star loader rejects bad header and unready resources");
    }
    if (getenv("SOLAR_SHADER_PPM")) {
        FILE *out = fopen(getenv("SOLAR_SHADER_PPM"), "wb"); fprintf(out, "P6 %d %d 255\n", W, H);
        for (int y = H - 1; y >= 0; --y) for (int x = 0; x < W; ++x) fwrite(&px[(y * W + x) * 4], 1, 3, out);
        fclose(out);
    }
    if (!failures) puts("native shader smoke test passed");
    return failures ? 1 : 0;
}
