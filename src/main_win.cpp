// Shredline on Windows: a frameless Win32 window drawn with Dear ImGui on
// Direct3D 11, like kitchensink and Lick of the Day.
//
//   shredline.exe [--bar N] [--loop A-B] [--track T] [file]
//
// One window at a time: a second start hands its file (and bars) to the
// first and brings it forward.
//
// For tests, --shot out.bmp [--frames N] [--theme T] [--size WxH] draws N
// frames (default 30) silently in a window that never takes the
// foreground, off the screen, saves the last one and quits.
#include <windows.h>
#include <commdlg.h>
#include <d3d11.h>
#include <dbghelp.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <windowsx.h>
#include <winhttp.h>

#include <algorithm>
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "winhttp.lib")

#include "app.h"
#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"
#include "present_dx11.h"
#include "resource.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace {

const wchar_t* kClassName = L"shredline";
// WM_COPYDATA from a second start: the command line to act on.
constexpr ULONG_PTR kCopyOpen = 0x46574F50;  // 'FWOP'

ID3D11Device* device = nullptr;
ID3D11DeviceContext* context = nullptr;
IDXGISwapChain* swapChain = nullptr;
ID3D11RenderTargetView* target = nullptr;
UINT resizeW = 0, resizeH = 0;

HWND hwnd = nullptr;
std::unique_ptr<fw::App> app;
int framesWanted = 2;

std::string narrow(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}

std::string knownFolder(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    std::string out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p))) out = narrow(p);
    CoTaskMemFree(p);
    return out;
}

// The command line, parsed.
struct Args {
    std::string file;
    fw::StartAt at;
    std::string shot, theme;
    int frames = 30, w = 1400, h = 900;
};

Args parseArgs(const wchar_t* cmdLine) {
    Args a;
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(cmdLine, &argc);
    // CommandLineToArgvW on an empty string gives the exe; wWinMain's
    // cmdLine has no exe, so every argument counts.
    if (!argv) return a;
    for (int i = 0; i < argc; i++) {
        std::wstring s = argv[i];
        if (*cmdLine == 0) break;
        if (s == L"--bar" && i + 1 < argc) a.at.bar = _wtoi(argv[++i]);
        else if (s == L"--track" && i + 1 < argc) a.at.track = _wtoi(argv[++i]);
        else if (s == L"--loop" && i + 1 < argc) swscanf_s(argv[++i], L"%d-%d", &a.at.loopFrom, &a.at.loopTo);
        else if (s == L"--shot" && i + 1 < argc) a.shot = narrow(argv[++i]);
        else if (s == L"--frames" && i + 1 < argc) a.frames = _wtoi(argv[++i]);
        else if (s == L"--theme" && i + 1 < argc) a.theme = narrow(argv[++i]);
        else if (s == L"--size" && i + 1 < argc) swscanf_s(argv[++i], L"%dx%d", &a.w, &a.h);
        else if (!s.empty() && s[0] != L'-') a.file = narrow(s);
    }
    LocalFree(argv);
    return a;
}

// httpGet fetches a URL with WinHTTP, waiting for it: the status (0 if it
// couldn't be reached) and the body.
int httpGet(const std::string& url, std::string& body) {
    std::wstring wurl(url.begin(), url.end());
    URL_COMPONENTS u = {};
    u.dwStructSize = sizeof u;
    wchar_t host[256] = {}, path[2048] = {};
    u.lpszHostName = host;
    u.dwHostNameLength = 256;
    u.lpszUrlPath = path;
    u.dwUrlPathLength = 2048;
    wchar_t extra[2048] = {};
    u.lpszExtraInfo = extra;
    u.dwExtraInfoLength = 2048;
    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &u)) return 0;
    int status = 0;
    HINTERNET session = WinHttpOpen(L"Shredline", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET conn = session ? WinHttpConnect(session, host, u.nPort, 0) : nullptr;
    std::wstring target = std::wstring(path) + extra;
    HINTERNET req = conn ? WinHttpOpenRequest(conn, L"GET", target.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                              u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0)
                         : nullptr;
    if (req) WinHttpSetTimeouts(req, 10000, 10000, 15000, 20000);
    if (req && WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(req, nullptr)) {
        DWORD code = 0, size = sizeof code;
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &size, WINHTTP_NO_HEADER_INDEX);
        status = int(code);
        for (DWORD avail = 0; WinHttpQueryDataAvailable(req, &avail) && avail > 0 && body.size() < (16u << 20);) {
            std::string chunk(avail, '\0');
            DWORD read = 0;
            if (!WinHttpReadData(req, chunk.data(), avail, &read) || read == 0) break;
            body.append(chunk.data(), read);
        }
    }
    if (req) WinHttpCloseHandle(req);
    if (conn) WinHttpCloseHandle(conn);
    if (session) WinHttpCloseHandle(session);
    return status;
}

// httpGetFile downloads a URL with WinHTTP into a file, waiting for it,
// telling progress how far it's got when the size is known.
bool httpGetFile(const std::string& url, const std::wstring& path, const std::function<void(double)>& progress) {
    std::wstring wurl(url.begin(), url.end());
    URL_COMPONENTS u = {};
    u.dwStructSize = sizeof u;
    wchar_t host[256] = {}, upath[2048] = {};
    u.lpszHostName = host;
    u.dwHostNameLength = 256;
    u.lpszUrlPath = upath;
    u.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &u)) return false;
    bool ok = false;
    HINTERNET session = WinHttpOpen(L"Shredline", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET conn = session ? WinHttpConnect(session, host, u.nPort, 0) : nullptr;
    HINTERNET req = conn ? WinHttpOpenRequest(conn, L"GET", upath, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                              u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0)
                         : nullptr;
    if (req) WinHttpSetTimeouts(req, 10000, 10000, 30000, 30000);
    if (req && WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(req, nullptr)) {
        DWORD code = 0, size = sizeof code;
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &size, WINHTTP_NO_HEADER_INDEX);
        wchar_t lenText[32] = {};
        DWORD lenSize = sizeof lenText;
        double total = 0;
        if (WinHttpQueryHeaders(req, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, lenText, &lenSize, WINHTTP_NO_HEADER_INDEX))
            total = _wtof(lenText);
        if (code == 200) {
            const std::wstring part = path + L".part";
            if (FILE* f = _wfopen(part.c_str(), L"wb")) {
                double got = 0;
                ok = true;
                std::vector<char> buf(1 << 16);
                for (;;) {
                    DWORD read = 0;
                    if (!WinHttpReadData(req, buf.data(), DWORD(buf.size()), &read)) {
                        ok = false;
                        break;
                    }
                    if (read == 0) break;
                    if (fwrite(buf.data(), 1, read, f) != read) {
                        ok = false;
                        break;
                    }
                    got += read;
                    if (total > 0) progress(got / total);
                }
                fclose(f);
                ok = ok && (total <= 0 || got == total);
                if (ok) ok = MoveFileExW(part.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
                if (!ok) DeleteFileW(part.c_str());
            }
        }
    }
    if (req) WinHttpCloseHandle(req);
    if (conn) WinHttpCloseHandle(conn);
    if (session) WinHttpCloseHandle(session);
    return ok;
}

class WinPlatform : public fw::Platform {
public:
    void FetchFile(const std::string& url, const std::string& path, std::function<void(double)> progress, std::function<void(bool)> done) override {
        if (test) return done(false);
        std::thread([url, path, progress, done] {
            const int n = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
            std::wstring w(size_t(std::max(0, n - 1)), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, w.data(), n);
            done(httpGetFile(url, w, progress));
        }).detach();
    }
    void Fetch(const std::string& url, std::function<void(int, std::string)> done) override {
        if (test) return done(0, {});  // tests stay off the network
        std::thread([url, done] {
            std::string body;
            int status = httpGet(url, body);
            done(status, std::move(body));
        }).detach();
    }
    bool test = false;
    bool Audio() override { return !test; }
    // Tests keep their settings apart from the real ones.
    std::string ConfigDir() override {
        if (test) {
            wchar_t tmp[MAX_PATH];
            GetTempPathW(MAX_PATH, tmp);
            return narrow(tmp) + "shredline-test";
        }
        return knownFolder(FOLDERID_RoamingAppData) + "\\shredline";
    }
    std::string OldConfigDir() override { return test ? std::string() : knownFolder(FOLDERID_RoamingAppData) + "\\fretwork"; }
    std::vector<std::string> LibraryDirs() override {
        std::vector<std::string> out;
        std::string docs = knownFolder(FOLDERID_Documents), down = knownFolder(FOLDERID_Downloads);
        if (!docs.empty()) out.push_back(docs + "\\guitar");
        if (!down.empty()) out.push_back(down);
        return out;
    }
    std::string FontFile(bool bold) override {
        std::string fonts = knownFolder(FOLDERID_Fonts);
        return fonts + (bold ? "\\seguisb.ttf" : "\\segoeui.ttf");
    }
    const std::vector<uint8_t>& HighwayFont() override {
        if (hf_.empty()) {
            HMODULE m = GetModuleHandleW(nullptr);
            if (HRSRC r = FindResourceW(m, MAKEINTRESOURCEW(IDR_HWFONT), RT_RCDATA)) {
                auto* p = static_cast<const uint8_t*>(LockResource(LoadResource(m, r)));
                hf_.assign(p, p + SizeofResource(m, r));
            }
        }
        return hf_;
    }
    const std::vector<uint8_t>& WemCodebooks() override {
        if (wb_.empty()) {
            HMODULE m = GetModuleHandleW(nullptr);
            if (HRSRC r = FindResourceW(m, MAKEINTRESOURCEW(IDR_WEMBOOKS), RT_RCDATA)) {
                auto* p = static_cast<const uint8_t*>(LockResource(LoadResource(m, r)));
                wb_.assign(p, p + SizeofResource(m, r));
            }
        }
        return wb_;
    }
    std::string SymbolFontFile() override { return knownFolder(FOLDERID_Fonts) + "\\seguisym.ttf"; }
    const std::vector<uint8_t>& SoundFont() override {
        if (sf_.empty()) {
            HMODULE m = GetModuleHandleW(nullptr);
            if (HRSRC r = FindResourceW(m, MAKEINTRESOURCEW(IDR_SOUNDFONT), RT_RCDATA)) {
                HGLOBAL g = LoadResource(m, r);
                auto* p = static_cast<const uint8_t*>(LockResource(g));
                sf_.assign(p, p + SizeofResource(m, r));
            }
        }
        return sf_;
    }
    void Minimise() override { ShowWindow(hwnd, SW_MINIMIZE); }
    void ToggleMaximise() override { ShowWindow(hwnd, Maximised() ? SW_RESTORE : SW_MAXIMIZE); }
    bool Maximised() override { return IsZoomed(hwnd); }
    void Quit() override {
        savePlace();
        SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_HIDEWINDOW | SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
        DestroyWindow(hwnd);
    }
    void SetTitle(const std::string& t) override { SetWindowTextW(hwnd, widen(t).c_str()); }
    bool PickFile(std::string& path) override {
        wchar_t buf[4096] = L"";
        OPENFILENAMEW of{sizeof(of)};
        of.hwndOwner = hwnd;
        of.lpstrFilter = L"Tabs\0*.gp;*.gp3;*.gp4;*.gp5;*.gpx;*.psarc;*.mid;*.midi\0All files\0*.*\0";
        of.lpstrFile = buf;
        of.nMaxFile = DWORD(std::size(buf));
        of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER;
        if (!GetOpenFileNameW(&of)) return false;
        path = narrow(buf);
        return true;
    }
    bool CanPickAudio() override { return true; }
    bool PickAudio(std::string& path) override {
        wchar_t buf[4096] = L"";
        OPENFILENAMEW of{sizeof(of)};
        of.hwndOwner = hwnd;
        of.lpstrFilter = L"Recordings\0*.mp3;*.wav;*.flac;*.ogg;*.oga\0All files\0*.*\0";
        of.lpstrFile = buf;
        of.nMaxFile = DWORD(std::size(buf));
        of.lpstrTitle = L"Add a recording to play along with";
        of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER;
        if (!GetOpenFileNameW(&of)) return false;
        path = narrow(buf);
        framesWanted = 3;
        return true;
    }
    // PickFolder is Explorer's folder picker; the app waits for it, as it
    // does for PickFile's.
    void PickFolder() override {
        IFileOpenDialog* dlg = nullptr;
        if (FAILED(CoCreateInstance(__uuidof(FileOpenDialog), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) || !dlg) return;
        std::string path;
        DWORD options = 0;
        if (SUCCEEDED(dlg->GetOptions(&options))) dlg->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
        dlg->SetTitle(L"Add a folder of tabs");
        if (SUCCEEDED(dlg->Show(hwnd))) {  // fails if cancelled
            IShellItem* item = nullptr;
            if (SUCCEEDED(dlg->GetResult(&item)) && item) {
                PWSTR p = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &p)) && p) path = narrow(p);
                CoTaskMemFree(p);
                item->Release();
            }
        }
        dlg->Release();
        framesWanted = 3;
        if (!path.empty() && app) app->AddLibraryFolder(path);
    }

    // Full screen is the window without its frame's styles, over the
    // whole of the monitor it's on (the taskbar gives way to a window
    // like that); leaving puts back the place it had, maximised or not.
    // It isn't kept for next time.
    void SetFullScreen(bool on) override {
        if (on == full_ || !hwnd || test) return;
        const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
        if (on) {
            MONITORINFO mi{sizeof(mi)};
            WINDOWPLACEMENT wp{sizeof(wp)};
            if (!GetWindowPlacement(hwnd, &wp) || !GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi)) return;
            before_ = wp;
            full_ = true;  // before the window changes: its messages ask
            // A maximised window stops being one (its placement, kept
            // above, maximises it again on the way back): left maximised,
            // it wouldn't be given its old size back.
            SetWindowLongPtrW(hwnd, GWL_STYLE, style & ~LONG_PTR(WS_OVERLAPPEDWINDOW | WS_MAXIMIZE));
            SetWindowPos(hwnd, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                         mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        } else {
            full_ = false;
            SetWindowLongPtrW(hwnd, GWL_STYLE, style | WS_OVERLAPPEDWINDOW);
            SetWindowPlacement(hwnd, &before_);
            SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        }
        framesWanted = 3;  // drawn again at its new size
    }
    bool FullScreen() override { return full_; }

    // savePlace keeps the window's size and place for next time: in full
    // screen, the ones it will go back to.
    void savePlace() {
        if (!app || !hwnd || test) return;
        WINDOWPLACEMENT wp{sizeof(wp)};
        if (full_) wp = before_;
        else if (!GetWindowPlacement(hwnd, &wp)) return;
        auto& s = app->Settings();
        const RECT& r = wp.rcNormalPosition;
        s.windowX = r.left, s.windowY = r.top, s.windowW = r.right - r.left, s.windowH = r.bottom - r.top;
        s.maximised = wp.showCmd == SW_SHOWMAXIMIZED;
        app->SaveSettings();
    }

private:
    std::vector<uint8_t> hf_;
    std::vector<uint8_t> wb_;
    std::vector<uint8_t> sf_;
    bool full_ = false;
    WINDOWPLACEMENT before_{sizeof(WINDOWPLACEMENT)};  // the window's place before full screen
};

WinPlatform platform;

fw::Present present;  // the 10-bit frame, dithered to the window
int targetW = 0, targetH = 0;

// createTarget is false if the back buffer couldn't be had (the device
// was lost).
bool createTarget() {
    ID3D11Texture2D* back = nullptr;
    if (FAILED(swapChain->GetBuffer(0, IID_PPV_ARGS(&back))) || !back) return false;
    HRESULT hr = device->CreateRenderTargetView(back, nullptr, &target);
    D3D11_TEXTURE2D_DESC d;
    back->GetDesc(&d);
    targetW = int(d.Width), targetH = int(d.Height);
    back->Release();
    return SUCCEEDED(hr) && target;
}

void releaseTarget() {
    if (target) target->Release();
    target = nullptr;
}

bool createDevice() {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2,
                                               D3D11_SDK_VERSION, &sd, &swapChain, &device, nullptr, &context);
    if (hr == DXGI_ERROR_UNSUPPORTED)
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels, 2, D3D11_SDK_VERSION,
                                           &sd, &swapChain, &device, nullptr, &context);
    if (FAILED(hr)) return false;
    return createTarget();
}

void destroyDevice() {
    present.Release();
    releaseTarget();
    if (swapChain) swapChain->Release();
    if (context) context->Release();
    if (device) device->Release();
    swapChain = nullptr, context = nullptr, device = nullptr;
}

// recreateDevice starts Direct3D again after the device was lost (a
// driver reset, or the graphics card changing); false if it can't.
bool recreateDevice() {
    ImGui_ImplDX11_Shutdown();
    destroyDevice();
    present = fw::Present();
    if (!createDevice()) return false;
    ImGui_ImplDX11_Init(device, context);
    return true;
}

// saveShot writes the back buffer to a 24-bit BMP.
bool saveShot(const std::string& path) {
    ID3D11Texture2D* back = nullptr;
    if (FAILED(swapChain->GetBuffer(0, IID_PPV_ARGS(&back)))) return false;
    D3D11_TEXTURE2D_DESC d;
    back->GetDesc(&d);
    d.Usage = D3D11_USAGE_STAGING;
    d.BindFlags = 0;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    d.MiscFlags = 0;
    ID3D11Texture2D* staging = nullptr;
    bool ok = false;
    if (SUCCEEDED(device->CreateTexture2D(&d, nullptr, &staging))) {
        context->CopyResource(staging, back);
        D3D11_MAPPED_SUBRESOURCE m;
        if (SUCCEEDED(context->Map(staging, 0, D3D11_MAP_READ, 0, &m))) {
            int w = int(d.Width), h = int(d.Height), row = (w * 3 + 3) & ~3;
            BITMAPFILEHEADER fh{};
            BITMAPINFOHEADER ih{sizeof(ih)};
            ih.biWidth = w, ih.biHeight = h, ih.biPlanes = 1, ih.biBitCount = 24;
            ih.biSizeImage = DWORD(row * h);
            fh.bfType = 0x4D42;
            fh.bfOffBits = sizeof(fh) + sizeof(ih);
            fh.bfSize = fh.bfOffBits + ih.biSizeImage;
            if (FILE* f = _wfopen(widen(path).c_str(), L"wb")) {
                fwrite(&fh, sizeof fh, 1, f);
                fwrite(&ih, sizeof ih, 1, f);
                std::vector<uint8_t> line(size_t(row), 0);
                for (int y = h - 1; y >= 0; y--) {
                    const uint8_t* src = static_cast<const uint8_t*>(m.pData) + size_t(y) * m.RowPitch;
                    for (int x = 0; x < w; x++) {
                        line[size_t(x) * 3 + 0] = src[x * 4 + 2];
                        line[size_t(x) * 3 + 1] = src[x * 4 + 1];
                        line[size_t(x) * 3 + 2] = src[x * 4 + 0];
                    }
                    fwrite(line.data(), 1, line.size(), f);
                }
                fclose(f);
                ok = true;
            }
            context->Unmap(staging, 0);
        }
        staging->Release();
    }
    back->Release();
    return ok;
}

void applyDarkFrame() {
    if (!app) return;
    BOOL v = app->Settings().theme != fw::Theme::Light;
    DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &v, sizeof(v));
}

// While the window is dragged or sized: the thread asking for frames.
constexpr UINT kMoveFrame = WM_APP + 7;
std::thread moveFrames;
std::atomic<bool> moving{false}, moveFramePending{false};

void startMoveFrames(HWND h) {
    if (moving.exchange(true)) return;
    moveFrames = std::thread([h] {
        while (moving) {
            // The next refresh of the desktop; a sleep if that fails.
            if (FAILED(DwmFlush())) Sleep(8);
            if (moving && !moveFramePending.exchange(true)) PostMessageW(h, kMoveFrame, 0, 0);
        }
    });
}

void stopMoveFrames() {
    if (!moving.exchange(false)) return;
    if (moveFrames.joinable()) moveFrames.join();
    moveFramePending = false;
}

void renderFrame() {
    static bool rendering = false;
    if (rendering || !app) return;
    rendering = true;
    if (resizeW != 0) {
        // Nothing may still hold the window's buffers, the context's
        // bindings included, or they can't be resized.
        releaseTarget();
        context->OMSetRenderTargets(0, nullptr, nullptr);
        context->ClearState();
        context->Flush();
        HRESULT hr = swapChain->ResizeBuffers(0, resizeW, resizeH, DXGI_FORMAT_UNKNOWN, 0);
        resizeW = resizeH = 0;
        bool lost = hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET;
        if (lost || !createTarget()) {
            if (!recreateDevice()) {
                rendering = false;
                PostQuitMessage(1);
                return;
            }
        }
    }
    if (!target) {
        rendering = false;
        return;
    }
    if (app->FontsDirty()) {
        app->ReloadFonts();
        ImGui_ImplDX11_InvalidateDeviceObjects();
    }
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    app->Frame();
    ImGui::Render();
    const ImVec4& bg = app->Background();
    const float clear[4] = {bg.x, bg.y, bg.z, 1};
    ID3D11RenderTargetView* into = present.Begin(device, target, targetW, targetH);
    context->OMSetRenderTargets(1, &into, nullptr);
    context->ClearRenderTargetView(into, clear);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    present.End(context, target);
    // Being dragged, the frames are already in step with the screen (the
    // thread waits for each refresh): waiting again here would leave the
    // mouse no time.
    HRESULT hr = swapChain->Present(platform.test || moving ? 0 : 1, 0);
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
        if (!recreateDevice()) PostQuitMessage(1);
    }
    rendering = false;
}

// hitTest: a band inside the edges resizes (there's no frame), and the
// title bar's empty space drags the window.
LRESULT hitTest(HWND h, LPARAM lParam) {
    POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    ScreenToClient(h, &pt);
    RECT rc;
    GetClientRect(h, &rc);
    if (!IsZoomed(h) && !platform.FullScreen()) {
        UINT dpi = GetDpiForWindow(h);
        int band = GetSystemMetricsForDpi(SM_CXFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
        int corner = band * 2;
        bool left = pt.x < band, right = pt.x >= rc.right - band;
        bool top = pt.y < band, bottom = pt.y >= rc.bottom - band;
        bool nearLeft = pt.x < corner, nearRight = pt.x >= rc.right - corner;
        bool nearTop = pt.y < corner, nearBottom = pt.y >= rc.bottom - corner;
        if ((top && nearLeft) || (left && nearTop)) return HTTOPLEFT;
        if ((top && nearRight) || (right && nearTop)) return HTTOPRIGHT;
        if ((bottom && nearLeft) || (left && nearBottom)) return HTBOTTOMLEFT;
        if ((bottom && nearRight) || (right && nearBottom)) return HTBOTTOMRIGHT;
        if (top) return HTTOP;
        if (bottom) return HTBOTTOM;
        if (left) return HTLEFT;
        if (right) return HTRIGHT;
    }
    if (app && app->InCaption(float(pt.x), float(pt.y))) return HTCAPTION;
    return HTCLIENT;
}

LRESULT CALLBACK wndProc(HWND h, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(h, msg, wParam, lParam)) return true;
    switch (msg) {
    case WM_NCCALCSIZE:
        if (wParam) {
            // All client area, but a maximised window keeps inside the
            // screen's work area (Windows hangs its frame off the edges).
            // Full screen has no frame to hang, and is the whole monitor.
            if (IsZoomed(h) && !platform.FullScreen()) {
                auto* p = reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam);
                UINT dpi = GetDpiForWindow(h);
                int fx = GetSystemMetricsForDpi(SM_CXFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
                int fy = GetSystemMetricsForDpi(SM_CYFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
                p->rgrc[0].left += fx;
                p->rgrc[0].right -= fx;
                p->rgrc[0].top += fy;
                p->rgrc[0].bottom -= fy;
            }
            return 0;
        }
        break;
    case WM_NCHITTEST: return hitTest(h, lParam);
    case WM_SIZE:
        if (wParam != SIZE_MINIMIZED) {
            resizeW = LOWORD(lParam);
            resizeH = HIWORD(lParam);
            if (IsWindowVisible(h)) renderFrame();
        }
        return 0;
    // Dragging or sizing the window runs Windows' own loop until it's let
    // go, which ours waits behind: meanwhile a thread waits for each
    // screen refresh and asks for a frame, so playing goes on moving, in
    // step with the screen.
    case WM_ENTERSIZEMOVE: startMoveFrames(h); return 0;
    case kMoveFrame:
        moveFramePending = false;
        // A posted message comes before the mouse in Windows' queue: with
        // a frame always asked for, sizing would never see the mouse move
        // and the window would stick. So the mouse goes first (sizing
        // draws on each WM_SIZE anyway).
        if (HIWORD(GetQueueStatus(QS_INPUT)) & QS_INPUT) return 0;
        renderFrame();
        return 0;
    case WM_EXITSIZEMOVE:
        stopMoveFrames();
        platform.savePlace();
        return 0;
    case WM_GETMINMAXINFO: {
        float scale = ImGui_ImplWin32_GetDpiScaleForHwnd(h);
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
        mmi->ptMinTrackSize = {LONG(560 * scale), LONG(320 * scale)};
        return 0;
    }
    case WM_DPICHANGED: {
        if (app) {
            app->SetScale(float(HIWORD(wParam)) / 96.0f);
            ImGui_ImplDX11_InvalidateDeviceObjects();
        }
        const RECT* r = reinterpret_cast<RECT*>(lParam);
        SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_DROPFILES: {
        auto drop = reinterpret_cast<HDROP>(wParam);
        std::vector<std::string> paths;
        UINT n = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < n; i++) {
            wchar_t buf[4096];
            if (DragQueryFileW(drop, i, buf, UINT(std::size(buf)))) paths.push_back(narrow(buf));
        }
        DragFinish(drop);
        if (app) app->Drop(paths);
        return 0;
    }
    case WM_COPYDATA: {
        auto* cd = reinterpret_cast<COPYDATASTRUCT*>(lParam);
        if (cd->dwData == kCopyOpen && app) {
            std::wstring line(static_cast<const wchar_t*>(cd->lpData), cd->cbData / sizeof(wchar_t));
            Args a = parseArgs(line.c_str());
            if (!a.file.empty()) app->Open(a.file, a.at);
            if (IsIconic(h)) ShowWindow(h, SW_RESTORE);
            SetForegroundWindow(h);
        }
        return TRUE;
    }
    case WM_CLOSE:
        if (app) app->RequestClose();
        return 0;
    case WM_ENDSESSION:
        if (wParam) platform.savePlace();
        return 0;
    case WM_SYSCOMMAND:
        // Alt on its own would open the window menu and eat the next key
        // (Alt+Up/Down moves notes).
        if ((wParam & 0xfff0) == SC_KEYMENU) return 0;
        break;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, msg, wParam, lParam);
}

}  // namespace

// crashed writes what went wrong, and where, to crash.log in the app's
// folder of settings (with a minidump beside it), so a crash can be found.
LONG WINAPI crashed(EXCEPTION_POINTERS* ep) {
    static std::atomic<bool> once{false};
    if (once.exchange(true)) return EXCEPTION_CONTINUE_SEARCH;
    wchar_t dir[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"APPDATA", dir, MAX_PATH);
    if (n == 0 || n >= MAX_PATH - 40) return EXCEPTION_CONTINUE_SEARCH;
    std::wstring base = std::wstring(dir) + L"\\shredline";
    CreateDirectoryW(base.c_str(), nullptr);
    HMODULE exe = GetModuleHandleW(nullptr);
    auto rva = [&](DWORD64 a) -> long long {
        HMODULE m = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(a), &m);
        return m == exe ? (long long)(a - DWORD64(exe)) : -1;
    };
    if (FILE* f = _wfopen((base + L"\\crash.log").c_str(), L"a")) {
        SYSTEMTIME t;
        GetLocalTime(&t);
        std::fprintf(f, "%04d-%02d-%02d %02d:%02d:%02d crash %08lX at %p (exe+%llX)\n", t.wYear, t.wMonth, t.wDay, t.wHour,
                     t.wMinute, t.wSecond, ep->ExceptionRecord->ExceptionCode, ep->ExceptionRecord->ExceptionAddress,
                     rva(DWORD64(ep->ExceptionRecord->ExceptionAddress)));
        // The stack, as offsets into the exe (-1: in another module).
        CONTEXT c = *ep->ContextRecord;
        STACKFRAME64 sf{};
        sf.AddrPC.Offset = c.Rip, sf.AddrPC.Mode = AddrModeFlat;
        sf.AddrFrame.Offset = c.Rbp, sf.AddrFrame.Mode = AddrModeFlat;
        sf.AddrStack.Offset = c.Rsp, sf.AddrStack.Mode = AddrModeFlat;
        HANDLE proc = GetCurrentProcess(), thread = GetCurrentThread();
        SymInitialize(proc, nullptr, TRUE);
        for (int i = 0; i < 40 && StackWalk64(IMAGE_FILE_MACHINE_AMD64, proc, thread, &sf, &c, nullptr,
                                                SymFunctionTableAccess64, SymGetModuleBase64, nullptr);
             i++) {
            long long r = rva(sf.AddrPC.Offset);
            if (r >= 0) std::fprintf(f, "  exe+%llX\n", r);
            else std::fprintf(f, "  %p\n", (void*)sf.AddrPC.Offset);
        }
        std::fclose(f);
    }
    HANDLE dump = CreateFileW((base + L"\\crash.dmp").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (dump != INVALID_HANDLE_VALUE) {
        MINIDUMP_EXCEPTION_INFORMATION mi{GetCurrentThreadId(), ep, FALSE};
        MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), dump, MiniDumpNormal, &mi, nullptr, nullptr);
        CloseHandle(dump);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR cmdLine, int show) {
    SetUnhandledExceptionFilter(crashed);
    Args args = parseArgs(cmdLine);
    platform.test = !args.shot.empty();
    // One at a time: a second start passes on its command line.
    HANDLE mutex = platform.test ? nullptr : CreateMutexW(nullptr, TRUE, L"Local\\shredline");
    if (!platform.test && GetLastError() == ERROR_ALREADY_EXISTS) {
        for (int i = 0; i < 20; i++) {
            if (HWND other = FindWindowW(kClassName, nullptr)) {
                AllowSetForegroundWindow(ASFW_ANY);
                std::wstring line = cmdLine;
                COPYDATASTRUCT cd{kCopyOpen, DWORD((line.size() + 1) * sizeof(wchar_t)), line.data()};
                SendMessageW(other, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&cd));
                return 0;
            }
            Sleep(100);
        }
        return 0;
    }
    ImGui_ImplWin32_EnableDpiAwareness();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    WNDCLASSEXW wc{sizeof(wc)};
    wc.style = CS_CLASSDC;
    wc.lpfnWndProc = wndProc;
    wc.hInstance = instance;
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_APP));
    wc.hIconSm = (HICON)LoadImageW(instance, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                   GetSystemMetrics(SM_CYSMICON), 0);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    RegisterClassExW(&wc);

    // A test window never takes the foreground, even when the window in
    // front closes, and has no taskbar button.
    DWORD ex = platform.test ? WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW : WS_EX_ACCEPTFILES;
    hwnd = CreateWindowExW(ex, kClassName, L"Shredline", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                           1400, 900, nullptr, nullptr, instance, nullptr);
    MARGINS margins{0, 0, 0, 1};
    DwmExtendFrameIntoClientArea(hwnd, &margins);
    if (!createDevice()) {
        MessageBoxW(nullptr, L"Couldn't start Direct3D 11.", L"Shredline", MB_ICONERROR);
        return 1;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(device, context);

    app = std::make_unique<fw::App>(&platform);
    float scale = ImGui_ImplWin32_GetDpiScaleForHwnd(hwnd);
    app->SetScale(scale);
    if (!args.theme.empty()) app->Settings().theme = fw::ThemeFromName(args.theme.c_str());
    applyDarkFrame();

    if (platform.test) {
        // Off every screen, at the back, never activated.
        int vx = GetSystemMetrics(SM_XVIRTUALSCREEN), vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
        SetWindowPos(hwnd, HWND_BOTTOM, vx + vw + 100, 0, args.w, args.h, SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_FRAMECHANGED);
        if (!args.file.empty()) app->Open(args.file, args.at);
        for (int i = 0; i < args.frames; i++) {
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
            app->Advance(1.0 / 60);
            renderFrame();
        }
        int rc = saveShot(args.shot) ? 0 : 2;
        app.reset();
        SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_HIDEWINDOW | SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
        DestroyWindow(hwnd);
        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        destroyDevice();
        return rc;
    }

    // Where it was left, if that's still on a screen; else centred on the
    // main one.
    const auto& s = app->Settings();
    RECT want{s.windowX, s.windowY, s.windowX + s.windowW, s.windowY + s.windowH};
    bool placed = s.windowX != -1 && MonitorFromRect(&want, MONITOR_DEFAULTTONULL) != nullptr && s.windowW > 200;
    if (!placed) {
        MONITORINFO mi{sizeof(mi)};
        GetMonitorInfoW(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY), &mi);
        int w = std::min(int(1400 * scale), int(mi.rcWork.right - mi.rcWork.left));
        int h = std::min(int(900 * scale), int(mi.rcWork.bottom - mi.rcWork.top));
        want = {(mi.rcWork.left + mi.rcWork.right - w) / 2, (mi.rcWork.top + mi.rcWork.bottom - h) / 2, 0, 0};
        want.right = want.left + w;
        want.bottom = want.top + h;
    }
    WINDOWPLACEMENT wp{sizeof(wp)};
    GetWindowPlacement(hwnd, &wp);
    wp.rcNormalPosition = want;
    // Started minimised or without focus (a shortcut's "Run" setting, or a
    // script), keep it that way.
    bool quiet = show == SW_SHOWMINNOACTIVE || show == SW_SHOWNOACTIVATE || show == SW_SHOWNA || show == SW_MINIMIZE ||
                 show == SW_SHOWMINIMIZED;
    bool minimised = show == SW_SHOWMINNOACTIVE || show == SW_MINIMIZE || show == SW_SHOWMINIMIZED;
    wp.showCmd = minimised ? SW_SHOWMINNOACTIVE : quiet ? SW_SHOWNOACTIVATE : s.maximised ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
    if (quiet) wp.flags |= WPF_SETMINPOSITION, wp.ptMinPosition = {-32000, -32000};
    SetWindowPlacement(hwnd, &wp);
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    UpdateWindow(hwnd);
    if (!args.file.empty()) app->Open(args.file, args.at);

    // Draw on input and while playing (the cursor moves); otherwise wait.
    bool running = true;
    fw::Theme lastTheme = app->Settings().theme;
    while (running) {
        bool visible = IsWindowVisible(hwnd) && !IsIconic(hwnd);
        DWORD timeout = framesWanted > 0 || (visible && app->Animating()) ? 0 : 500;
        MsgWaitForMultipleObjectsEx(0, nullptr, timeout, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) running = false;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            framesWanted = 2;
        }
        if (!running) break;
        if (!visible) {
            framesWanted = 0;
            continue;
        }
        renderFrame();
        if (app->Settings().theme != lastTheme) {
            lastTheme = app->Settings().theme;
            applyDarkFrame();
        }
        if (framesWanted > 0) framesWanted--;
    }

    app.reset();
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    destroyDevice();
    CoUninitialize();
    if (mutex) ReleaseMutex(mutex);
    return 0;
}
