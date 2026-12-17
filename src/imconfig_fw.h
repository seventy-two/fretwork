// ImGui settings for Shredline (IMGUI_USER_CONFIG): a failed ImGui check is
// written to shredline-asserts.log in the temp folder (once per place)
// instead of stopping the app with a dialog.
#pragma once

#include <cstdio>
#include <cstdlib>

inline void FwImAssertFailed(const char* expr, const char* file, int line) {
    static const char* lastFile = nullptr;
    static int lastLine = 0;
    if (file == lastFile && line == lastLine) return;
    lastFile = file, lastLine = line;
#ifdef _WIN32
    const char* dir = std::getenv("TEMP");
#else
    const char* dir = "/tmp";
#endif
    char path[512];
    std::snprintf(path, sizeof path, "%s/shredline-asserts.log", dir ? dir : ".");
    if (FILE* f = std::fopen(path, "a")) {
        std::fprintf(f, "%s:%d: %s\n", file, line, expr);
        std::fclose(f);
    }
}

#define IM_ASSERT(e) ((e) ? (void)0 : FwImAssertFailed(#e, __FILE__, __LINE__))

// 32-bit indices: the highway can pass 65536 vertices in one window, and
// WebGL (OpenGL ES 3) can't draw from a vertex offset to get round that.
#define ImDrawIdx ImU32
