#include "moi_plugin.h"
#ifdef MOI_MACOS
#include <dlfcn.h>
static void *engine;
#define REGISTER(name) moi_plugin_bind(#name, dlsym(engine, #name))
#else
extern int moi_picture_info(const unsigned char *, int, int, int *);
extern int moi_picture_read(const unsigned char *, int, unsigned char *, int);
extern int moi_picture_write(const unsigned char *, int, int, int, int, unsigned char *, int);
#define REGISTER(name) moi_plugin_bind(#name, (void *)name)
#endif

static void start(SDL_Window *window) {
    (void)window;
#ifdef MOI_MACOS
    if (!engine) engine = dlopen("@executable_path/../Frameworks/libmoipicture.dylib", RTLD_LOCAL | RTLD_NOW);
    if (!engine) engine = dlopen("@executable_path/lib/libmoipicture.dylib", RTLD_LOCAL | RTLD_NOW);
    if (!engine) { SDL_Log("moi-imaging: %s", dlerror()); return; }
#endif
    REGISTER(moi_picture_info);
    REGISTER(moi_picture_read);
    REGISTER(moi_picture_write);
}
const MoiPluginV2 moi_moi_imaging_plugin = { .init = start };
