// GTA: Liberty City Stories as a PPSSPP "Recompiled" plugin (see RecompPluginAbi.h).
//
// PPSSPP boots the disc and provides everything but the CPU; this library holds the recompiled game code and
// its runtime, runs it where PPSSPP's JIT would, and sends every kernel call back to PPSSPP's HLE. The game's own
// options (aspect ratio, view distance ...) are the settings PPSSPP shows on the game's Recompiled tab.

#include "Core/Recomp/RecompPluginAbi.h"

#include "lcs_render_config.hpp"
#include "psprecomp/allegrex_context.hpp"
#include "psprecomp/runtime.hpp"
#include "psprecomp/runtime_hooks.hpp"

#include <cstddef>
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <cstring>
#include <memory>
#include <string>

namespace psprecomp {
void register_generated_functions(Runtime &runtime);
}

namespace {

const RecompHostApi *g_host = nullptr;
std::unique_ptr<psprecomp::Runtime> g_runtime;
int g_cycles_per_dispatch = 20;
std::uint64_t g_dispatch_interval = 64;
std::int32_t g_current_thread = -1;
float g_hud_shrink = 1.0f;

void say(int level, const char *format, ...) __attribute__((format(printf, 2, 3)));
void say(int level, const char *format, ...) {
    char buffer[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(buffer, sizeof buffer, format, args);
    va_end(args);
    if (g_host != nullptr) g_host->log(level, buffer);
}

// ---- PPSSPP registers <-> the runtime's context ----

void load_context(psprecomp::AllegrexContext &ctx, const RecompRegs &r) {
    std::memcpy(ctx.gpr.data(), r.gpr, sizeof r.gpr);
    std::memcpy(ctx.fpr.data(), r.fpr, sizeof r.fpr);
    std::memcpy(ctx.vfpu.data(), r.vfpu, sizeof r.vfpu);
    std::memcpy(ctx.vfpu_ctrl.data(), r.vfpu_ctrl, sizeof r.vfpu_ctrl);
    ctx.hi = r.hi;
    ctx.lo = r.lo;
    ctx.pc = r.pc;
    ctx.fcr31 = r.fcr31;
    ctx.gpr[0] = 0;
}

void store_context(const psprecomp::AllegrexContext &ctx, RecompRegs &r) {
    std::memcpy(r.gpr, ctx.gpr.data(), sizeof r.gpr);
    std::memcpy(r.fpr, ctx.fpr.data(), sizeof r.fpr);
    std::memcpy(r.vfpu, ctx.vfpu.data(), sizeof r.vfpu);
    std::memcpy(r.vfpu_ctrl, ctx.vfpu_ctrl.data(), sizeof r.vfpu_ctrl);
    r.hi = ctx.hi;
    r.lo = ctx.lo;
    r.pc = ctx.pc;
    r.fcr31 = ctx.fcr31;
    r.gpr[0] = 0;
}

void to_host(const psprecomp::AllegrexContext &ctx) {
    RecompRegs r;
    store_context(ctx, r);
    g_host->set_regs(&r);
}

void from_host(psprecomp::AllegrexContext &ctx) {
    RecompRegs r;
    g_host->get_regs(&r);
    load_context(ctx, r);
}

// Tells the runtime when PPSSPP switched threads or redirected the current one (interrupt, callback), so
// nested native frames don't resume.
void note_context(std::uint32_t expected_pc, std::uint32_t pc) {
    const std::int32_t thread = g_host->current_thread();
    if (thread != g_current_thread) {
        g_current_thread = thread;
        psprecomp::set_runtime_thread_identity(thread, g_host->thread_name(thread));
    }
    if (pc != expected_pc) psprecomp::runtime_invalidate_execution_context();
}

// What a host call asked: leave the run loop (CoreTiming is due, or PPSSPP's core state moved on).
void apply_flags(std::uint32_t flags, std::uint32_t expected_pc, psprecomp::AllegrexContext &ctx) {
    note_context(expected_pc, ctx.pc);
    if (flags & RECOMP_FLAG_STOPPED) g_runtime->stop("PPSSPP stopped");
    if (flags & (RECOMP_FLAG_YIELD | RECOMP_FLAG_STOPPED)) psprecomp::runtime_yield();
}

// ---- imports and unknown code ----

inline std::uint32_t read32(std::uint32_t address) {
    const std::uint32_t offset = address - 0x08000000u;
    if (address < 0x08000000u || offset > g_host->ram_size - 4u) return 0u;
    std::uint32_t value;
    std::memcpy(&value, g_host->ram + offset, 4);
    return value;
}

// An import wrapper: ctx.pc is the stub PPSSPP linked as "jr ra; syscall".
void import_call(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    const std::uint32_t stub = ctx.pc;
    const std::uint32_t first = read32(stub);
    const std::uint32_t second = read32(stub + 4);
    if (first == 0x03E00008u /* jr ra */ && (second & 0xFC00003Fu) == 0x0000000Cu) {
        const std::uint32_t resume = ctx.gpr[31];
        to_host(ctx);
        const std::uint32_t flags = g_host->syscall(second, resume);
        from_host(ctx);
        apply_flags(flags, resume, ctx);
        return;
    }
    if (first == 0x03E00008u && second == 0u) {
        // Left as "jr ra; nop" (an import PPSSPP patches out): returns at once.
        ctx.pc = ctx.gpr[31];
        return;
    }
    if ((first & 0xFC000000u) == 0x08000000u) {
        // Linked to a real module's export: jump there (needs its code recompiled, else the interpreter runs it).
        ctx.pc = (stub & 0xF0000000u) | ((first & 0x03FFFFFFu) << 2);
        psprecomp::runtime_invalidate_execution_context();
        return;
    }
    char message[128];
    std::snprintf(message, sizeof message, "import stub %08x not linked by PPSSPP (%08x %08x)", stub, first, second);
    runtime.stop(message);
}

bool missing_import(psprecomp::Runtime &runtime, std::string_view library, std::uint32_t nid) {
    runtime.register_hle(std::string(library), nid, [](psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) { import_call(rt, ctx); });
    return true;
}

int has_code(void *user, std::uint32_t pc) {
    return static_cast<psprecomp::Runtime *>(user)->has_function(pc) ? 1 : 0;
}

// Code with no recompiled version (PPSSPP's kernel stubs: idle loop, thread/callback/interrupt returns, helper
// threads it writes into kernel memory): PPSSPP's interpreter runs it until execution reaches recompiled code.
bool unknown_pc(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    const std::uint32_t start = ctx.pc;
    to_host(ctx);
    const std::uint32_t flags = g_host->interpret(&has_code, &runtime, 200000);
    from_host(ctx);
    apply_flags(flags, start, ctx);
    psprecomp::runtime_invalidate_execution_context();
    return true;
}

// Every `interval` dispatches: charge the work to CoreTiming (it has no instruction count to go by).
void timing_hook(psprecomp::Runtime &, psprecomp::AllegrexContext &ctx) {
    const std::uint32_t flags = g_host->charge_cycles((std::int32_t)(g_dispatch_interval * (std::uint64_t)g_cycles_per_dispatch));
    if (flags & (RECOMP_FLAG_YIELD | RECOMP_FLAG_STOPPED)) {
        to_host(ctx);
        apply_flags(flags, ctx.pc, ctx);
    }
}

// ---- settings ----

// 4:3 (or any screen narrower than the game's 16:9 projection): squeeze the HUD vertically by the same factor toward
// the screen edge (or middle) it sits nearest, so its shapes stay right. A 2D draw counts as HUD when it comes after the
// frame's 3D (sky layers come before), targets the frame, is not a clear, a depth-tested sprite (particles, coronas) or
// a framebuffer read-back, and is neither full width/height nor partly off screen (rain, clouds).
RecompDrawRemap hud_squeeze(const RecompThroughDraw *d) {
    RecompDrawRemap remap{};
    const float w = d->frame_width, h = d->frame_height;
    if (d->draws_3d_this_frame > 0 && d->to_frame && (d->prim == 3 || d->prim == 6) && !d->clear &&
        !(d->depth_test && !d->depth_write) && !d->texture_is_framebuffer && d->min_x >= -16.0f &&
        d->max_x <= w + 16.0f && d->min_y >= -16.0f && d->max_y <= h + 16.0f && d->max_x - d->min_x < 0.9f * w &&
        d->max_y - d->min_y < 0.9f * h) {
        const float centre = 0.5f * (d->min_y + d->max_y);
        remap.apply = 1;
        remap.anchor_y = centre < h / 3.0f ? 0.0f : centre > h * 2.0f / 3.0f ? h : 0.5f * h;
        remap.scale_y = g_hud_shrink;
    }
    return remap;
}

void apply_settings() {
    if (g_host == nullptr) return;
    // Aspect ratio of the picture. The generated code widens/narrows the projection (lcs_widescreen_aspect); the
    // frame is shown at the matching aspect, and on narrower screens the HUD keeps its shape.
    static const std::uint32_t kAspects[][2] = {{0, 0}, {4, 3}, {16, 10}, {3, 2}, {21, 9}};
    const int aspect = std::clamp(g_host->get_int("aspect", 0), 0, 4);
    lcs::lcs_set_widescreen(aspect != 0, kAspects[aspect][0], kAspects[aspect][1]);
    const float stretch = lcs::widescreen_render_stretch();
    g_host->set_display_aspect(stretch != 1.0f ? lcs::kGameNativeAspectRatio * stretch : 0.0f);
    if (stretch < 0.999f && g_host->get_bool("hud_fix", 1)) {
        g_hud_shrink = stretch;
        g_host->set_through_draw_hook(&hud_squeeze);
    } else {
        g_host->set_through_draw_hook(nullptr);
    }
    lcs::lcs_set_view_distance(g_host->get_float("view_distance", 1.0f));
    lcs::lcs_set_frame_rate(g_host->get_int("frame_rate", 0) == 1 ? 30u : 60u);
}

const char *const kGameIds[] = {"ULUS10041", nullptr};

const char *const kSettingsJson = R"JSON({"settings":[
 {"type":"header","label":"Picture"},
 {"key":"aspect","type":"choice","label":"Aspect ratio","default":0,
  "choices":["Original (16:9)","4:3","16:10","3:2","21:9"],
  "hint":"Changes the game's own projection, not a stretch. The HUD keeps its shape."},
 {"key":"hud_fix","type":"bool","label":"Keep HUD shapes on narrower screens","default":true},
 {"key":"view_distance","type":"float","label":"View distance","default":1.0,"min":1.0,"max":4.0,"step":0.25,
  "hint":"How far the world is drawn. Higher costs speed."},
 {"type":"header","label":"Speed"},
 {"key":"frame_rate","type":"choice","label":"Frame rate","default":0,"choices":["60 fps","30 fps"],
  "hint":"30 fps is the game's own limiter and is steadier on slow devices."},
 {"key":"ge_async","type":"bool","label":"Draw on a separate CPU core","default":true,
  "hint":"Runs the graphics on its own core next to the game code. Takes effect when the game starts."}
]})JSON";

const RecompPluginInfo kInfo = {
    RECOMP_ABI_VERSION,
    "Grand Theft Auto: Liberty City Stories",
    kGameIds,
    1,   // the recompiled game keeps streamed scenery in the PSP-2000's upper 32 MiB
    20,  // cycles per dispatch
    kSettingsJson,
};

// LCS builds its frame's main display list in VRAM, alternating between two buffers (0x04000000 /
// 0x04044000) in game, so the GE may draw one while the game writes the other. Loading screens
// reuse one buffer and rewrite it right after enqueueing (stray black lines when drawn in
// parallel): a VRAM list at the same address as the previous one runs synchronously. So do lists
// in RAM (loading screens, 0x08E5C200 / 0x08E5CA40): the game rewrites those without waiting for
// the GE, which then ran past a half-written list and never came back (black screen leaving a room).
std::int32_t ge_list_sync(std::uint32_t list_start) {
    static std::uint32_t last_vram_list = 0;
    if ((list_start & 0x0F000000u) != 0x04000000u) return 1;
    const bool repeat = list_start == last_vram_list;
    last_vram_list = list_start;
    return repeat ? 1 : 0;
}

bool provide_storage(std::uint32_t, std::uint8_t **ram, std::uint8_t **vram) {
    *ram = g_host->ram;
    *vram = g_host->vram;
    return true;
}

}  // namespace

extern "C" {

const RecompPluginInfo *recomp_plugin_info(void) { return &kInfo; }

int recomp_plugin_init(const RecompHostApi *host) {
    if (host == nullptr || host->abi_version != RECOMP_ABI_VERSION) return 1;
    g_host = host;
    try {
        lcs::initialize_lcs_render_configuration(std::filesystem::path("/nonexistent"));
        psprecomp::set_guest_storage_provider(provide_storage);
        g_runtime = std::make_unique<psprecomp::Runtime>(host->ram_size);
        psprecomp::register_generated_functions(*g_runtime);
        psprecomp::set_runtime_missing_import_hook(&missing_import);
        psprecomp::set_runtime_unknown_pc_hook(&unknown_pc);
        psprecomp::set_runtime_starvation_hook(&timing_hook, g_dispatch_interval);
        g_cycles_per_dispatch = kInfo.cycles_per_dispatch;
        apply_settings();
        if (host->get_bool("ge_async", 1) &&
            host->struct_size >= offsetof(RecompHostApi, set_ge_async) + sizeof(host->set_ge_async) && host->set_ge_async)
            host->set_ge_async(&ge_list_sync);
        say(2, "LCS plugin: %zu generated functions", g_runtime->function_count());
    } catch (const std::exception &ex) {
        say(0, "LCS plugin init failed: %s", ex.what());
        return 2;
    }
    return 0;
}

void recomp_plugin_run(void) {
    if (!g_runtime || g_runtime->stopped()) return;
    psprecomp::AllegrexContext &ctx = g_runtime->cpu();
    from_host(ctx);
    note_context(ctx.pc, ctx.pc);
    try {
        g_runtime->run(ctx.pc, std::numeric_limits<std::uint64_t>::max());
    } catch (const std::exception &ex) {
        g_runtime->stop(ex.what());
    }
    // Whatever stopped the run, PPSSPP's registers are the plugin's at this point.
    to_host(ctx);
    if (g_runtime->stopped()) {
        const std::string reason = g_runtime->stop_reason();
        g_host->stop(reason.c_str());
    }
}

void recomp_plugin_settings_changed(void) { apply_settings(); }

void recomp_plugin_shutdown(void) {
    g_runtime.reset();
    g_host = nullptr;
}

}  // extern "C"
