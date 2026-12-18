// Shredline on Linux: an SDL3 window drawn with OpenGL. Mainly for testing
// under Xvfb: --mute plays nothing (time still moves), and --script runs
// a list of keys, clicks and screenshots:
//
//   shredline [--mute] [--size WxH] [--scale S] [--script file] [--bar N]
//            [--loop A-B] [file]
//
// Script lines: wait N | key NAME [ctrl] [shift] [alt] | click X Y [shift] |
// dclick X Y | rclick X Y | drag X1 Y1 X2 Y2 [shift] | move X Y | type TEXT |
// wheel DY [ctrl] | shot FILE.ppm | theme dark|light|oled | zoom Z |
// play SECONDS | open FILE | quit |
// animating (prints whether the app still wants frames: 0 once all is still) |
// pos (prints where playing is: position, rest left, times round, speed) |
// position (prints where the song is drawn, in seconds) | folder DIR (adds
// a library folder, as the folder picker would)
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
#include "present_gl.h"
#include <unistd.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <strings.h>
#include <chrono>
#include <atomic>

#include "app.h"
#include "imgui.h"
#include "imgui_impl_opengl3.h"
#include "imgui_impl_sdl3.h"

namespace fs = std::filesystem;

namespace {

SDL_Window* window = nullptr;
std::unique_ptr<fw::App> app;
bool running = true;

std::string home() {
    const char* h = std::getenv("HOME");
    return h ? h : ".";
}

std::string exeDir() {
    char buf[4096];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (n <= 0) return ".";
    buf[n] = 0;
    return fs::path(buf).parent_path().string();
}

class LinuxPlatform : public fw::Platform {
public:
    // Fetch runs curl, which every desktop Linux has; a URL with a quote
    // in (which an encoded one never has) isn't fetched.
    // FetchFile runs curl too, watching the file grow for how far it's got.
    void FetchFile(const std::string& url, const std::string& path, std::function<void(double)> progress, std::function<void(bool)> done) override {
        if (url.find('\'') != std::string::npos || path.find('\'') != std::string::npos || std::getenv("SHREDLINE_OFFLINE")) return done(false);
        std::thread([url, path, progress, done] {
            const std::string part = path + ".part";
            // The size, from the headers, to tell how far it's got.
            double total = 0;
            if (FILE* p = popen(("curl -sSIL --max-time 20 '" + url + "' 2>/dev/null").c_str(), "r")) {
                char line[512];
                while (fgets(line, sizeof line, p))
                    if (strncasecmp(line, "content-length:", 15) == 0) total = std::atof(line + 15);
                pclose(p);
            }
            std::atomic<bool> finished{false};
            std::thread watch([&] {
                while (!finished) {
                    std::error_code ec;
                    const auto got = std::filesystem::file_size(part, ec);
                    if (!ec && total > 0) progress(double(got) / total);
                    std::this_thread::sleep_for(std::chrono::milliseconds(200));
                }
            });
            const int rc = std::system(("curl -sS -L -f --max-time 1800 -o '" + part + "' '" + url + "' 2>/dev/null").c_str());
            finished = true;
            watch.join();
            std::error_code ec;
            bool ok = rc == 0 && (total <= 0 || double(std::filesystem::file_size(part, ec)) == total);
            if (ok) std::filesystem::rename(part, path, ec), ok = !ec;
            if (!ok) std::filesystem::remove(part, ec);
            done(ok);
        }).detach();
    }
    void Fetch(const std::string& url, std::function<void(int, std::string)> done) override {
        if (url.find('\'') != std::string::npos || std::getenv("SHREDLINE_OFFLINE")) return done(0, {});
        std::thread([url, done] {
            std::string cmd = "curl -sS -L --max-time 20 -w '\\n%{http_code}' '" + url + "' 2>/dev/null";
            std::string out;
            if (FILE* p = popen(cmd.c_str(), "r")) {
                char buf[8192];
                for (size_t n; (n = fread(buf, 1, sizeof buf, p)) > 0 && out.size() < (16u << 20);) out.append(buf, n);
                pclose(p);
            }
            // The status is the last line.
            const size_t nl = out.rfind('\n');
            const int status = nl == std::string::npos ? 0 : std::atoi(out.c_str() + nl + 1);
            if (nl != std::string::npos) out.resize(nl);
            done(status, std::move(out));
        }).detach();
    }
    std::vector<uint8_t> hf_;
    std::vector<uint8_t> wb_;
    bool mute = false;

    std::string ConfigDir() override {
        if (const char* c = std::getenv("SHREDLINE_CONFIG")) return c;
        const char* x = std::getenv("XDG_CONFIG_HOME");
        return (x && *x ? std::string(x) : home() + "/.config") + "/shredline";
    }
    std::string OldConfigDir() override {
        if (std::getenv("SHREDLINE_CONFIG")) return {};
        const char* x = std::getenv("XDG_CONFIG_HOME");
        return (x && *x ? std::string(x) : home() + "/.config") + "/fretwork";
    }
    std::vector<std::string> LibraryDirs() override {
        if (const char* l = std::getenv("SHREDLINE_LIBRARY")) {
            std::vector<std::string> out;
            std::stringstream in(l);
            std::string d;
            while (std::getline(in, d, ':'))
                if (!d.empty()) out.push_back(d);
            return out;
        }
        return {home() + "/Documents/guitar", home() + "/Downloads"};
    }
    const std::vector<uint8_t>& HighwayFont() override {
        if (hf_.empty()) {
            std::vector<std::string> paths{exeDir() + "/fonts/ChakraPetch-Bold.ttf", exeDir() + "/../build/fonts/ChakraPetch-Bold.ttf",
                                           exeDir() + "/build/fonts/ChakraPetch-Bold.ttf"};
            if (const char* f = std::getenv("SHREDLINE_HWFONT")) paths.insert(paths.begin(), f);
            for (const auto& p : paths) {
                std::ifstream in(p, std::ios::binary);
                if (!in) continue;
                hf_.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
                if (!hf_.empty()) break;
            }
        }
        return hf_;
    }
    const std::vector<uint8_t>& WemCodebooks() override {
        if (wb_.empty()) {
            const std::string name = "/wwise/packed_codebooks_aoTuV_603.bin";
            std::vector<std::string> paths{exeDir() + name, exeDir() + "/../build" + name, exeDir() + "/build" + name};
            if (const char* f = std::getenv("SHREDLINE_WEM_CODEBOOKS")) paths.insert(paths.begin(), f);
            for (const auto& p : paths) {
                std::ifstream in(p, std::ios::binary);
                if (!in) continue;
                wb_.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
                if (!wb_.empty()) break;
            }
        }
        return wb_;
    }
    // FontFile is DejaVu Sans: the copy shipped beside the app, else the
    // system's, wherever its distribution keeps it.
    std::string FontFile(bool bold) override {
        const std::string name = bold ? "DejaVuSans-Bold.ttf" : "DejaVuSans.ttf";
        for (const std::string& dir : {exeDir() + "/fonts/", std::string("/usr/share/fonts/truetype/dejavu/"), std::string("/usr/share/fonts/dejavu-sans-fonts/"),
                                       std::string("/usr/share/fonts/TTF/"), std::string("/usr/share/fonts/dejavu/")}) {
            std::error_code ec;
            if (std::filesystem::exists(dir + name, ec)) return dir + name;
        }
        return "/usr/share/fonts/truetype/dejavu/" + name;
    }
    const std::vector<uint8_t>& SoundFont() override {
        if (sf_.empty()) {
            for (const auto& p : {exeDir() + "/../res/sonivox.sf2", exeDir() + "/res/sonivox.sf2", std::string("res/sonivox.sf2")}) {
                std::ifstream in(p, std::ios::binary);
                if (!in) continue;
                sf_.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
                break;
            }
        }
        return sf_;
    }
    void Minimise() override { SDL_MinimizeWindow(window); }
    void ToggleMaximise() override {
        if (Maximised()) SDL_RestoreWindow(window);
        else SDL_MaximizeWindow(window);
    }
    bool Maximised() override { return SDL_GetWindowFlags(window) & SDL_WINDOW_MAXIMIZED; }
    void Quit() override { running = false; }
    void SetTitle(const std::string& t) override {
        if (window) SDL_SetWindowTitle(window, t.c_str());
    }
    bool Audio() override { return !mute; }
    // Full screen is asked of the window manager, which answers in its own
    // time (and under a bare X server never does): what was asked for is
    // what's reported, put right by the window's own events if it's
    // changed some other way.
    void SetFullScreen(bool on) override {
        full = on;
        SDL_SetWindowFullscreen(window, on);
    }
    bool FullScreen() override { return full; }
    bool full = false;
    // The folder picker is the desktop's (through its portal, or zenity),
    // and doesn't hold the app up: the folder comes back later, perhaps
    // on another thread, and the main loop hands it to the app.
    void PickFolder() override {
        SDL_ShowOpenFolderDialog(
            [](void* self, const char* const* files, int) {
                auto* p = static_cast<LinuxPlatform*>(self);
                std::lock_guard<std::mutex> lock(p->pickedMu_);
                if (!files) p->picked_.push_back("");  // no picker to show
                else if (files[0]) p->picked_.push_back(files[0]);  // else cancelled
            },
            this, window, nullptr, false);
    }
    // TakePicked is the folders picked since it was last asked; an empty
    // one stands for a picker that couldn't be shown.
    std::vector<std::string> TakePicked() {
        std::lock_guard<std::mutex> lock(pickedMu_);
        std::vector<std::string> out;
        out.swap(picked_);
        return out;
    }

private:
    std::vector<uint8_t> sf_;
    std::mutex pickedMu_;
    std::vector<std::string> picked_;
};

LinuxPlatform platform;

fw::Present present;  // the 10-bit frame, dithered to the window

void (*glViewportFn)(GLint, GLint, GLsizei, GLsizei) = nullptr;
void (*glClearColorFn)(GLfloat, GLfloat, GLfloat, GLfloat) = nullptr;
void (*glClearFn)(GLbitfield) = nullptr;
void (*glReadPixelsFn)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void*) = nullptr;
void (*glPixelStoreiFn)(GLenum, GLint) = nullptr;

void screenshot(const std::string& path) {
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(window, &w, &h);
    std::vector<unsigned char> px(size_t(w) * size_t(h) * 3);
    glPixelStoreiFn(GL_PACK_ALIGNMENT, 1);
    glReadPixelsFn(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, px.data());
    std::ofstream out(path, std::ios::binary);
    out << "P6\n" << w << " " << h << "\n255\n";
    for (int y = h - 1; y >= 0; y--) out.write(reinterpret_cast<const char*>(&px[size_t(y) * size_t(w) * 3]), w * 3);
}

ImGuiKey keyNamed(const std::string& n) {
    static const std::pair<const char*, ImGuiKey> named[] = {
        {"space", ImGuiKey_Space}, {"left", ImGuiKey_LeftArrow}, {"right", ImGuiKey_RightArrow}, {"up", ImGuiKey_UpArrow},
        {"down", ImGuiKey_DownArrow}, {"home", ImGuiKey_Home}, {"end", ImGuiKey_End}, {"esc", ImGuiKey_Escape},
        {"del", ImGuiKey_Delete}, {"ins", ImGuiKey_Insert}, {"enter", ImGuiKey_Enter}, {"pgdn", ImGuiKey_PageDown},
        {"pgup", ImGuiKey_PageUp}, {"backspace", ImGuiKey_Backspace}, {"f1", ImGuiKey_F1}, {"kpadd", ImGuiKey_KeypadAdd},
        {"kpsub", ImGuiKey_KeypadSubtract}, {"period", ImGuiKey_Period}, {"slash", ImGuiKey_Slash}, {"equal", ImGuiKey_Equal},
        {"minus", ImGuiKey_Minus}, {"tab", ImGuiKey_Tab}, {"f3", ImGuiKey_F3}, {"f9", ImGuiKey_F9}, {"semicolon", ImGuiKey_Semicolon},
        {"f11", ImGuiKey_F11}, {"comma", ImGuiKey_Comma},
        {"lbracket", ImGuiKey_LeftBracket}, {"rbracket", ImGuiKey_RightBracket}};
    for (auto& [name, key] : named)
        if (n == name) return key;
    if (n.size() == 1 && n[0] >= 'a' && n[0] <= 'z') return ImGuiKey(ImGuiKey_A + (n[0] - 'a'));
    if (n.size() == 1 && n[0] >= '0' && n[0] <= '9') return ImGuiKey(ImGuiKey_0 + (n[0] - '0'));
    return ImGuiKey_None;
}

// moveMouse puts the real pointer there too: the SDL backend reads it
// back every frame.
void moveMouse(ImGuiIO& io, float x, float y) {
    SDL_WarpMouseInWindow(window, x, y);
    io.AddMousePosEvent(x, y);
}

// The script: one step a frame, with key and mouse releases a frame
// after their presses.
struct Script {
    std::deque<std::string> lines;
    int waitFrames = 0;
    std::deque<std::function<void()>> pending;  // to do next frame
    std::string shotPath;
    double playFor = 0;

    void step(ImGuiIO& io) {
        if (!pending.empty()) {
            auto f = std::move(pending.front());
            pending.pop_front();
            f();
            return;
        }
        if (waitFrames > 0) {
            waitFrames--;
            return;
        }
        if (playFor > 0) return;
        if (lines.empty()) return;
        std::string line = lines.front();
        lines.pop_front();
        std::istringstream in(line);
        std::string cmd;
        in >> cmd;
        if (cmd.empty() || cmd[0] == '#') return;
        if (cmd == "wait") in >> waitFrames;
        else if (cmd == "key") {
            std::string name, mod;
            in >> name;
            bool ctrl = false, shift = false, alt = false;
            while (in >> mod) {
                ctrl |= mod == "ctrl";
                shift |= mod == "shift";
                alt |= mod == "alt";
            }
            ImGuiKey k = keyNamed(name);
            io.AddKeyEvent(ImGuiMod_Ctrl, ctrl);
            io.AddKeyEvent(ImGuiMod_Shift, shift);
            io.AddKeyEvent(ImGuiMod_Alt, alt);
            io.AddKeyEvent(k, true);
            pending.push_back([&io, k] {
                io.AddKeyEvent(k, false);
                io.AddKeyEvent(ImGuiMod_Ctrl, false);
                io.AddKeyEvent(ImGuiMod_Shift, false);
                io.AddKeyEvent(ImGuiMod_Alt, false);
            });
        } else if (cmd == "move") {
            float x, y;
            in >> x >> y;
            moveMouse(io, x, y);
        } else if (cmd == "click" || cmd == "dclick" || cmd == "rclick") {
            float x, y;
            std::string mod;
            in >> x >> y >> mod;
            const bool shift = mod == "shift";
            const int button = cmd == "rclick" ? 1 : 0;
            moveMouse(io, x, y);
            if (shift) io.AddKeyEvent(ImGuiMod_Shift, true);
            for (int i = 0; i < (cmd == "dclick" ? 2 : 1); i++) {
                pending.push_back([&io, button] { io.AddMouseButtonEvent(button, true); });
                pending.push_back([&io, button] { io.AddMouseButtonEvent(button, false); });
            }
            if (shift) pending.push_back([&io] { io.AddKeyEvent(ImGuiMod_Shift, false); });
        } else if (cmd == "drag") {
            float x1, y1, x2, y2;
            std::string mod;
            in >> x1 >> y1 >> x2 >> y2 >> mod;
            const bool shift = mod == "shift";
            moveMouse(io, x1, y1);
            if (shift) io.AddKeyEvent(ImGuiMod_Shift, true);
            pending.push_back([&io] { io.AddMouseButtonEvent(0, true); });
            for (int i = 1; i <= 6; i++)
                pending.push_back([&io, x1, y1, x2, y2, i] { moveMouse(io, x1 + (x2 - x1) * i / 6, y1 + (y2 - y1) * i / 6); });
            pending.push_back([&io] { io.AddMouseButtonEvent(0, false); });
            if (shift) pending.push_back([&io] { io.AddKeyEvent(ImGuiMod_Shift, false); });
        } else if (cmd == "wheel") {
            float dy;
            std::string mod;
            in >> dy >> mod;
            if (mod == "ctrl") io.AddKeyEvent(ImGuiMod_Ctrl, true);
            io.AddMouseWheelEvent(0, dy);
            if (mod == "ctrl") pending.push_back([&io] { io.AddKeyEvent(ImGuiMod_Ctrl, false); });
        } else if (cmd == "type") {
            std::string t;
            in >> t;
            io.AddInputCharactersUTF8(t.c_str());
        } else if (cmd == "shot") {
            in >> shotPath;
        } else if (cmd == "theme") {
            std::string t;
            in >> t;
            app->Settings().theme = fw::ThemeFromName(t.c_str());
        } else if (cmd == "notation") {
            int m = 1;
            in >> m;
            app->ShowNotation(m);
        } else if (cmd == "zoom") {
            in >> app->Settings().zoom;
        } else if (cmd == "play") {
            in >> playFor;
        } else if (cmd == "open") {
            std::string rest;
            std::getline(in, rest);
            app->Open(rest.substr(rest.find_first_not_of(' ')));
        } else if (cmd == "drop") {
            std::string rest;
            std::getline(in, rest);
            app->Drop({rest.substr(rest.find_first_not_of(' '))});
        } else if (cmd == "animating") {
            std::printf("animating %d\n", app->Animating() ? 1 : 0);
        } else if (cmd == "pos") {
            std::printf("%s\n", app->PlayReport().c_str());
        } else if (cmd == "position") {
            std::printf("position %.4f\n", app->ShownPosition());
        } else if (cmd == "folder") {
            std::string rest;
            std::getline(in, rest);
            app->AddLibraryFolder(rest.substr(rest.find_first_not_of(' ')));
        } else if (cmd == "quit") {
            running = false;
        }
    }
};

}  // namespace

int main(int argc, char** argv) {
    std::string file, scriptPath;
    int w = 1400, h = 900;
    float forceScale = 0;
    fw::StartAt at;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--mute") platform.mute = true;
        else if (a == "--size" && i + 1 < argc) std::sscanf(argv[++i], "%dx%d", &w, &h);
        else if (a == "--scale" && i + 1 < argc) forceScale = float(std::atof(argv[++i]));
        else if (a == "--script" && i + 1 < argc) scriptPath = argv[++i];
        else if (a == "--bar" && i + 1 < argc) at.bar = std::atoi(argv[++i]);
        else if (a == "--track" && i + 1 < argc) at.track = std::atoi(argv[++i]);
        else if (a == "--loop" && i + 1 < argc) std::sscanf(argv[++i], "%d-%d", &at.loopFrom, &at.loopTo);
        else file = a;
    }
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    window = SDL_CreateWindow("Shredline", w, h, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_BORDERLESS | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!window) {
        std::fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError());
        return 1;
    }
    SDL_GLContext gl = SDL_GL_CreateContext(window);
    SDL_GL_MakeCurrent(window, gl);
    SDL_GL_SetSwapInterval(scriptPath.empty() ? 1 : 0);
    glViewportFn = reinterpret_cast<decltype(glViewportFn)>(SDL_GL_GetProcAddress("glViewport"));
    glClearColorFn = reinterpret_cast<decltype(glClearColorFn)>(SDL_GL_GetProcAddress("glClearColor"));
    glClearFn = reinterpret_cast<decltype(glClearFn)>(SDL_GL_GetProcAddress("glClear"));
    present.Load([](const char* name) { return reinterpret_cast<void*>(SDL_GL_GetProcAddress(name)); });
    glReadPixelsFn = reinterpret_cast<decltype(glReadPixelsFn)>(SDL_GL_GetProcAddress("glReadPixels"));
    glPixelStoreiFn = reinterpret_cast<decltype(glPixelStoreiFn)>(SDL_GL_GetProcAddress("glPixelStorei"));

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    ImGui_ImplSDL3_InitForOpenGL(window, gl);
    ImGui_ImplOpenGL3_Init("#version 130");

    app = std::make_unique<fw::App>(&platform);
    float scale = forceScale > 0 ? forceScale : SDL_GetWindowDisplayScale(window);
    app->SetScale(scale > 0 ? scale : 1);
    SDL_SetWindowHitTest(window, [](SDL_Window* win, const SDL_Point* pt, void*) -> SDL_HitTestResult {
        int ww = 0, wh = 0;
        SDL_GetWindowSize(win, &ww, &wh);
        const int band = 6;
        if (platform.full) return SDL_HITTEST_NORMAL;  // nothing to resize or drag
        if (pt->y >= wh - band && pt->x >= ww - band * 3) return SDL_HITTEST_RESIZE_BOTTOMRIGHT;
        if (pt->x >= ww - band) return SDL_HITTEST_RESIZE_RIGHT;
        if (pt->y >= wh - band) return SDL_HITTEST_RESIZE_BOTTOM;
        if (app && app->InCaption(float(pt->x), float(pt->y))) return SDL_HITTEST_DRAGGABLE;
        return SDL_HITTEST_NORMAL;
    }, nullptr);
    if (!file.empty()) app->Open(file, at);

    Script script;
    if (!scriptPath.empty()) {
        std::ifstream in(scriptPath);
        std::string line;
        while (std::getline(in, line)) script.lines.push_back(line);
    }
    Uint64 last = SDL_GetTicksNS();
    while (running) {
        SDL_Event e;
        bool any = false;
        while (SDL_PollEvent(&e)) {
            any = true;
            ImGui_ImplSDL3_ProcessEvent(&e);
            if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) app->RequestClose();
            if (e.type == SDL_EVENT_DROP_FILE && e.drop.data) app->Drop({e.drop.data});
            if (e.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN) platform.full = true;
            if (e.type == SDL_EVENT_WINDOW_LEAVE_FULLSCREEN) platform.full = false;
        }
        for (const auto& dir : platform.TakePicked()) {
            if (dir.empty()) app->Say("No folder picker here: it needs zenity or the desktop's portal", true);
            else app->AddLibraryFolder(dir);
            any = true;
        }
        Uint64 now = SDL_GetTicksNS();
        double dt = double(now - last) / 1e9;
        last = now;
        if (!scriptPath.empty()) {
            // Scripts run on a steady clock: a frame is 1/60 s of music.
            dt = 1.0 / 60;
            if (script.playFor > 0) script.playFor -= dt;
            script.step(io);
            if (script.lines.empty() && script.pending.empty() && script.waitFrames == 0 && script.playFor <= 0) running = false;
        } else if (!any && !app->Animating()) {
            SDL_WaitEventTimeout(nullptr, 250);
        }
        app->Advance(dt);
        if (app->FontsDirty()) {
            app->ReloadFonts();
            ImGui_ImplOpenGL3_DestroyFontsTexture();
            ImGui_ImplOpenGL3_CreateFontsTexture();
        }
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        if (!scriptPath.empty()) io.DeltaTime = 1.0f / 60;
        ImGui::NewFrame();
        app->Frame();
        ImGui::Render();
        int pw = 0, ph = 0;
        SDL_GetWindowSizeInPixels(window, &pw, &ph);
        const ImVec4& bg = app->Background();
        glViewportFn(0, 0, pw, ph);
        present.Begin(pw, ph);
        glClearColorFn(bg.x, bg.y, bg.z, 1);
        glClearFn(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        present.End();
        if (!script.shotPath.empty()) {
            screenshot(script.shotPath);
            script.shotPath.clear();
        }
        SDL_GL_SwapWindow(window);
    }
    app.reset();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    SDL_GL_DestroyContext(gl);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
