#ifndef SOLAR_ANALYSIS_EMSCRIPTEN_STUB_H
#define SOLAR_ANALYSIS_EMSCRIPTEN_STUB_H

/* Native stand-in used only so static analysis (CodeQL) and host C tests can
 * compile src/lab_web.c and src/main.c under -DPLATFORM_WEB with the host
 * compiler. The real header comes from the Emscripten SDK. */
#define EMSCRIPTEN_KEEPALIVE
#define EM_JS(ret, name, params, ...) extern ret name params;

extern void emscripten_set_main_loop_arg(void (*func)(void *), void *arg, int fps, int simulate_infinite_loop);
extern void emscripten_cancel_main_loop(void);

#endif
