#include "renderer.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include <rlgl.h>
#include <string.h>

#if defined(PLATFORM_WEB) || defined(GRAPHICS_API_OPENGL_ES2)
#include <GLES2/gl2.h>
#elif !defined(_WIN32)
#include <dlfcn.h>
#endif

#include "../sim/constants.h"
#include "image_decode.h"
#include "render_scale.h"
/* JetBrains Mono Medium, ASCII subset (assets/fonts/, SIL OFL 1.1), embedded
 * by the build so labels never wait for a download. */
#include "label_font.inc"

/* One shader pair serves every body (SPEC A64, C10). `mode` selects the
 * lighting model: 0 lit surface, 1 emissive star, 2 cloud layer, 3 ring,
 * 4 sky backdrop. All vectors are in world space (origin-relative render
 * units), so a direction toward the Sun is the same for every fragment of a
 * body: the Sun is far away compared with any planet's radius.
 *
 * Desktop OpenGL 3.3 uses GLSL 330; the browser's WebGL 1 (OpenGL ES 2) only
 * accepts GLSL 100, which spells inputs/outputs and texture lookups
 * differently. The bodies of the two programs are otherwise identical. */
#if defined(PLATFORM_WEB)
#define SHADER_HEADER_VS "#version 100\n#define IN attribute\n#define OUT varying\n"
/* WebGL 1 fragment shaders default to no float precision; use highp where the
 * GPU offers it (shadow and glint maths in small real-scale units needs it)
 * and fall back to mediump elsewhere. EPS_SMALL stays strictly above fp16
 * minimum normal (6.1e-5) on mediump-only GPUs so denominators never flush
 * to zero and cause 0/0 NaNs. */
#define SHADER_HEADER_FS "#version 100\n#ifdef GL_FRAGMENT_PRECISION_HIGH\nprecision highp float;\n#define EPS_SMALL 1e-6\n#else\nprecision mediump float;\n#define EPS_SMALL 1e-4\n#endif\n#define IN varying\n#define TEX texture2D\n#define FRAG_COLOR gl_FragColor\n"
#define SHADER_OUTPUT ""
#else
#define SHADER_HEADER_VS "#version 330\n#define IN in\n#define OUT out\n"
#define SHADER_HEADER_FS "#version 330\n#define EPS_SMALL 1e-6\n#define IN in\n#define TEX texture\n#define FRAG_COLOR finalColor\n"
#define SHADER_OUTPUT "out vec4 finalColor;\n"
#endif

static const char vertex_shader[] = SHADER_HEADER_VS
    "IN vec3 vertexPosition;\n"
    "IN vec2 vertexTexCoord;\n"
    "IN vec3 vertexNormal;\n"
    "uniform mat4 mvp;\n"
    "uniform mat4 matModel;\n"
    "uniform mat4 matNormal;\n"
    "OUT vec2 fragTexCoord;\n"
    "OUT vec3 fragNormal;\n"
    "OUT vec3 fragLocal;\n"
    "void main() {\n"
    "    fragTexCoord = vertexTexCoord;\n"
    "    fragNormal = normalize(vec3(matNormal * vec4(vertexNormal, 0.0)));\n"
    /* Body-local world-oriented displacement (rotation + scale, no translation)
     * keeps shadow and view maths near (0,0,0) with full float32 precision even
     * for distant outer planets in Real Scale and View from Earth. */
    "    fragLocal = (matModel * vec4(vertexPosition, 0.0)).xyz;\n"
    "    gl_Position = mvp * vec4(vertexPosition, 1.0);\n"
    "}\n";

/* Lighting happens in linear light. Texture files store sRGB values (roughly
 * the square of the physical brightness, gamma 2.2), so the shader decodes
 * them, applies Lambert's cosine law, and re-encodes for the display. Doing the
 * maths on raw sRGB values would darken mid-tones and smear the terminator.
 * The ambient term is tiny in linear light (0.004 shows as ~8% grey) and
 * stands in for starlight so night sides keep their shape. */
static const char fragment_shader[] = SHADER_HEADER_FS
    "IN vec2 fragTexCoord;\n"
    "IN vec3 fragNormal;\n"
    "IN vec3 fragLocal;\n"
    "uniform sampler2D texture0;\n"   /* surface map (white when absent) */
    "uniform sampler2D texture1;\n"   /* Earth's city lights or relief normal map */
    "uniform vec4 colDiffuse;\n"      /* tint: the body colour when untextured */
    "uniform float mode;\n"
    "uniform vec3 lightDir;\n"        /* unit vector from the body toward the Sun */
    "uniform vec3 viewLocal;\n"       /* camera position relative to body centre (world units) */
    "uniform vec4 atmosphere;\n"      /* rim tint (rgb) and strength (a) */
    "uniform float nightLights;\n"    /* 1 = Earth: city lights and ocean glint */
    "uniform sampler2D texture2;\n"   /* Saturn's ring opacity strip or Earth's cloud map */
    "uniform float ringShadow;\n"     /* 1 = cast/receive ring shadows */
    "uniform float bodyRadius;\n"     /* drawn radius (world units) */
    "uniform vec3 ringNormal;\n"      /* body pole: the ring plane's normal */
    "uniform vec2 ringRadii;\n"       /* ring inner/outer edge in planet radii */
    "uniform float ringDust;\n"       /* rings' dust fraction: forward-scattering glow (A127) */
    "uniform vec4 occluders[4];\n"    /* eclipse casters: body-relative offset (xyz) and drawn radius (w) */
    "uniform float occluderCount;\n"
    "uniform float sunRadius;\n"      /* the Sun's angular radius from this body, radians */
    "uniform vec4 shine;\n"           /* one-bounce light: unit direction to its source (xyz), exposure (w) */
    "uniform vec3 shineColor;\n"      /* that source's colour, linear */
    "uniform float cloudShadow;\n"    /* 1 = Earth: texture2 is the cloud map, ringNormal the pole */
    "uniform float relief;\n"         /* 1 = texture1 is a relief (normal) map, ringNormal the pole */
    "uniform float iceSheen;\n"       /* icy Fresnel/Blinn sheen (Europa, Enceladus) */
    SHADER_OUTPUT
    "vec3 toLinear(vec3 c) { return pow(c, vec3(2.2)); }\n"
    "vec3 toDisplay(vec3 c) { return pow(clamp(c, 0.0, 1.0), vec3(1.0 / 2.2)); }\n"
    "vec3 softShoulder(vec3 c) { return mix(c, 1.0 - 0.04 / max(c - 0.6, vec3(0.2)), step(0.8, c)); }\n"
    "void main() {\n"
    "    vec4 surface = TEX(texture0, fragTexCoord) * colDiffuse;\n"
    /* Sky backdrop (the real sky, A117): a contrast curve with a black point
     * just above the JPEG grain between stars, then a square, so the noise
     * goes black while stars and the Milky Way's band keep their light. */
    "    if (mode > 3.5 && mode < 4.5) { vec3 sky = max(surface.rgb - 0.035, 0.0); FRAG_COLOR = vec4(min(sky * sky * 2.2 + sky * 0.55, vec3(1.0)), 1.0); return; }\n"
    "    vec3 n = normalize(fragNormal);\n"
    "    vec3 v = normalize(viewLocal - fragLocal);\n"
    /* Star: emissive. Limb darkening follows the linear law
     * I(mu) / I(1) = 1 - u (1 - mu), mu the cosine between the surface normal
     * and the sight line: near the limb we see only the cooler, higher
     * photosphere. u grows toward the blue (approximate visible-band values,
     * Allen's Astrophysical Quantities), so the limb is both dimmer and
     * redder while the centre runs to a warm white, as in white-light
     * white photographs. The map supplies texture only: its brightness about
     * its mean linear luminance (0.41) modulates the disc at 0.28 weight. */
    "    if (mode > 0.5 && mode < 1.5) {\n"
    "        float mu = max(dot(n, v), 0.0);\n"
    "        vec3 limb = 1.0 - vec3(0.55, 0.68, 0.82) * (1.0 - mu);\n"
    "        float grain = dot(toLinear(surface.rgb), vec3(0.2126, 0.7152, 0.0722)) / 0.41;\n"
    "        vec3 sun = vec3(1.0, 0.66, 0.30) * limb * mix(1.0, clamp(grain, 0.3, 2.0), 0.28) * 1.35;\n"
    /* Overexposed like a photograph: the centre rolls through the same soft
     * shoulder as lit bodies toward a pale yellow-white. */
    "        sun = softShoulder(sun);\n"
    "        FRAG_COLOR = vec4(toDisplay(sun), 1.0);\n"
    "        return;\n"
    "    }\n"
    /* Eclipses (SPEC A111): a moon's shadow on its planet, the planet's on
     * its moons. Computed before halo/clouds/lit surfaces so atmospheric rims
     * and clouds also dim in umbra and penumbra; skipped on SHADE_RING. */
    "    float sunlight = 1.0;\n"
    "    if (mode < 2.5 || mode > 3.5) {\n"
    "        for (int k = 0; k < 4; ++k) {\n"
    "            if (float(k) >= occluderCount) break;\n"
    "            vec3 d = occluders[k].xyz - fragLocal;\n"
    "            float along = dot(d, lightDir);\n"
    "            if (along > 0.0) {\n"
    "                float theta = sqrt(max(dot(d, d) - along * along, 0.0)) / along;\n"
    "                float rho = occluders[k].w / along;\n"
    "                float inner = abs(rho - sunRadius);\n"
    "                float s = clamp((theta - inner) / max(rho + sunRadius - inner, EPS_SMALL), 0.0, 1.0);\n"
    "                float ratio = rho / max(sunRadius, EPS_SMALL);\n"
    "                float area = min(ratio * ratio, 1.0);\n"
    "                sunlight *= 1.0 - (1.0 - s * s * (3.0 - 2.0 * s)) * area;\n"
    "            }\n"
    "        }\n"
    "    }\n"
    /* Atmospheric halo (additive shell 3.5% above the surface). mu is the
     * cosine between the shell normal and the eye: 0 at the shell edge, ~0.26
     * at the planet's limb. Hugging the outer limb smoothly in linear light
     * avoids detached ring halos and coastal blowouts. */
    "    if (mode > 4.5) {\n"
    "        float mu = max(dot(n, v), 0.0);\n"
    "        float outer = smoothstep(0.0, 0.26, mu);\n"
    "        float graze = outer * outer * (1.0 - smoothstep(0.24, 0.42, mu));\n"
    "        float day = smoothstep(-0.12, 0.45, dot(n, lightDir));\n"
    "        vec3 halo = toLinear(atmosphere.rgb) * atmosphere.a * graze * day * sunlight * 0.75;\n"
    "        halo = softShoulder(halo);\n"
    "        FRAG_COLOR = vec4(toDisplay(halo), 1.0);\n"
    "        return;\n"
    "    }\n";

/* ISO C caps a string literal at 4095 characters, so main() continues in a
 * second and third literal; renderer_resources_init joins them. */
static const char fragment_shader_lit[] =
    /* Relief (A164): tilt the normal by the measured slopes in the relief
     * map, stored in the local (east, north, up) frame. Keep the unperturbed
     * geometric normal `nGeom` for planetary atmosphere dusk/limb/rim and
     * night-side terminator gating. The branch is on a uniform. */
    "    vec3 nGeom = n;\n"
    "    float geometric = dot(nGeom, lightDir);\n"
    "    if (relief > 0.5) {\n"
    "        vec3 east = cross(ringNormal, n);\n"
    "        float cosLat = length(east);\n"
    "        east = cosLat > 0.001 ? east / cosLat : vec3(1.0, 0.0, 0.0);\n"
    "        vec3 slope = TEX(texture1, fragTexCoord).rgb * 2.0 - 1.0;\n"
    "        n = normalize(east * slope.x + cross(n, east) * slope.y + n * slope.z);\n"
    "    }\n"
    /* Lambert's law: brightness follows the cosine of the Sun's angle; a 5%
     * wrap stands in for light scattered just past the terminator. */
    "    vec3 albedo = toLinear(surface.rgb);\n"
    "    float ndl = dot(n, lightDir);\n"
    "    float lit = clamp((ndl + 0.05) / 1.05, 0.0, 1.0);\n"
    "    if (mode > 2.5) {\n" /* rings: thin ice and dust, lit from either face */
    /* Saturn's shadow on its rings: work in planet-radius units (fragLocal /
     * bodyRadius) so Real Scale rings stay well above mediump underflow. */
    "        float shade = 1.0;\n"
    "        if (ringShadow > 0.5) {\n"
    "            vec3 d = fragLocal / max(bodyRadius, EPS_SMALL);\n"
    "            float b = dot(d, lightDir);\n"
    "            float miss = dot(d, d) - b * b;\n"
    "            if (b < 0.0) shade = smoothstep(0.99, 1.01, miss);\n"
    "        }\n"
    /* From the unlit face the rings shine only by light passing through:
     * dense parts (high opacity, the B ring) go dark, sparse ones (the C ring,
     * the Cassini division) glow, as in Cassini's views from the night side. */
    "        float sunSide = step(0.0, dot(n, lightDir) * dot(n, v));\n"
    "        float through = mix(0.12 + 1.5 * (1.0 - surface.a), 1.0, sunSide);\n"
    /* Fine dust scatters forward; icy rings (ringDust < 0.5) carry a Seeliger
     * opposition surge and particulate cream/tan calibration (R14 map ~0.19). */
    "        float ahead = dot(v, -lightDir);\n"
    "        float glow = ringDust * 3.0 * 0.06 * 0.51 / pow(1.49 - 1.4 * ahead, 1.5);\n"
    "        float icy = 1.0 - step(0.5, ringDust);\n"
    "        float mu0 = abs(ndl);\n"
    "        float elev = mix(0.02 + 0.98 * mu0, 0.42 + 0.58 * sqrt(mu0), icy);\n"
    "        float oppCos = max(dot(v, lightDir), 0.0);\n"
    "        float opp2 = oppCos * oppCos;\n"
    "        float opp4 = opp2 * opp2;\n"
    "        float opp = icy * 0.45 * (opp4 * opp4);\n"
    "        vec3 ringAlbedo = mix(albedo, albedo * vec3(2.35, 2.22, 1.98), icy);\n"
    "        vec3 reflected = ringAlbedo * elev * shade * through * (1.0 - 0.5 * ringDust) * (1.0 + opp);\n"
    "        vec3 ringOut = softShoulder(reflected + ringAlbedo * glow * shade);\n"
    "        FRAG_COLOR = vec4(toDisplay(ringOut), clamp(surface.a * (1.0 + glow), 0.0, 1.0));\n"
    "        return;\n"
    "    }\n"
    "    if (mode > 1.5) {\n" /* clouds: the map's brightness is its opacity */
    /* Fade at grazing angles: the shell sits 1.2% above the ground, and seen
     * edge-on at the limb it would otherwise draw a thin grey outline. */
    "        float edge = smoothstep(0.0, 0.3, dot(n, v));\n"
    "        vec3 cloudColor = vec3(0.004 + lit * sunlight);\n"
    "        float dusk = ndl / 0.12;\n"
    "        cloudColor *= mix(vec3(1.0), vec3(1.45, 0.82, 0.55), exp(-dusk * dusk) * min(atmosphere.a * 1.2, 0.8));\n"
    "        float muView = max(dot(n, v), 0.0);\n"
    "        cloudColor *= mix(1.0, 0.35 + 0.65 * sqrt(muView), min(atmosphere.a * 1.6, 0.75));\n"
    "        cloudColor = softShoulder(cloudColor);\n"
    "        FRAG_COLOR = vec4(toDisplay(cloudColor), surface.r * (0.12 + 0.78 * smoothstep(-0.1, 0.3, ndl)) * edge);\n"
    "        return;\n"
    "    }\n"
    /* The rings' shadow on Saturn/Uranus: follow the ray toward the Sun to the
     * ring plane in planet-radius units and read the ring strip's opacity.
     * The outer branch is on a uniform so mipmap derivatives stay valid. */
    "    if (ringShadow > 0.5) {\n"
    "        float facing = dot(lightDir, ringNormal);\n"
    "        float safeFacing = abs(facing) > 0.0001 ? facing : 0.0001;\n"
    "        vec3 localR = fragLocal / max(bodyRadius, EPS_SMALL);\n"
    "        float t = -dot(localR, ringNormal) / safeFacing;\n"
    "        float hitRadius = length(localR + lightDir * t);\n"
    "        float u = (hitRadius - ringRadii.x) / max(ringRadii.y - ringRadii.x, 0.0001);\n"
    "        float ringAlpha = TEX(texture2, vec2(clamp(u, 0.0, 1.0), 0.5)).a;\n"
    "        if (abs(facing) > 0.0001 && t > 0.0 && u > 0.0 && u < 1.0) lit *= 1.0 - 0.85 * ringAlpha;\n"
    "    }\n"
    /* Earth's clouds shade the ground (A161): follow the ray toward the Sun
     * up to the cloud shell 1.2% of a radius above the surface, which lands
     * h tan(z) along the ground toward the Sun (z the Sun's zenith angle,
     * capped near the terminator), and read the cloud map's opacity there.
     * The offset becomes a texture shift through the local east and north
     * directions (u grows eastward over 2 pi cos(latitude), v southward over
     * pi). The branch is on a uniform, so the lookup stays valid. */
    "    float cloud = 0.0;\n"
    "    if (cloudShadow > 0.5) {\n"
    "        cloud = TEX(texture2, fragTexCoord).r;\n"
    "        vec3 east = cross(ringNormal, n);\n"
    "        float cosLat = max(length(east), 0.02);\n"
    "        east /= cosLat;\n"
    "        vec3 north = cross(n, east);\n"
    "        vec3 drift = 0.012 * (lightDir - n * ndl) / max(ndl, 0.15);\n"
    "        vec2 shift = vec2(dot(drift, east) / (6.2831853 * cosLat), -dot(drift, north) / 3.1415927);\n"
    "        vec2 cloudUv = vec2(fragTexCoord.x + shift.x, clamp(fragTexCoord.y + shift.y, 0.001, 0.999));\n"
    "        lit *= 1.0 - 0.6 * TEX(texture2, cloudUv).r;\n"
    "    }\n"
    /* Airless regolith (A160) scatters like the Lommel-Seeliger law,
     * 2 mu0 / (mu0 + mu) for Sun and eye cosines mu0 and mu, not Lambert's mu0:
     * a full Moon is nearly as bright at its limb as at its centre. The
     * lunar-Lambert blend (70% Lommel-Seeliger, McEwen 1991) keeps a little
     * Lambert falloff; bodies with air (strength above 0) stay Lambertian. */
    "    if (atmosphere.a <= 0.0) {\n"
    "        float mu0 = max(ndl, 0.0);\n"
    "        lit = 0.7 * min(2.0 * mu0 / (mu0 + max(dot(n, v), 0.0) + 1e-4), 1.6) + 0.3 * lit;\n"
    "    }\n"
    /* Peaks just past the terminator may catch light, but a tilted relief
     * normal must not light crater walls deep on the night side (applied
     * after Lommel-Seeliger so airless relief bodies stay dark at night). */
    "    if (relief > 0.5) lit *= smoothstep(-0.1, 0.0, geometric);\n";

/* The third part of main(): shadows, light sources and display. */
static const char fragment_shader_shadows[] =
    /* Direct sunlight, the ocean glint and the lit air of the rim all dim. */
    "    lit *= sunlight;\n"
    "    vec3 color = albedo * (0.004 + lit);\n"
    /* Planetshine (A162): sunlight reflected once by the parent (or by
     * Saturn's rings) reaches the hemisphere facing it. Its strength comes
     * from C (albedo, size, distance and lit phase of the source, through a
     * log exposure); it is not eclipsed by the Sun's casters. */
    "    color += albedo * shineColor * shine.w * max(dot(n, shine.xyz), 0.0);\n"
    /* Dusk and limb darkening only apply to bodies with air; guarding on
     * uniform atmosphere.a avoids per-pixel exp/sqrt on airless moons. */
    "    float muView = max(dot(nGeom, v), 0.0);\n"
    "    if (atmosphere.a > 0.0) {\n"
    "        float dusk = geometric / 0.12;\n"
    "        color *= mix(vec3(1.0), vec3(1.45, 0.82, 0.55), exp(-dusk * dusk) * min(atmosphere.a * 1.2, 0.8));\n"
    "        color *= mix(1.0, 0.35 + 0.65 * sqrt(muView), min(atmosphere.a * 1.6, 0.75));\n"
    "    }\n"
    "    if (nightLights > 0.5) {\n"
    /* City lights fade in past twilight and dim beneath overcast clouds. */
    "        float night = 1.0 - smoothstep(-0.22, -0.02, ndl);\n"
    "        color += toLinear(TEX(texture1, fragTexCoord).rgb) * night * (1.0 - 0.85 * cloud) * 2.0;\n"
    /* Sun glint: a Blinn-Phong highlight (half vector between Sun and eye)
     * masked to clear water, found where the day map is clearly bluer than
     * it is red or green. Guarded against anti-solar lightDir + v == 0 NaN. */
    "        vec3 hv = lightDir + v;\n"
    "        float hl = length(hv);\n"
    "        if (ndl > 0.0 && hl > 1e-4) {\n"
    "            float water = smoothstep(0.04, 0.16, surface.b - max(surface.r, surface.g));\n"
    "            float nh = max(dot(n, hv / hl), 0.0);\n"
    "            float nh2 = nh * nh;\n"
    "            float nh4 = nh2 * nh2;\n"
    "            float nh8 = nh4 * nh4;\n"
    "            float nh16 = nh8 * nh8;\n"
    "            float nh32 = nh16 * nh16;\n"
    "            float nh64 = nh32 * nh32;\n"
    "            float nh128 = nh64 * nh64;\n"
    "            float nh256 = nh128 * nh128;\n"
    "            float glint = nh256 * nh64 * nh32 * nh16 * nh8 * nh4;\n"
    "            color += vec3(1.0, 0.93, 0.8) * (glint * 1.2 + nh64 * 0.015) * water * (1.0 - cloud) * ndl * sunlight;\n"
    "        }\n"
    "    }\n"
    /* Subtle icy Fresnel/Blinn sheen (Europa, Enceladus), NaN-safe at opposition. */
    "    if (iceSheen > 0.01) {\n"
    "        vec3 hv = lightDir + v;\n"
    "        float hl = length(hv);\n"
    "        if (ndl > 0.0 && hl > 1e-4) {\n"
    "            float nh = max(dot(n, hv / hl), 0.0);\n"
    "            float om = 1.0 - muView;\n"
    "            float fresnel = 0.25 + 0.75 * (om * om * om);\n"
    "            float nh2 = nh * nh;\n"
    "            float nh4 = nh2 * nh2;\n"
    "            float nh12 = nh4 * nh4 * nh4;\n"
    "            float nh24 = nh12 * nh12;\n"
    "            float nh48 = nh24 * nh24;\n"
    "            float spec = nh48 * 0.35 + nh12 * 0.08;\n"
    "            color += vec3(0.88, 0.94, 1.0) * iceSheen * spec * fresnel * ndl * sunlight;\n"
    "        }\n"
    "    }\n"
    /* Atmosphere rim: grazing sight lines cross more air (Fresnel-like
     * falloff), lit mostly on the day side. Uses planetary geometric normal. */
    "    if (atmosphere.a > 0.0) {\n"
    "        float om = 1.0 - muView;\n"
    "        float rim = om * om * om;\n"
    "        color += toLinear(atmosphere.rgb) * atmosphere.a * rim * smoothstep(-0.12, 0.45, geometric) * sunlight;\n"
    "    }\n"
    /* A soft shoulder instead of a hard clip: values above ~0.8 roll toward
     * white, so bright cloud tops, glints and city lights keep their detail. */
    "    color = softShoulder(color);\n"
    "    FRAG_COLOR = vec4(toDisplay(color), 1.0);\n"
    "}\n";

/* Small-body cloud (SPEC A121). Every body is a quad of four vertices that
 * share its orbital elements and precomputed 3D perifocal basis P, Q (AU,
 * simulation axes); the vertex shader solves Kepler's equation for the
 * current day and moves the quad there, then spreads its corners a few
 * pixels on screen. It mirrors render_belt_position in scene_style.c exactly
 * (same Newton start, six steps, simulation axes); the CPU never touches the
 * 48,000 bodies per frame.
 * Attributes: position = P_sim (AU), normal = Q_sim (AU), texcoord = (a [AU], e),
 * texcoord2 = (M0, n [rad/day]), color = (corner01.x, corner01.y, kind/255, 1). */
static const char belt_vertex_shader[] = SHADER_HEADER_VS
    "IN vec3 vertexPosition;\n"
    "IN vec2 vertexTexCoord;\n"
    "IN vec2 vertexTexCoord2;\n"
    "IN vec3 vertexNormal;\n"
    "IN vec4 vertexColor;\n"
    "uniform mat4 mvp;\n"
    "uniform float days;\n"      /* since the scene epoch */
    "uniform vec3 sunOffset;\n"  /* the Sun relative to the view origin, render units */
    "uniform float auUnits;\n"   /* render units per AU */
    "uniform vec2 viewport;\n"   /* pixels */
    "uniform float pointSize;\n" /* pixels */
    "uniform float focal;\n"     /* pixels per render unit at unit depth: viewport height / (2 tan(fovy/2)) */
    "OUT vec2 corner;\n"
    "OUT vec4 tint;\n"
    "void main() {\n"
    "    float a = vertexTexCoord.x, e = vertexTexCoord.y;\n"
    "    float m = mod(vertexTexCoord2.x + vertexTexCoord2.y * days, 6.2831853);\n"
    "    float E = m + e * sin(m);\n"
    "    for (int k = 0; k < 6; ++k) E -= (E - e * sin(E) - m) / (1.0 - e * cos(E));\n"
    "    vec3 simPos = vertexPosition * (cos(E) - e) + vertexNormal * sin(E);\n"
    "    vec3 world = sunOffset + simPos * auUnits;\n"
    "    vec4 clip = mvp * vec4(world, 1.0);\n"
    "    corner = vertexColor.xy * 2.0 - 1.0;\n"
    /* Density: a point fades as its own orbit shrinks on screen (a in AU times
     * pixels per AU at its depth), so 40,000 points piled into a few hundred
     * pixels around the Sun never blow out to white, while the wide Kuiper
     * belt stays visible from afar. Behind-camera or faded quads cull early. */
    "    float orbitPixels = a * auUnits * focal / max(clip.w, 1e-6);\n"
    "    float density = smoothstep(25.0, 220.0, orbitPixels);\n"
    "    if (clip.w <= 0.0 || density <= 0.0) {\n"
    "        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);\n"
    "        tint = vec4(0.0);\n"
    "        return;\n"
    "    }\n"
    "    clip.xy += corner * pointSize / viewport * 2.0 * clip.w;\n"
    "    gl_Position = clip;\n"
    /* Muted hues by orbit class: belt stone, Trojan green, near-Earth red,
     * outer-system blue, Mars-crosser sand. */
    "    float kind = vertexColor.z * 255.0;\n"
    /* Quiet on purpose: the cloud is context behind the planets, never a
     * veil over them. Near-Earth objects crowd the inner system, so dimmest. */
    "    tint = kind < 0.5 ? vec4(0.62, 0.57, 0.48, 0.30) : kind < 1.5 ? vec4(0.45, 0.75, 0.5, 0.42)\n"
    "        : kind < 2.5 ? vec4(0.85, 0.5, 0.42, 0.26) : kind < 3.5 ? vec4(0.5, 0.65, 0.95, 0.5) : vec4(0.8, 0.62, 0.45, 0.24);\n"
    "    tint.a *= density;\n"
    "}\n";

static const char belt_fragment_shader[] = SHADER_HEADER_FS
    "IN vec2 corner;\n"
    "IN vec4 tint;\n"
    SHADER_OUTPUT
    "void main() {\n"
    "    float fade = 1.0 - smoothstep(0.35, 1.0, length(corner));\n"
    "    FRAG_COLOR = vec4(tint.rgb * tint.a * fade, 1.0);\n"
    "}\n";

/* Bright stars (SPEC A165): each catalogue star is a quad of four vertices
 * sharing its direction; the vertex shader puts it on a sphere around the
 * eye (stars are at infinity, like the sky map) and spreads the corners a
 * fixed number of pixels, so a star stays a sharp point at any zoom, from
 * the overview to a 72-arcsecond telescope field. Additive, no depth writes.
 * Attributes: position = unit ICRF direction (simulation axes), texcoord =
 * corner, normal = (half-width in CSS px, peak intensity, 0), colour = tint. */
static const char star_vertex_shader[] = SHADER_HEADER_VS
    "IN vec3 vertexPosition;\n"
    "IN vec2 vertexTexCoord;\n"
    "IN vec3 vertexNormal;\n"
    "IN vec4 vertexColor;\n"
    "uniform mat4 mvp;\n"
    "uniform vec3 eye;\n"        /* camera position, render units */
    "uniform float radius;\n"    /* sky sphere radius, render units */
    "uniform vec2 viewport;\n"   /* device pixels */
    "uniform float pixelScale;\n" /* device pixels per CSS pixel */
    "uniform float starGain;\n"   /* telescopic gain: 1.0 for wide fields (>= 15 deg) */
    "OUT vec2 corner;\n"
    "OUT vec4 tint;\n"
    "void main() {\n"
    "    vec4 clip = mvp * vec4(eye + vertexPosition * radius, 1.0);\n"
    "    corner = vertexTexCoord;\n"
    "    clip.xy += corner * vertexNormal.x * pixelScale / viewport * 2.0 * clip.w;\n"
    "    gl_Position = clip;\n"
    "    tint = vec4(vertexColor.rgb, min(vertexNormal.y * starGain, 1.0));\n"
    "}\n";

/* A soft Gaussian point, cut to zero at the quad's edge. In pixels it is
 * exp(-1.375 (r / radius)^2); the quad edge sits at 1.25 radii. */
static const char star_fragment_shader[] = SHADER_HEADER_FS
    "IN vec2 corner;\n"
    "IN vec4 tint;\n"
    SHADER_OUTPUT
    "void main() {\n"
    "    float r2 = dot(corner, corner);\n"
    "    float glow = exp(-2.15 * r2) * (1.0 - smoothstep(0.6, 1.0, r2));\n"
    "    FRAG_COLOR = vec4(tint.rgb * tint.a * glow, 1.0);\n"
    "}\n";

static bool alloc_star_mesh(size_t n, Mesh *mesh)
{
    *mesh = (Mesh){0};
    if (n == 0 || n * 4 > 65535) return false;
    mesh->vertexCount = (int)(n * 4);
    mesh->triangleCount = (int)(n * 2);
    mesh->vertices = RL_MALLOC(n * 4 * 3 * sizeof(float));
    mesh->texcoords = RL_MALLOC(n * 4 * 2 * sizeof(float));
    mesh->normals = RL_MALLOC(n * 4 * 3 * sizeof(float));
    mesh->colors = RL_MALLOC(n * 4 * 4);
    mesh->indices = RL_MALLOC(n * 6 * sizeof(unsigned short));
    if (!mesh->vertices || !mesh->texcoords || !mesh->normals || !mesh->colors || !mesh->indices) {
        RL_FREE(mesh->vertices); RL_FREE(mesh->texcoords); RL_FREE(mesh->normals);
        RL_FREE(mesh->colors); RL_FREE(mesh->indices);
        *mesh = (Mesh){0};
        return false;
    }
    return true;
}

static void write_star_quad(Mesh *mesh, size_t k, Vec3d d, float magnitude, float bv)
{
    static const float corners[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    static const unsigned short order[6] = {0, 1, 2, 0, 2, 3};
    RenderStarLook look = render_star_look(magnitude, bv);
    for (int c = 0; c < 4; ++c) {
        size_t v = k * 4 + (size_t)c;
        mesh->vertices[v * 3] = (float)d.x; mesh->vertices[v * 3 + 1] = (float)d.y; mesh->vertices[v * 3 + 2] = (float)d.z;
        mesh->texcoords[v * 2] = corners[c][0]; mesh->texcoords[v * 2 + 1] = corners[c][1];
        /* The quad spans 1.25 half-widths: enough for the visible part of
         * the Gaussian. Fill rate is the cost here (a software renderer
         * halved its frame rate at twice the radius). */
        mesh->normals[v * 3] = look.radius_px * 1.25f; mesh->normals[v * 3 + 1] = look.intensity; mesh->normals[v * 3 + 2] = 0;
        mesh->colors[v * 4] = (unsigned char)(look.r * 255); mesh->colors[v * 4 + 1] = (unsigned char)(look.g * 255);
        mesh->colors[v * 4 + 2] = (unsigned char)(look.b * 255); mesh->colors[v * 4 + 3] = 255;
    }
    unsigned short base = (unsigned short)(k * 4);
    for (int t = 0; t < 6; ++t) mesh->indices[k * 6 + (size_t)t] = (unsigned short)(base + order[t]);
}

/* Release CPU-side vertex arrays once UploadMesh has copied them into GPU
 * VBOs (saving ~15 MB on belt/star/sphere meshes). raylib's DrawMesh only
 * tests `mesh.indices != NULL` to pick rlDrawVertexArrayElements and
 * UnloadMesh frees every non-NULL pointer with RL_FREE, so indices shrinks
 * to a 2-byte sentinel rather than NULL. */
static void release_mesh_cpu_buffers(Mesh *mesh)
{
    RL_FREE(mesh->vertices); mesh->vertices = NULL;
    RL_FREE(mesh->texcoords); mesh->texcoords = NULL;
    RL_FREE(mesh->texcoords2); mesh->texcoords2 = NULL;
    RL_FREE(mesh->normals); mesh->normals = NULL;
    RL_FREE(mesh->colors); mesh->colors = NULL;
    if (mesh->indices) {
        unsigned short *sentinel = RL_MALLOC(sizeof(*sentinel));
        if (sentinel) {
            *sentinel = 0;
            RL_FREE(mesh->indices);
            mesh->indices = sentinel;
        }
    }
}

static Mesh build_star_mesh(void)
{
    size_t n = render_star_count();
    Mesh mesh = {0};
    if (!alloc_star_mesh(n, &mesh)) return (Mesh){0};
    for (size_t k = 0; k < n; ++k) {
        Vec3d d; float magnitude, bv;
        render_star(k, &d, &magnitude, &bv);
        write_star_quad(&mesh, k, d, magnitude, bv);
    }
    UploadMesh(&mesh, false);
    release_mesh_cpu_buffers(&mesh);
    return mesh;
}

/* Copy generated geometry into raylib-owned buffers (UnloadMesh frees them
 * with RL_FREE) and upload it to the GPU once. */
static Mesh upload_mesh(size_t vertex_count, size_t index_count, const float *positions, const float *normals,
    const float *texcoords, const unsigned short *indices)
{
    Mesh mesh = {0};
    mesh.vertexCount = (int)vertex_count;
    mesh.triangleCount = (int)(index_count / 3);
    mesh.vertices = RL_MALLOC(vertex_count * 3 * sizeof(float));
    mesh.normals = RL_MALLOC(vertex_count * 3 * sizeof(float));
    mesh.texcoords = RL_MALLOC(vertex_count * 2 * sizeof(float));
    mesh.indices = RL_MALLOC(index_count * sizeof(unsigned short));
    if (!mesh.vertices || !mesh.normals || !mesh.texcoords || !mesh.indices) {
        RL_FREE(mesh.vertices); RL_FREE(mesh.normals); RL_FREE(mesh.texcoords); RL_FREE(mesh.indices);
        return (Mesh){0};
    }
    memcpy(mesh.vertices, positions, vertex_count * 3 * sizeof(float));
    memcpy(mesh.normals, normals, vertex_count * 3 * sizeof(float));
    memcpy(mesh.texcoords, texcoords, vertex_count * 2 * sizeof(float));
    memcpy(mesh.indices, indices, index_count * sizeof(unsigned short));
    UploadMesh(&mesh, false);
    release_mesh_cpu_buffers(&mesh);
    return mesh;
}

static Mesh build_sphere(int slices, int rings)
{
    size_t vertices = render_sphere_vertex_count(slices, rings), indices = render_sphere_index_count(slices, rings);
    float *positions = malloc(vertices * 3 * sizeof(float)), *normals = malloc(vertices * 3 * sizeof(float));
    float *texcoords = malloc(vertices * 2 * sizeof(float));
    unsigned short *index = malloc(indices * sizeof(unsigned short));
    Mesh mesh = {0};
    if (positions && normals && texcoords && index && render_build_sphere(slices, rings, positions, normals, texcoords, index))
        mesh = upload_mesh(vertices, indices, positions, normals, texcoords, index);
    free(positions); free(normals); free(texcoords); free(index);
    return mesh;
}

static Mesh build_ring(int segments, float inner, float outer)
{
    size_t vertices = render_ring_vertex_count(segments), indices = render_ring_index_count(segments);
    float *positions = malloc(vertices * 3 * sizeof(float)), *normals = malloc(vertices * 3 * sizeof(float));
    float *texcoords = malloc(vertices * 2 * sizeof(float));
    unsigned short *index = malloc(indices * sizeof(unsigned short));
    Mesh mesh = {0};
    /* Unit annulus in planet radii: the renderer scales it by the planet's drawn radius. */
    if (positions && normals && texcoords && index &&
        render_build_ring(segments, inner, outer, positions, normals, texcoords, index))
        mesh = upload_mesh(vertices, indices, positions, normals, texcoords, index);
    free(positions); free(normals); free(texcoords); free(index);
    return mesh;
}

/* A ring opacity strip rasterised in C (A122), four rows tall for the GPU. */
static Texture2D ring_strip_texture(const RenderRingSystem *system,
    void (*fill)(const RenderRingSystem *, unsigned char *), int width)
{
    static unsigned char strip[RENDER_RING_STRIP_WIDTH * 4 * 4];
    if (width > RENDER_RING_STRIP_WIDTH) return (Texture2D){0};
    fill(system, strip);
    for (int row = 1; row < 4; ++row) memcpy(strip + row * width * 4, strip, (size_t)width * 4);
    Image image = {strip, width, 4, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
    Texture2D texture = LoadTextureFromImage(image);
    if (texture.id) {
        GenTextureMipmaps(&texture);
        SetTextureFilter(texture, TEXTURE_FILTER_TRILINEAR);
        SetTextureWrap(texture, TEXTURE_WRAP_CLAMP);
    }
    return texture;
}

/* A soft radial halo for the Sun, drawn with additive blending: each pixel's
 * colour is added to what is already on screen, so the glow brightens the
 * scene behind it without ever darkening it. */
static Texture2D build_radial_texture(float (*intensity_fn)(double), unsigned char r, unsigned char g, unsigned char b)
{
    const int size = 128;
    Image image = GenImageColor(size, size, BLANK);
    Color *pixels = image.data;
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            double dx = (x + 0.5) / size * 2 - 1, dy = (y + 0.5) / size * 2 - 1;
            float i = intensity_fn(sqrt(dx * dx + dy * dy));
            pixels[y * size + x] = (Color){(unsigned char)(r * i), (unsigned char)(g * i), (unsigned char)(b * i), 255};
        }
    }
    Texture2D texture = LoadTextureFromImage(image);
    UnloadImage(image);
    SetTextureFilter(texture, TEXTURE_FILTER_BILINEAR);
    return texture;
}

static Texture2D build_glow(void)
{
    return build_radial_texture(render_glow_intensity, 255, 220, 170);
}

static Texture2D build_corona(void)
{
    return build_radial_texture(render_sun_corona_intensity, 255, 246, 232);
}

/* A soft circular 32x32 Gaussian dot so sub-pixel bodies and distant markers
 * never render as square quads. */
static Texture2D build_dot(void)
{
    const int size = 32;
    Image image = GenImageColor(size, size, BLANK);
    Color *pixels = image.data;
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            double dx = (x + 0.5) / size * 2.0 - 1.0;
            double dy = (y + 0.5) / size * 2.0 - 1.0;
            double r2 = dx * dx + dy * dy;
            double t = r2 <= 0.45 ? 0.0 : r2 >= 1.0 ? 1.0 : (r2 - 0.45) / 0.55;
            double edge = 1.0 - t * t * (3.0 - 2.0 * t);
            double alpha = exp(-1.6 * r2) * edge;
            pixels[y * size + x] = (Color){255, 255, 255, (unsigned char)lround(alpha * 255.0)};
        }
    }
    Texture2D texture = LoadTextureFromImage(image);
    UnloadImage(image);
    SetTextureFilter(texture, TEXTURE_FILTER_BILINEAR);
    SetTextureWrap(texture, TEXTURE_WRAP_CLAMP);
    return texture;
}

static bool is_power_of_two(int value)
{
    return value > 0 && (value & (value - 1)) == 0;
}

bool renderer_resources_init(RenderResources *resources)
{
    if (!resources) return false;
    *resources = (RenderResources){0};
    static char fragment_source[sizeof(fragment_shader) + sizeof(fragment_shader_lit) + sizeof(fragment_shader_shadows)];
    snprintf(fragment_source, sizeof(fragment_source), "%s%s%s", fragment_shader, fragment_shader_lit, fragment_shader_shadows);
    resources->shader = LoadShaderFromMemory(vertex_shader, fragment_source);
    /* A compile failure yields id 0, but a link failure makes raylib quietly
     * substitute its default shader (with heap-allocated locs). Unload before
     * returning so locs is never leaked. */
    if (!IsShaderValid(resources->shader) || resources->shader.id == rlGetShaderIdDefault()) {
        if (resources->shader.locs) UnloadShader(resources->shader);
        resources->shader = (Shader){0};
        return false;
    }
    resources->max_texture_size = 4096;
#if defined(PLATFORM_WEB) || defined(GRAPHICS_API_OPENGL_ES2)
    {
        GLint max_size = 0;
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_size);
        if (max_size > 0) resources->max_texture_size = (int)max_size;
    }
#elif !defined(_WIN32)
    /* Resolve glGetIntegerv at runtime from the already-linked OpenGL library
     * so native builds need no extra link flag beyond raylib. */
    {
        typedef void (*GlGetIntegervFn)(unsigned int, int *);
        void *self = dlopen(NULL, RTLD_LAZY);
        if (self) {
            void *sym = dlsym(self, "glGetIntegerv");
            if (sym) {
                GlGetIntegervFn fn = NULL;
                memcpy(&fn, &sym, sizeof(fn));
                int max_size = 0;
                fn(0x0D33u /* GL_MAX_TEXTURE_SIZE */, &max_size);
                if (max_size > 0) resources->max_texture_size = max_size;
            }
            dlclose(self);
        }
    }
#endif
    resources->loc_mode = GetShaderLocation(resources->shader, "mode");
    resources->loc_light_dir = GetShaderLocation(resources->shader, "lightDir");
    resources->loc_view_local = GetShaderLocation(resources->shader, "viewLocal");
    resources->loc_atmosphere = GetShaderLocation(resources->shader, "atmosphere");
    resources->loc_night_lights = GetShaderLocation(resources->shader, "nightLights");
    resources->loc_ring_shadow = GetShaderLocation(resources->shader, "ringShadow");
    resources->loc_body_radius = GetShaderLocation(resources->shader, "bodyRadius");
    resources->loc_ring_normal = GetShaderLocation(resources->shader, "ringNormal");
    resources->loc_ring_radii = GetShaderLocation(resources->shader, "ringRadii");
    resources->loc_ring_dust = GetShaderLocation(resources->shader, "ringDust");
    resources->loc_occluders = GetShaderLocation(resources->shader, "occluders");
    resources->loc_occluder_count = GetShaderLocation(resources->shader, "occluderCount");
    resources->loc_sun_radius = GetShaderLocation(resources->shader, "sunRadius");
    resources->loc_shine = GetShaderLocation(resources->shader, "shine");
    resources->loc_shine_color = GetShaderLocation(resources->shader, "shineColor");
    resources->loc_cloud_shadow = GetShaderLocation(resources->shader, "cloudShadow");
    resources->loc_relief = GetShaderLocation(resources->shader, "relief");
    resources->loc_ice_sheen = GetShaderLocation(resources->shader, "iceSheen");
    if (resources->loc_mode < 0 || resources->loc_light_dir < 0 || resources->loc_view_local < 0) {
        UnloadShader(resources->shader);
        resources->shader = (Shader){0};
        return false;
    }
    /* Planets get a smooth 96 x 48 sphere; the many small moons share a
     * cheaper 32 x 16 one so a family scene stays light on phones. */
    resources->sphere_detailed = build_sphere(96, 48);
    resources->sphere_simple = build_sphere(32, 16);
    resources->ring = build_ring(192, (float)SOLAR_SATURN_RING_VISUAL_INNER_RATIO,
        (float)(SOLAR_SATURN_RING_OUTER_RADIUS_M / SOLAR_SATURN_RADIUS_M));
    /* Faint ring systems (A122, A126): meshes from each table's span,
     * opacity strips rasterised from the tables (no image files). */
    for (size_t k = 0; k < RENDER_RING_SYSTEM_COUNT; ++k) {
        const RenderRingSystem *system = render_ring_system_at(k);
        resources->ring_meshes[k] = build_ring(256, (float)(system->inner_m / system->planet_radius_m),
            (float)(system->outer_m / system->planet_radius_m));
        resources->ring_strips[k] = ring_strip_texture(system, render_ring_strip, RENDER_RING_STRIP_WIDTH);
        resources->ring_strips_illustrative[k] = ring_strip_texture(system, render_ring_strip_illustrative,
            RENDER_RING_ILLUSTRATIVE_WIDTH);
    }
    Image white = GenImageColor(2, 2, WHITE);
    resources->white = LoadTextureFromImage(white);
    UnloadImage(white);
    resources->glow = build_glow();
    resources->corona = build_corona();
    resources->dot = build_dot();
    /* Rasterize at 32 px once and draw scaled down with bilinear filtering,
     * which stays crisp at label sizes; raylib's built-in font is pixel art. */
    resources->label_font = LoadFontFromMemory(".ttf", label_font, label_font_size, 32, NULL, 95);
    resources->label_font_ready = resources->label_font.texture.id != 0;
    if (resources->label_font_ready) SetTextureFilter(resources->label_font.texture, TEXTURE_FILTER_BILINEAR);
    resources->belt_shader = LoadShaderFromMemory(belt_vertex_shader, belt_fragment_shader);
    if (IsShaderValid(resources->belt_shader) && resources->belt_shader.id != rlGetShaderIdDefault()) {
        resources->loc_belt_days = GetShaderLocation(resources->belt_shader, "days");
        resources->loc_belt_sun = GetShaderLocation(resources->belt_shader, "sunOffset");
        resources->loc_belt_au = GetShaderLocation(resources->belt_shader, "auUnits");
        resources->loc_belt_viewport = GetShaderLocation(resources->belt_shader, "viewport");
        resources->loc_belt_size = GetShaderLocation(resources->belt_shader, "pointSize");
        resources->loc_belt_focal = GetShaderLocation(resources->belt_shader, "focal");
        resources->belt_material = LoadMaterialDefault();
        resources->belt_material.shader = resources->belt_shader;
    } else {
        if (resources->belt_shader.locs) UnloadShader(resources->belt_shader);
        resources->belt_shader = (Shader){0};
    }
    resources->star_shader = LoadShaderFromMemory(star_vertex_shader, star_fragment_shader);
    if (IsShaderValid(resources->star_shader) && resources->star_shader.id != rlGetShaderIdDefault()) {
        resources->loc_star_eye = GetShaderLocation(resources->star_shader, "eye");
        resources->loc_star_radius = GetShaderLocation(resources->star_shader, "radius");
        resources->loc_star_viewport = GetShaderLocation(resources->star_shader, "viewport");
        resources->loc_star_pixel_scale = GetShaderLocation(resources->star_shader, "pixelScale");
        resources->loc_star_gain = GetShaderLocation(resources->star_shader, "starGain");
        if (resources->loc_star_gain >= 0) {
            float default_gain = 1.0f;
            SetShaderValue(resources->star_shader, resources->loc_star_gain, &default_gain, SHADER_UNIFORM_FLOAT);
        }
        resources->star_material = LoadMaterialDefault();
        resources->star_material.shader = resources->star_shader;
        resources->star_mesh = build_star_mesh();
    } else {
        if (resources->star_shader.locs) UnloadShader(resources->star_shader);
        resources->star_shader = (Shader){0};
    }
    resources->material = LoadMaterialDefault();
    resources->material.shader = resources->shader;
    resources->ready = resources->sphere_detailed.vertexCount > 0 && resources->sphere_simple.vertexCount > 0 &&
        resources->ring.vertexCount > 0;
    return resources->ready;
}

void renderer_resources_unload(RenderResources *resources)
{
    if (!resources) return;
    for (int i = 0; i < RENDER_TEXTURE_COUNT; ++i) if (resources->texture_loaded[i]) UnloadTexture(resources->textures[i]);
    if (resources->sphere_detailed.vertexCount) UnloadMesh(resources->sphere_detailed);
    if (resources->sphere_simple.vertexCount) UnloadMesh(resources->sphere_simple);
    if (resources->ring.vertexCount) UnloadMesh(resources->ring);
    for (size_t k = 0; k < RENDER_RING_SYSTEM_COUNT; ++k) {
        if (resources->ring_meshes[k].vertexCount) UnloadMesh(resources->ring_meshes[k]);
        if (resources->ring_strips[k].id) UnloadTexture(resources->ring_strips[k]);
        if (resources->ring_strips_illustrative[k].id) UnloadTexture(resources->ring_strips_illustrative[k]);
    }
    if (resources->white.id) UnloadTexture(resources->white);
    if (resources->glow.id) UnloadTexture(resources->glow);
    if (resources->corona.id) UnloadTexture(resources->corona);
    if (resources->dot.id) UnloadTexture(resources->dot);
    if (resources->label_font_ready) UnloadFont(resources->label_font);
    for (int k = 0; k < resources->belt_mesh_count; ++k) {
        render_belt_clear_mesh_bounds(resources->belt_meshes[k].vaoId, resources->belt_meshes[k].indices);
        UnloadMesh(resources->belt_meshes[k]);
    }
    if (resources->belt_shader.id) {
        RL_FREE(resources->belt_material.maps);
        UnloadShader(resources->belt_shader);
    }
    if (resources->star_mesh.vertexCount) UnloadMesh(resources->star_mesh);
    for (int k = 0; k < resources->faint_star_mesh_num; ++k) {
        if (resources->faint_star_meshes[k].vertexCount) UnloadMesh(resources->faint_star_meshes[k]);
    }
    free(resources->faint_star_mag_centi);
    if (resources->star_shader.id) {
        RL_FREE(resources->star_material.maps);
        UnloadShader(resources->star_shader);
    }
    /* UnloadMaterial would also unload the shared shader and default texture;
     * release only the map array this material allocated. */
    RL_FREE(resources->material.maps);
    if (IsShaderValid(resources->shader)) UnloadShader(resources->shader);
    *resources = (RenderResources){0};
}

bool renderer_load_texture_memory(RenderResources *resources, RenderTextureSlot slot,
    const unsigned char *bytes, size_t length)
{
    if (!resources || slot < 0 || slot >= RENDER_TEXTURE_COUNT) return false;
    DecodedImage decoded;
    if (!render_decode_image(bytes, length, &decoded)) return false;
    Image image = {decoded.pixels, decoded.width, decoded.height, 1,
        decoded.channels == 4 ? PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 : PIXELFORMAT_UNCOMPRESSED_R8G8B8};
    int max_tex = resources->max_texture_size > 0 ? resources->max_texture_size : RENDER_IMAGE_MAX_EDGE;
    Texture2D texture = {0};
    if (decoded.width > max_tex || decoded.height > max_tex) {
        /* Downscale by powers of two into a raylib-owned copy so constrained
         * GPUs (e.g. 2048px WebGL 1) still display the map without failing. */
        int target_w = decoded.width, target_h = decoded.height;
        while (target_w > max_tex || target_h > max_tex) {
            target_w = target_w > 1 ? target_w / 2 : 1;
            target_h = target_h > 1 ? target_h / 2 : 1;
        }
        Image copy = ImageCopy(image);
        render_free_image(&decoded);
        if (!copy.data) return false;
        ImageResize(&copy, target_w, target_h);
        texture = LoadTextureFromImage(copy);
        UnloadImage(copy);
    } else {
        texture = LoadTextureFromImage(image);
        render_free_image(&decoded);
    }
    if (texture.id == 0) return false;
    bool pot = is_power_of_two(texture.width) && is_power_of_two(texture.height);
    if (pot) {
        /* Mipmaps keep distant planets from shimmering; WebGL 1 only allows
         * mipmaps and REPEAT wrap on power-of-two textures. */
        GenTextureMipmaps(&texture);
        SetTextureFilter(texture, TEXTURE_FILTER_TRILINEAR);
        if (slot == RENDER_TEXTURE_SATURN_RING) {
            SetTextureWrap(texture, TEXTURE_WRAP_CLAMP);
        } else {
            /* Repeat longitude (S) across the date line while clamping latitude
             * (T) so opposite poles cannot bleed through mipmapping. */
            rlTextureParameters(texture.id, RL_TEXTURE_WRAP_S, RL_TEXTURE_WRAP_REPEAT);
            rlTextureParameters(texture.id, RL_TEXTURE_WRAP_T, RL_TEXTURE_WRAP_CLAMP);
        }
    } else {
        SetTextureFilter(texture, TEXTURE_FILTER_BILINEAR);
        SetTextureWrap(texture, TEXTURE_WRAP_CLAMP);
    }
    if (resources->texture_loaded[slot]) UnloadTexture(resources->textures[slot]);
    resources->textures[slot] = texture;
    resources->texture_loaded[slot] = true;
    return true;
}

int renderer_load_textures_from_directory(RenderResources *resources, const char *directory)
{
    if (!resources || !directory) return 0;
    int loaded = 0;
    for (int slot = 0; slot < RENDER_TEXTURE_COUNT; ++slot) {
        char path[1024];
        int written = snprintf(path, sizeof(path), "%s/%s", directory, render_texture_file((RenderTextureSlot)slot));
        if (written < 0 || (size_t)written >= sizeof(path) || !FileExists(path)) continue;
        int size = 0;
        unsigned char *bytes = LoadFileData(path, &size);
        if (bytes && size > 0 && renderer_load_texture_memory(resources, (RenderTextureSlot)slot, bytes, (size_t)size)) ++loaded;
        UnloadFileData(bytes);
    }
    return loaded;
}

int renderer_loaded_texture_count(const RenderResources *resources)
{
    if (!resources) return 0;
    int count = 0;
    for (int i = 0; i < RENDER_TEXTURE_COUNT; ++i) count += resources->texture_loaded[i];
    return count;
}

static float belt_apoapsis_au(const RenderBeltBody *b)
{
    return b->a_au * (1.0f + b->e);
}

static int compare_belt_apoapsis(const void *pa, const void *pb)
{
    const RenderBeltBody *a = pa, *b = pb;
    float ra = belt_apoapsis_au(a), rb = belt_apoapsis_au(b);
    if (ra < rb) return -1;
    if (ra > rb) return 1;
    if (a->a_au < b->a_au) return -1;
    if (a->a_au > b->a_au) return 1;
    return (a->e > b->e) - (a->e < b->e);
}

bool renderer_load_belt_memory(RenderResources *resources, const unsigned char *bytes, size_t length)
{
    if (!resources || !bytes || !resources->belt_shader.id || resources->belt_mesh_count) return false;
    RenderBeltBody *bodies = malloc(RENDER_BELT_CAPACITY * sizeof(*bodies));
    if (!bodies) return false;
    size_t count = render_belt_decode(bytes, length, bodies, RENDER_BELT_CAPACITY);
    if (!count) {
        free(bodies);
        return false;
    }
    /* Partition bodies radially by orbital apoapsis across up to four meshes
     * so inner-system shells stay bounded and CPU-cull cleanly when framing
     * outer planets, while keeping each mesh within 16-bit vertex indices. */
    qsort(bodies, count, sizeof(*bodies), compare_belt_apoapsis);
    const size_t per_mesh = 16383; /* 4 vertices each: indices stay below 65536 */
    const float shell_apo[4] = {3.3f, 4.5f, 7.5f, 1e30f};
    const float corners[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    size_t first = 0;
    for (int bucket = 0; bucket < 4 && first < count; ++bucket) {
        size_t remaining = count - first;
        size_t tail_cap = (size_t)(3 - bucket) * per_mesh;
        size_t min_n = remaining > tail_cap ? remaining - tail_cap : 0;
        size_t max_n = remaining < per_mesh ? remaining : per_mesh;
        size_t n = 0;
        while (n < max_n && (bucket == 3 || n < min_n || belt_apoapsis_au(&bodies[first + n]) <= shell_apo[bucket])) {
            ++n;
        }
        if (n == 0) continue;
        Mesh mesh = {0};
        mesh.vertexCount = (int)(n * 4);
        mesh.triangleCount = (int)(n * 2);
        mesh.vertices = RL_MALLOC(n * 4 * 3 * sizeof(float));
        mesh.texcoords = RL_MALLOC(n * 4 * 2 * sizeof(float));
        mesh.texcoords2 = RL_MALLOC(n * 4 * 2 * sizeof(float));
        mesh.normals = RL_MALLOC(n * 4 * 3 * sizeof(float));
        mesh.colors = RL_MALLOC(n * 4 * 4);
        mesh.indices = RL_MALLOC(n * 6 * sizeof(unsigned short));
        if (!mesh.vertices || !mesh.texcoords || !mesh.texcoords2 || !mesh.normals || !mesh.colors || !mesh.indices) {
            RL_FREE(mesh.vertices); RL_FREE(mesh.texcoords); RL_FREE(mesh.texcoords2); RL_FREE(mesh.normals);
            RL_FREE(mesh.colors); RL_FREE(mesh.indices);
            for (int u = 0; u < resources->belt_mesh_count; ++u) {
                render_belt_clear_mesh_bounds(resources->belt_meshes[u].vaoId, resources->belt_meshes[u].indices);
                UnloadMesh(resources->belt_meshes[u]);
            }
            memset(resources->belt_meshes, 0, sizeof(resources->belt_meshes));
            resources->belt_mesh_count = 0;
            resources->belt_count = 0;
            free(bodies);
            return false;
        }
        float max_apo = 0.0f, max_a = 0.0f;
        for (size_t k = 0; k < n; ++k) {
            const RenderBeltBody *b = &bodies[first + k];
            float p_sim[3], q_sim[3];
            render_belt_basis(b, p_sim, q_sim);
            float mean_motion = (float)render_belt_mean_motion(b->a_au);
            float apo = belt_apoapsis_au(b);
            if (apo > max_apo) max_apo = apo;
            if (b->a_au > max_a) max_a = b->a_au;
            for (int c = 0; c < 4; ++c) {
                size_t v = k * 4 + (size_t)c;
                mesh.vertices[v * 3] = p_sim[0]; mesh.vertices[v * 3 + 1] = p_sim[1]; mesh.vertices[v * 3 + 2] = p_sim[2];
                mesh.normals[v * 3] = q_sim[0]; mesh.normals[v * 3 + 1] = q_sim[1]; mesh.normals[v * 3 + 2] = q_sim[2];
                mesh.texcoords[v * 2] = b->a_au; mesh.texcoords[v * 2 + 1] = b->e;
                mesh.texcoords2[v * 2] = b->mean_anomaly0; mesh.texcoords2[v * 2 + 1] = mean_motion;
                mesh.colors[v * 4] = (unsigned char)(corners[c][0] > 0.0f ? 255u : 0u);
                mesh.colors[v * 4 + 1] = (unsigned char)(corners[c][1] > 0.0f ? 255u : 0u);
                mesh.colors[v * 4 + 2] = b->kind;
                mesh.colors[v * 4 + 3] = 255u;
            }
            const unsigned short base = (unsigned short)(k * 4), order[6] = {0, 1, 2, 0, 2, 3};
            for (int t = 0; t < 6; ++t) mesh.indices[k * 6 + (size_t)t] = (unsigned short)(base + order[t]);
        }
        UploadMesh(&mesh, false);
        release_mesh_cpu_buffers(&mesh);
        render_belt_set_mesh_bounds(mesh.vaoId, mesh.indices, max_apo, max_a);
        resources->belt_meshes[resources->belt_mesh_count++] = mesh;
        first += n;
    }
    free(bodies);
    resources->belt_count = count;
    return resources->belt_mesh_count > 0;
}

bool renderer_load_faint_stars_memory(RenderResources *resources, const unsigned char *bytes, size_t length)
{
    if (!resources || !bytes || !resources->star_shader.id || resources->faint_star_mesh_num) return false;
    size_t count = 0;
    if (!render_faint_stars_header(bytes, length, RENDER_FAINT_STAR_CAPACITY, &count)) return false;
    RenderFaintStar *stars = malloc(count * sizeof(*stars));
    short *mag_centi = malloc(count * sizeof(*mag_centi));
    if (!stars || !mag_centi) {
        free(stars);
        free(mag_centi);
        return false;
    }
    if (render_faint_stars_decode(bytes, length, stars, count) != count) {
        free(stars);
        free(mag_centi);
        return false;
    }
    size_t chunk_counts[RENDER_FAINT_STAR_MAX_CHUNKS] = {0};
    int chunk_num = render_faint_star_chunks(count, RENDER_FAINT_STAR_CHUNK_CAPACITY,
        chunk_counts, RENDER_FAINT_STAR_MAX_CHUNKS);
    if (chunk_num <= 0) {
        free(stars);
        free(mag_centi);
        return false;
    }
    for (size_t k = 0; k < count; ++k) mag_centi[k] = stars[k].mag_centi;

    size_t first = 0;
    for (int m = 0; m < chunk_num; ++m) {
        size_t n = chunk_counts[m];
        Mesh mesh = {0};
        if (!alloc_star_mesh(n, &mesh)) {
            for (int u = 0; u < m; ++u) UnloadMesh(resources->faint_star_meshes[u]);
            memset(resources->faint_star_meshes, 0, sizeof(resources->faint_star_meshes));
            memset(resources->faint_star_counts, 0, sizeof(resources->faint_star_counts));
            resources->faint_star_mesh_num = 0;
            resources->faint_star_total = 0;
            free(stars);
            free(mag_centi);
            return false;
        }
        for (size_t k = 0; k < n; ++k) {
            write_star_quad(&mesh, k, stars[first + k].direction, stars[first + k].magnitude, stars[first + k].bv);
        }
        UploadMesh(&mesh, false);
        release_mesh_cpu_buffers(&mesh);
        resources->faint_star_meshes[m] = mesh;
        resources->faint_star_counts[m] = n;
        first += n;
    }
    resources->faint_star_mesh_num = chunk_num;
    resources->faint_star_total = count;
    resources->faint_star_mag_centi = mag_centi;
    free(stars);
    return true;
}
