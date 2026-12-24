// usbcam_gui.inc: the UsbCam window (live preview + controls). Included by usbcam_vcam.cpp when UCV_GUI is defined.
// Uses SDL2 for the window and Dear ImGui (MIT) for the controls. Original code.
#define SDL_MAIN_HANDLED
#include <SDL.h>
#include "imgui.h"
#include "imgui_impl_sdl2.h"
#include "imgui_impl_sdlrenderer2.h"
#include <algorithm>
#include <cmath>

// ---------- tiny JSON reader (phone replies) ----------
struct JV {
    char t = 0;   // o object, a array, s string, n number, b bool, z null
    double n = 0; std::string s;
    std::vector<JV> a; std::vector<std::pair<std::string, JV>> o;
    const JV* get(const char* k) const { for (auto& kv : o) if (kv.first == k) return &kv.second; return nullptr; }
    std::string str(const char* k) const { auto* v = get(k); return v && v->t == 's' ? v->s : std::string(); }
    double num(const char* k, double d = 0) const { auto* v = get(k); return v && (v->t == 'n' || v->t == 'b') ? v->n : d; }
};
static void jws(const char*& p) { while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') p++; }
static bool jparse(const char*& p, JV& v) {
    jws(p);
    if (*p == '{') {
        v.t = 'o'; p++; jws(p);
        if (*p == '}') { p++; return true; }
        for (;;) {
            jws(p); JV k; if (*p != '"' || !jparse(p, k)) return false;
            jws(p); if (*p != ':') return false; p++;
            JV val; if (!jparse(p, val)) return false;
            v.o.emplace_back(k.s, std::move(val)); jws(p);
            if (*p == ',') { p++; continue; }
            if (*p == '}') { p++; return true; }
            return false;
        }
    }
    if (*p == '[') {
        v.t = 'a'; p++; jws(p);
        if (*p == ']') { p++; return true; }
        for (;;) {
            JV val; if (!jparse(p, val)) return false;
            v.a.push_back(std::move(val)); jws(p);
            if (*p == ',') { p++; continue; }
            if (*p == ']') { p++; return true; }
            return false;
        }
    }
    if (*p == '"') {
        v.t = 's'; p++;
        while (*p && *p != '"') {
            if (*p == '\\' && p[1]) { p++; char c = *p; v.s += c == 'n' ? '\n' : c == 't' ? '\t' : c == 'u' ? '?' : c; if (c == 'u') p += 4; p++; }
            else v.s += *p++;
        }
        if (*p != '"') return false;
        p++; return true;
    }
    if (!strncmp(p, "true", 4)) { v.t = 'b'; v.n = 1; p += 4; return true; }
    if (!strncmp(p, "false", 5)) { v.t = 'b'; p += 5; return true; }
    if (!strncmp(p, "null", 4)) { v.t = 'z'; p += 4; return true; }
    char* e = nullptr; v.n = strtod(p, &e); if (e == p) return false;
    v.t = 'n'; p = e; return true;
}
static bool jparse_all(const std::string& txt, JV& v) { const char* p = txt.c_str(); return jparse(p, v); }

// ---------- saved settings (%APPDATA%\UsbCam\app.ini) ----------
struct GuiSettings {
    bool vcam = true, mirror = false, phone_default = true, light = false, preview = true, auto_update = true, mic_sync = true;
    int sync_ver = 0;          // 2 = automatic sensor compensation (old manual trims are reset once)
    int mic_trim = 0;          // fine tune of the mic sync in ms (+ = voice later)
    std::string mic;           // chosen microphone id (UTF-8), empty = Windows default
    int tsz = 0;   // text size level 0..3 = 100/125/150/200 %
    std::string cam; int w = 0, h = 0, fps = 0, br = 0;   // br in bit/s, 0 = automatic
};
static std::string settings_path() {
    const char* a = getenv("APPDATA");
    std::string d = std::string(a ? a : ".") + "\\UsbCam";
    CreateDirectoryA(d.c_str(), nullptr);
    return d + "\\app.ini";
}
static void settings_load(GuiSettings& s) {
    FILE* f = fopen(settings_path().c_str(), "r");
    if (!f) return;
    char line[300];
    while (fgets(line, sizeof line, f)) {
        char* eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        std::string k = line, v = eq + 1;
        while (!v.empty() && (v.back() == '\n' || v.back() == '\r')) v.pop_back();
        if (k == "vcam") s.vcam = v == "1";
        else if (k == "mirror") s.mirror = v == "1";
        else if (k == "phone_default") s.phone_default = v == "1";
        else if (k == "light") s.light = v == "1";
        else if (k == "preview") s.preview = v != "0";
        else if (k == "auto_update") s.auto_update = v != "0";   // no switch in the window: set auto_update=0 in app.ini to stop the automatic check
        else if (k == "mic_sync") s.mic_sync = v != "0";
        else if (k == "sync_ver") s.sync_ver = atoi(v.c_str());
        else if (k == "mic_trim") s.mic_trim = std::max(-200, std::min(500, atoi(v.c_str())));
        else if (k == "mic") s.mic = v;
        else if (k == "tsz") s.tsz = std::max(0, std::min(3, atoi(v.c_str())));
        else if (k == "cam") s.cam = v;
        else if (k == "w") s.w = atoi(v.c_str());
        else if (k == "h") s.h = atoi(v.c_str());
        else if (k == "fps") s.fps = atoi(v.c_str());
        else if (k == "br") s.br = atoi(v.c_str());
    }
    fclose(f);
}
static void settings_save(const GuiSettings& s) {
    FILE* f = fopen(settings_path().c_str(), "w");
    if (!f) return;
    fprintf(f, "vcam=%d\nmirror=%d\nphone_default=%d\nlight=%d\npreview=%d\ntsz=%d\ncam=%s\nw=%d\nh=%d\nfps=%d\nbr=%d\nauto_update=%d\nmic_sync=%d\nmic_trim=%d\nmic=%s\nsync_ver=%d\n",
            s.vcam ? 1 : 0, s.mirror ? 1 : 0, s.phone_default ? 1 : 0, s.light ? 1 : 0, s.preview ? 1 : 0, s.tsz, s.cam.c_str(), s.w, s.h, s.fps, s.br, s.auto_update ? 1 : 0, s.mic_sync ? 1 : 0, s.mic_trim, s.mic.c_str(), s.sync_ver);
    fclose(f);
}

// send the picture settings to the phone session (it restarts with them)
static void gui_apply(const GuiSettings& s, bool restart) {
    {
        std::lock_guard<std::mutex> l(g_cfgmu);
        (void)s;   // the phone owns the picture choice (saved there, shown in both apps): the stream always starts with the phone's own settings
        g_cfg.cam.clear(); g_cfg.w = g_cfg.h = g_cfg.fps = 0; g_cfg.br = 0;
    }
    if (restart) g_restart = true;
    settings_save(s);
}

// ---------- phone camera list (from the `caps` reply) ----------
struct GMode { int w = 0, h = 0; std::vector<int> fps; std::string label, note; };
struct GCam { std::string id, name; std::vector<GMode> modes; };
struct GuiState {
    GuiSettings s;
    std::string capsTxt; std::vector<GCam> cams;
    int ci = 0, mi = 0, fi = 0;
    std::string defCam; int defW = 0, defH = 0, defFps = 0;
    std::string lastSel; double pushT = -100.0;   // last phone choice taken over / time of our last change
};

static std::string cam_name(const JV& e, bool lens, std::string facing) {
    if (!facing.empty()) facing[0] = (char)toupper((unsigned char)facing[0]);
    char b[96];
    if (lens) snprintf(b, sizeof b, "%s lens %.1f mm (id %s)", facing.c_str(), e.num("focal"), e.str("id").c_str());
    else snprintf(b, sizeof b, "%s camera (id %s)", facing.c_str(), e.str("id").c_str());
    return b;
}
static void parse_caps(GuiState& g) {
    g.cams.clear();
    JV root;
    if (g.capsTxt.empty() || !jparse_all(g.capsTxt, root)) return;
    const JV* base = root.get("caps") ? root.get("caps") : &root;
    const JV* cams = base->get("cameras");
    if (!cams) return;
    if (const JV* df = base->get("default")) { g.defCam = df->str("cam"); g.defW = (int)df->num("w"); g.defH = (int)df->num("h"); g.defFps = (int)df->num("fps"); }
    auto add = [&](const JV& e, bool lens, const std::string& facing) {
        const JV* m = e.get("modes");
        if (!m || m->a.empty()) return;
        GCam c; c.id = e.str("id"); c.name = cam_name(e, lens, facing);
        for (const JV& x : m->a) {
            GMode gm; gm.w = (int)x.num("w"); gm.h = (int)x.num("h"); gm.note = x.str("note");
            char lb[96], wh[32];
            snprintf(wh, sizeof wh, "%d\xC3\x97%d", gm.w, gm.h);   // x sign (UTF-8); MUL is defined further down
            std::string nm = x.str("label");
            (void)nm;   // always the plain resolution, never a named one like 1080p in front
            snprintf(lb, sizeof lb, "%s", wh);
            gm.label = lb;
            if (const JV* f = x.get("fps")) for (const JV& q : f->a) gm.fps.push_back((int)q.n);
            if (gm.fps.empty()) gm.fps.push_back(30);
            if (gm.w > 0 && gm.h > 0) c.modes.push_back(gm);
        }
        if (!c.modes.empty()) g.cams.push_back(c);
    };
    for (const JV& c : cams->a) {
        add(c, false, c.str("facing"));
        if (const JV* ph = c.get("phys")) for (const JV& p : ph->a) add(p, true, c.str("facing"));
    }
}
static void pick_mode(GuiState& g, int wantW, int wantH, int wantFps) {
    g.mi = 0; g.fi = 0;
    if (g.cams.empty()) return;
    GCam& c = g.cams[g.ci];
    bool found = false;
    for (size_t i = 0; i < c.modes.size() && !found; i++) if (c.modes[i].w == wantW && c.modes[i].h == wantH) { g.mi = (int)i; found = true; }
    for (size_t i = 0; i < c.modes.size() && !found; i++) if (c.modes[i].h == 1080) { g.mi = (int)i; found = true; }
    GMode& m = c.modes[g.mi];
    bool ff = false;
    for (size_t i = 0; i < m.fps.size() && !ff; i++) if (m.fps[i] == wantFps) { g.fi = (int)i; ff = true; }
    for (size_t i = 0; i < m.fps.size() && !ff; i++) if (m.fps[i] == 30) { g.fi = (int)i; ff = true; }
}
static void sync_selection(GuiState& g) {
    g.ci = 0;
    if (g.cams.empty()) return;
    bool found = false;
    for (size_t i = 0; i < g.cams.size() && !found; i++) if (!g.s.cam.empty() && g.cams[i].id == g.s.cam) { g.ci = (int)i; found = true; }
    for (size_t i = 0; i < g.cams.size() && !found; i++) if (g.cams[i].id == g.defCam) { g.ci = (int)i; found = true; }
    if (found && !g.s.cam.empty() && g.cams[g.ci].id == g.s.cam) pick_mode(g, g.s.w, g.s.h, g.s.fps);
    else pick_mode(g, g.defW, g.defH, g.defFps);
}
static void commit_selection(GuiState& g) {
    if (g.cams.empty()) return;
    GCam& c = g.cams[g.ci]; GMode& m = c.modes[g.mi];
    g.s.cam = c.id; g.s.w = m.w; g.s.h = m.h; g.s.fps = m.fps[g.fi];
}

// bitrate steps shared with the phone app (its drop-down offers exactly these Mbit/s; 0 = automatic)
static const int k_br_steps[] = { 4, 6, 8, 12, 16, 20, 30, 40, 60 };
static int snap_br(int mb) {
    int best = k_br_steps[0];
    for (int v : k_br_steps) if (abs(v - mb) < abs(best - mb)) best = v;
    return best;
}
// the window changed a picture setting: save it on the phone (the phone screen then shows it too) and restart the stream with it
static void push_selection(GuiState& g) {
    char b[256];
    if (g.cams.empty()) snprintf(b, sizeof b, "{\"cmd\":\"select\",\"br\":%d}", g.s.br);   // camera list not known yet: only the bitrate
    else {
        commit_selection(g);
        snprintf(b, sizeof b, "{\"cmd\":\"select\",\"cam\":\"%s\",\"w\":%d,\"h\":%d,\"fps\":%d,\"br\":%d}", g.s.cam.c_str(), g.s.w, g.s.h, g.s.fps, g.s.br);
    }
    { std::lock_guard<std::mutex> l(g_selmu); g_pending_sel = b; }
    g.pushT = ImGui::GetTime();
    settings_save(g.s);
}
// the phone's saved choice (status reply, polled every 1.5 s) -> the window's controls; only when it changed, and not right after our own change
static void adopt_sel(GuiState& g, const std::string& pst, double now) {
    if (pst.empty() || g.cams.empty() || now - g.pushT < 4.0) return;
    { std::lock_guard<std::mutex> l(g_selmu); if (!g_pending_sel.empty()) return; }
    JV root; if (!jparse_all(pst, root)) return;
    const JV* sel = root.get("sel"); if (!sel) return;
    std::string cam = sel->str("cam");
    int w = (int)sel->num("w"), h = (int)sel->num("h"), fps = (int)sel->num("fps"), br = (int)sel->num("br"), au = (int)sel->num("auto");
    char k[160]; snprintf(k, sizeof k, "%s|%d|%d|%d|%d|%d", cam.c_str(), w, h, fps, br, au);
    if (g.lastSel == k) return;
    g.lastSel = k;
    for (size_t i = 0; i < g.cams.size(); i++) if (g.cams[i].id == cam) { g.ci = (int)i; break; }
    pick_mode(g, w, h, fps);
    commit_selection(g);
    g.s.br = au ? 0 : (br > 0 ? snap_br(br / 1000000) * 1000000 : 0);
    settings_save(g.s);
}

// ---------- Material Design 3 look: compact, high contrast (dark first, optional light) ----------
// Non-ASCII characters are written as byte escapes so the file does not depend on the compiler's source charset.
#define SEP " \xC2\xB7 "
#define MUL "\xC3\x97"
#define DEG "\xC2\xB0"
#include "usbcam_icon.h"
#include "usbcam_lucide.h"
// OBS detection: checked about every 2 s (cheap process snapshot)
static bool obs_is_open() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe = {}; pe.dwSize = sizeof pe; bool found = false;
    for (BOOL ok = Process32FirstW(snap, &pe); ok && !found; ok = Process32NextW(snap, &pe))
        found = _wcsicmp(pe.szExeFile, L"obs64.exe") == 0 || _wcsicmp(pe.szExeFile, L"obs32.exe") == 0;
    CloseHandle(snap); return found;
}
#include "usbcam_update.inc"   // update check from GitHub Releases (logic only; the dialog is drawn below)

// Every text/background pair below is >= 4.5:1 and every control outline >= 3:1 (WCAG AA), in both themes.
struct Pal {
    ImVec4 surf, card, high, pop, stage, onSurf, onVar, outl, outV, pri, onPri, secC, onSecC;
    ImVec4 ok, okC, onOkC, warn, warnC, onWarnC, err, errC, onErrC;
};
static ImVec4 Hx(unsigned c) { return ImVec4(((c >> 16) & 255) / 255.0f, ((c >> 8) & 255) / 255.0f, (c & 255) / 255.0f, 1.0f); }
static ImVec4 Mix(const ImVec4& a, const ImVec4& b, float t) { return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, 1.0f); }
static ImU32 Cu(const ImVec4& c) { return ImGui::GetColorU32(c); }   // also applies the disabled-state alpha

static Pal pal_dark() {
    Pal p;
    p.surf = Hx(0x121212); p.card = Hx(0x1D1D1D); p.high = Hx(0x2C2C2C); p.pop = Hx(0x272727); p.stage = Hx(0x0A0A0A);
    p.onSurf = Hx(0xEDEDED); p.onVar = Hx(0xCFCFCF); p.outl = Hx(0x8F8F8F); p.outV = Hx(0x393939);
    p.pri = Hx(0xD4714F); p.onPri = Hx(0x2A0E00); p.secC = Hx(0x4A2E1C); p.onSecC = Hx(0xFFE3D2);   // brand orange
    p.ok = Hx(0x7FE0A0); p.okC = Hx(0x0F4A2C); p.onOkC = Hx(0xB4F7CB);
    p.warn = Hx(0xFFC36B); p.warnC = Hx(0x57400B); p.onWarnC = Hx(0xFFE2B0);
    p.err = Hx(0xFFB4AB); p.errC = Hx(0x8C0A12); p.onErrC = Hx(0xFFE1DD);
    return p;
}
static Pal pal_light() {
    Pal p;
    p.surf = Hx(0xF4F4F4); p.card = Hx(0xFFFFFF); p.high = Hx(0xE8E8E8); p.pop = Hx(0xFFFFFF); p.stage = Hx(0xE2E2E2);
    p.onSurf = Hx(0x161616); p.onVar = Hx(0x404040); p.outl = Hx(0x707070); p.outV = Hx(0xD8D8D8);
    p.pri = Hx(0xC24A00); p.onPri = Hx(0xFFFFFF); p.secC = Hx(0xFFDCC8); p.onSecC = Hx(0x3A1400);   // brand orange (darker tone for contrast on light)
    p.ok = Hx(0x146B3A); p.okC = Hx(0xC3F2D3); p.onOkC = Hx(0x00210E);
    p.warn = Hx(0x7A4600); p.warnC = Hx(0xFFE2B8); p.onWarnC = Hx(0x2A1400);
    p.err = Hx(0xAF1414); p.errC = Hx(0xFFDAD6); p.onErrC = Hx(0x410002);
    return p;
}

static Pal g_pal;
static float g_sc = 1.0f;
// type roles: Sora (primary) = headings f_head/f_title and interactive labels f_label (buttons, segments, chips); Inter (secondary) = reading and data: f_body, f_small, f_med (field labels, values, readouts)
static ImFont *f_body = nullptr, *f_small = nullptr, *f_label = nullptr, *f_title = nullptr, *f_head = nullptr, *f_med = nullptr;   // nullptr = default font
#define S(x) ((x) * g_sc)

static void apply_theme(const Pal& p) {
    ImVec4* c = ImGui::GetStyle().Colors;
    c[ImGuiCol_Text] = p.onSurf; c[ImGuiCol_TextDisabled] = p.onVar;
    c[ImGuiCol_WindowBg] = p.surf; c[ImGuiCol_ChildBg] = p.card; c[ImGuiCol_PopupBg] = p.pop;
    c[ImGuiCol_Border] = p.outl; c[ImGuiCol_BorderShadow] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_FrameBg] = p.high; c[ImGuiCol_FrameBgHovered] = Mix(p.high, p.onSurf, 0.08f); c[ImGuiCol_FrameBgActive] = Mix(p.high, p.onSurf, 0.12f);
    c[ImGuiCol_Button] = p.secC; c[ImGuiCol_ButtonHovered] = Mix(p.secC, p.onSecC, 0.10f); c[ImGuiCol_ButtonActive] = Mix(p.secC, p.onSecC, 0.16f);
    c[ImGuiCol_Header] = p.secC; c[ImGuiCol_HeaderHovered] = Mix(p.pop, p.onSurf, 0.10f); c[ImGuiCol_HeaderActive] = Mix(p.pop, p.onSurf, 0.16f);
    c[ImGuiCol_SliderGrab] = p.pri; c[ImGuiCol_SliderGrabActive] = p.pri; c[ImGuiCol_CheckMark] = p.pri;
    c[ImGuiCol_Separator] = p.outV; c[ImGuiCol_SeparatorHovered] = p.outV; c[ImGuiCol_SeparatorActive] = p.outV;
    c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0); c[ImGuiCol_ScrollbarGrab] = p.outl;
    c[ImGuiCol_ScrollbarGrabHovered] = p.onVar; c[ImGuiCol_ScrollbarGrabActive] = p.onSurf;
    c[ImGuiCol_NavHighlight] = p.pri;
    c[ImGuiCol_ModalWindowDimBg] = ImVec4(0, 0, 0, 0.55f);
}

// ---------- text helpers ----------
static ImVec2 TSize(ImFont* f, const char* t, float wrap = 0.0f) {
    ImGui::PushFont(f); ImVec2 s = ImGui::CalcTextSize(t, nullptr, false, wrap); ImGui::PopFont(); return s;
}
static void DText(ImDrawList* dl, ImFont* f, ImVec2 pos, ImU32 col, const char* t, float wrap = 0.0f) {
    pos.x = floorf(pos.x + 0.5f); pos.y = floorf(pos.y + 0.5f);   // whole pixels: text never wobbles while things animate
    ImGui::PushFont(f); dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), pos, col, t, nullptr, wrap); ImGui::PopFont();
}
static void TextC(ImFont* f, const ImVec4& c, const char* s, bool wrap = false) {
    ImGui::PushFont(f); ImGui::PushStyleColor(ImGuiCol_Text, c);
    if (wrap) ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(s);
    if (wrap) ImGui::PopTextWrapPos();
    ImGui::PopStyleColor(); ImGui::PopFont();
}
static void SdlCol(SDL_Renderer* r, const ImVec4& c) {
    SDL_SetRenderDrawColor(r, (Uint8)(c.x * 255.0f + 0.5f), (Uint8)(c.y * 255.0f + 0.5f), (Uint8)(c.z * 255.0f + 0.5f), 255);
}
// keyboard focus ring (only while keyboard navigation is active)
static void FocusRing(ImDrawList* dl, ImVec2 a, ImVec2 b, float r) {
    if (ImGui::IsItemFocused() && ImGui::GetIO().NavVisible) dl->AddRect(ImVec2(a.x - S(2), a.y - S(2)), ImVec2(b.x + S(2), b.y + S(2)), Cu(g_pal.pri), r + S(2), 0, S(2));
}

enum { IS_ROW = 0, IS_STAGE = 1, IS_HEAD = 2 };   // icon sizes: 20dp (rows, buttons), 56dp (stage), 24dp (card headers)
static void Ico(ImDrawList* dl, int i, ImVec2 c, int size, ImU32 col);   // defined below with the icon textures

// ---------- layout system (dp) ----------
// 12 = gutter between regions and between cards, 16 = card padding, 12 = header -> controls and row -> row,
// 2 = title -> subtitle, 4 = field label -> field. All vertical gaps are explicit (item spacing is 0 inside cards).
#define GUT 12.0f
#define CPAD 16.0f
// smooth value: eases toward goal (exponential), keyed per widget; the loop redraws every frame so it just plays
static float Anim(ImGuiID id, float goal, float speed) {
    float& v = *ImGui::GetStateStorage()->GetFloatRef(id, goal);
    float dt = std::min(ImGui::GetIO().DeltaTime, 1.0f / 30.0f);   // a slow frame never makes an animation jump
    v += (goal - v) * std::min(1.0f, dt * speed);
    if (fabsf(goal - v) < 0.002f) v = goal;
    return v;
}
static bool IsLight() { return g_pal.surf.x > 0.5f; }
#define IGAP 16.0f   // gap between items inside a card (cards themselves are GUT apart)
static void Gap(float dp) { ImGui::Dummy(ImVec2(0, S(dp))); }

// card: 16dp radius, 16dp padding, 1dp outline, grows with its content
static ImGuiID g_cardKey = 0;
static void CardBegin(const char* id) {
    g_cardKey = ImGui::GetID(id) ^ 0xC0FFEEu;
    float ch = ImGui::GetStateStorage()->GetFloat(g_cardKey, 0.0f);   // height from the last frame, for the shadow
    if (ch > 0.0f && IsLight()) {   // light mode: soft drop shadow, no outline
        ImVec2 p = ImGui::GetCursorScreenPos(); float w = ImGui::GetContentRegionAvail().x;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        for (int k = 6; k >= 1; k--) {   // soft SaaS-style shadow: y-offset 4, no x-offset, gentle blur
            float e = S(1.6f) * (float)k;
            dl->AddRectFilled(ImVec2(p.x - e, p.y + S(4) - e), ImVec2(p.x + w + e, p.y + S(4) + ch + e), Cu(ImVec4(0, 0, 0, 0.010f)), S(16) + e);
        }
    }
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, S(16));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(CPAD), S(CPAD)));
    ImGui::BeginChild(id, ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar(2);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(S(8), 0));
}
static void CardEnd() {
    ImGui::PopStyleVar();
    ImVec2 p = ImGui::GetWindowPos(), s = ImGui::GetWindowSize();
    if (!IsLight()) ImGui::GetWindowDrawList()->AddRect(ImVec2(p.x + 0.5f, p.y + 0.5f), ImVec2(p.x + s.x - 0.5f, p.y + s.y - 0.5f), Cu(g_pal.outV), S(16), 0, 1.0f);   // dark mode: outline
    ImGui::EndChild();
    ImGui::GetStateStorage()->SetFloat(g_cardKey, s.y);
}
// hairline between a card header and its content: 12 above, 1 px, 12 below
static void Rule() {
    Gap(GUT);
    ImVec2 p = ImGui::GetCursorScreenPos(); float w = ImGui::GetContentRegionAvail().x;
    float y = floorf(p.y), t = std::max(1.0f, floorf(g_sc + 0.5f));   // whole pixels: no blurred line
    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(floorf(p.x), y), ImVec2(floorf(p.x + w), y + t), Cu(g_pal.outV));
    ImGui::Dummy(ImVec2(w, t));
    Gap(GUT);
}

// M3 switch, compact: 44x24dp track; the thumb grows and shows a check when on
// virtual camera on/off runs on a worker thread so the window stays responsive; the switch shows a spinner meanwhile
static std::atomic<int> g_vbusy{0};   // 0 idle, 1 turning on, 2 turning off
static std::mutex g_vmu; static bool g_vdone = false, g_vok = false, g_vwant = false; static std::string g_verr;
static void vcam_toggle_async(bool want) {
    if (g_vbusy.exchange(want ? 1 : 2) != 0) return;
    std::thread([want] {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        std::string e; bool ok = vcam_enable(want, e);
        { std::lock_guard<std::mutex> l(g_vmu); g_vok = ok; g_verr = e; g_vwant = want; g_vdone = true; }
        CoUninitialize();
    }).detach();
}
// ---- smooth vector shapes for the switch: triangle meshes with per-vertex colour (true gradients, no bands) and a 1 px alpha fringe (anti-aliased) ----
struct RPt { float x, y, nx, ny; };
// rounded rectangle outline, shrunk by `inset` (negative = grown); points run clockwise with outward unit normals
static int RRPath(RPt* o, float x0, float y0, float x1, float y1, float r, float inset) {
    x0 += inset; y0 += inset; x1 -= inset; y1 -= inset;
    r = std::max(0.0f, std::min(r - inset, std::min(x1 - x0, y1 - y0) * 0.5f));
    const float cx[4] = { x1 - r, x1 - r, x0 + r, x0 + r }, cy[4] = { y0 + r, y1 - r, y1 - r, y0 + r };
    const int SEG = 10; int n = 0;
    for (int c = 0; c < 4; c++)
        for (int k = 0; k <= SEG; k++) {
            float a = (-90.0f + 90.0f * c + 90.0f * k / SEG) * 0.017453293f, ca = cosf(a), sa = sinf(a);
            o[n++] = RPt{ cx[c] + r * ca, cy[c] + r * sa, ca, sa };
        }
    return n;   // 44
}
typedef ImVec4 (*unused_t)(float);
static ImVec4 Lerp4(const ImVec4& a, const ImVec4& b, float t) { t = t < 0 ? 0 : (t > 1 ? 1 : t); return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t); }
// band between two paths with the same point count; colour comes from f(y), alpha scaled by aA on path A and aB on path B
template <class F> static void BandAA(ImDrawList* dl, const RPt* a, float ofsA, float aA, const RPt* b, float ofsB, float aB, int n, F f) {
    unsigned base = dl->_VtxCurrentIdx; ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(6 * n, 2 * n);
    for (int i = 0; i < n; i++) {
        ImVec4 ca = f(a[i].y + a[i].ny * ofsA), cb = f(b[i].y + b[i].ny * ofsB); ca.w *= aA; cb.w *= aB;
        dl->PrimWriteVtx(ImVec2(a[i].x + a[i].nx * ofsA, a[i].y + a[i].ny * ofsA), uv, Cu(ca));
        dl->PrimWriteVtx(ImVec2(b[i].x + b[i].nx * ofsB, b[i].y + b[i].ny * ofsB), uv, Cu(cb));
    }
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n; unsigned a0 = base + 2 * i, b0 = a0 + 1, a1 = base + 2 * j, b1 = a1 + 1;
        dl->PrimWriteIdx((ImDrawIdx)a0); dl->PrimWriteIdx((ImDrawIdx)b0); dl->PrimWriteIdx((ImDrawIdx)b1);
        dl->PrimWriteIdx((ImDrawIdx)a0); dl->PrimWriteIdx((ImDrawIdx)b1); dl->PrimWriteIdx((ImDrawIdx)a1);
    }
}
// filled rounded rectangle, colour f(y) (a vertical gradient is exact: it is linear in y), soft 1 px edge
template <class F> static void FillRR(ImDrawList* dl, float x0, float y0, float x1, float y1, float r, F f) {
    RPt p[48]; int n = RRPath(p, x0, y0, x1, y1, r, 0.0f);
    unsigned base = dl->_VtxCurrentIdx; ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(3 * n, 1 + n);
    dl->PrimWriteVtx(ImVec2((x0 + x1) * 0.5f, (y0 + y1) * 0.5f), uv, Cu(f((y0 + y1) * 0.5f)));
    for (int i = 0; i < n; i++) dl->PrimWriteVtx(ImVec2(p[i].x - p[i].nx * 0.5f, p[i].y - p[i].ny * 0.5f), uv, Cu(f(p[i].y - p[i].ny * 0.5f)));
    for (int i = 0; i < n; i++) { dl->PrimWriteIdx((ImDrawIdx)base); dl->PrimWriteIdx((ImDrawIdx)(base + 1 + i)); dl->PrimWriteIdx((ImDrawIdx)(base + 1 + (i + 1) % n)); }
    BandAA(dl, p, -0.5f, 1.0f, p, 0.5f, 0.0f, n, f);
}
// outline ring of width wr, colour f(y)
template <class F> static void RingRR(ImDrawList* dl, float x0, float y0, float x1, float y1, float r, float wr, F f) {
    RPt o[48], in[48]; int n = RRPath(o, x0, y0, x1, y1, r, 0.0f); RRPath(in, x0, y0, x1, y1, r, wr);
    BandAA(dl, o, 0.5f, 0.0f, o, -0.5f, 1.0f, n, f);
    BandAA(dl, o, -0.5f, 1.0f, in, 0.5f, 1.0f, n, f);
    BandAA(dl, in, 0.5f, 1.0f, in, -0.5f, 0.0f, n, f);
}
// soft glow / shadow fading from the shape's edge outwards over `ext`
static void HaloRR(ImDrawList* dl, float x0, float y0, float x1, float y1, float r, float ext, const ImVec4& c) {
    RPt a[48], b[48]; int n = RRPath(a, x0, y0, x1, y1, r, 0.0f); RRPath(b, x0, y0, x1, y1, r, -ext);
    BandAA(dl, a, 0.0f, 1.0f, b, 0.0f, 0.0f, n, [&](float) { return c; });
}

// raised machined key (shared by the switch and the slider): soft shadow, metal gradient, gloss, lit rim. hv 0..1 = hover brightness
static void KeyGfx(ImDrawList* dl, float tx, float ty, float tw, float th, float kr, float hv) {
    const float sc = g_sc; const bool lt = IsLight();
    const ImVec4 blk(0, 0, 0, 1), wht(1, 1, 1, 1);
    auto A = [](ImVec4 c, float a) { c.w = a; return c; };
    const float tx1 = tx + tw, ty1 = ty + th;
    // soft drop shadow
    { float so = 1.6f * sc; ImVec4 sc4 = A(blk, lt ? 0.16f : 0.34f);
      HaloRR(dl, tx, ty + so, tx1, ty1 + so, kr, 4.0f * sc, sc4);
      FillRR(dl, tx, ty + so, tx1, ty1 + so, kr, [&](float) { return sc4; }); }
    // key body: metal gradient, brighter on hover
    ImVec4 top = lt ? Mix(Hx(0xFFFFFF), Hx(0xEDEDED), 0.5f * hv) : Mix(g_pal.outl, wht, 0.46f + 0.14f * hv);
    ImVec4 bot = lt ? Hx(0xC4C4C4) : Mix(g_pal.outl, blk, 0.46f - 0.08f * hv);
    FillRR(dl, tx, ty, tx1, ty1, kr, [&](float y) { return Lerp4(top, bot, (y - ty) / th); });
    // gloss on the upper half, light bounce at the bottom
    FillRR(dl, tx + 1.3f * sc, ty + 1.3f * sc, tx1 - 1.3f * sc, ty + th * 0.52f, kr - 1.3f * sc,
           [&](float y) { return A(wht, (lt ? 0.60f : 0.34f) * (1.0f - (y - ty) / (th * 0.52f)) + 0.02f); });
    FillRR(dl, tx + 1.6f * sc, ty + th * 0.64f, tx1 - 1.6f * sc, ty1 - 1.3f * sc, kr - 1.6f * sc,
           [&](float y) { return A(wht, (lt ? 0.12f : 0.12f) * ((y - ty - th * 0.64f) / (th * 0.36f))); });
    // rim: lit from above (light at the top, dark at the bottom)
    RingRR(dl, tx, ty, tx1, ty1, kr, std::max(1.2f * sc, 1.5f), [&](float y) {
        float u = (y - ty) / th; return Lerp4(A(wht, lt ? 0.95f : 0.55f), A(blk, lt ? 0.34f : 0.55f), u); });
}
// three machined ridges (dark groove with a light lip); fo = opacity
static void KeyRidges(ImDrawList* dl, float tx, float ty, float tw, float th, float fo) {
    const float sc = g_sc; const bool lt = IsLight();
    const ImVec4 blk(0, 0, 0, 1), wht(1, 1, 1, 1);
    auto A = [](ImVec4 c, float a) { c.w = a; return c; };
    if (fo <= 0.01f) return;
    const float gy0 = ty + th * 0.28f, gy1 = ty + th * 0.72f, gw = 2.0f * sc;
    for (int k = -1; k <= 1; k++) {
        float gx = tx + tw * 0.5f + k * 4.0f * sc - gw * 0.5f;
        FillRR(dl, gx, gy0, gx + gw, gy1, gw * 0.5f, [&](float y) { return A(blk, fo * (lt ? 0.30f : 0.52f) * (0.85f + 0.15f * (y - gy0) / (gy1 - gy0))); });
        FillRR(dl, gx + gw * 0.75f, gy0 + sc, gx + gw * 0.75f + sc * 1.2f, gy1 + sc, sc * 0.6f, [&](float) { return A(wht, fo * (lt ? 0.85f : 0.30f)); });
    }
}
// hardware-style rocker switch: recessed track with an LED glow when on, raised machined key with gloss, bevel and ridges, I / O mark (52x30dp)
// spin = working: the track runs a scanning light and the key shows a comet spinner. The key never changes size (hover only brightens it).
static void SwitchGfx(ImDrawList* dl, ImVec2 p, float t, float hv, float sp) {   // sp 0..1: how far into the working state (eased by the caller)
    const float sc = g_sc, w = 52.0f * sc, h = 30.0f * sc, rr = 9.0f * sc;
    const bool lt = IsLight();
    const ImVec4 blk(0, 0, 0, 1), wht(1, 1, 1, 1);
    auto A = [](ImVec4 c, float a) { c.w = a; return c; };
    const float tm = (float)ImGui::GetTime();
    const float pulse = sp * (0.5f + 0.5f * sinf(tm * 6.0f));
    const ImVec2 pe(p.x + w, p.y + h);
    // recessed track + smooth inner shadow (one linear gradient over the whole height)
    ImVec4 offc = lt ? Mix(g_pal.stage, g_pal.outl, 0.12f) : Mix(g_pal.stage, g_pal.high, 0.25f + 0.12f * hv);
    ImVec4 onc = Mix(g_pal.pri, blk, lt ? 0.0f : 0.25f), tc = Mix(offc, onc, t);
    FillRR(dl, p.x, p.y, pe.x, pe.y, rr, [&](float) { return tc; });
    const float sh = lt ? 0.26f : 0.58f;
    FillRR(dl, p.x, p.y, pe.x, pe.y, rr, [&](float y) { return A(blk, sh * (1.0f - (y - p.y) / h)); });
    // outline: grey when off (>= 3:1), bright rim when on
    ImVec4 o = Mix(g_pal.outl, Mix(g_pal.pri, wht, 0.25f), std::max(t, pulse));
    dl->AddRect(ImVec2(p.x + 0.5f * sc, p.y + 0.5f * sc), ImVec2(pe.x - 0.5f * sc, pe.y - 0.5f * sc), Cu(o), rr, 0, 1.5f * sc);
    // key geometry (fixed size)
    const float tw = 24.0f * sc, th = 22.0f * sc;
    const float tx = floorf(p.x + 4.0f * sc + (w - 8.0f * sc - tw) * t + 0.5f), ty = floorf(p.y + (h - th) * 0.5f + 0.5f), kr = 6.0f * sc;
    // I / O mark on the free side of the track
    if (sp < 0.99f) {
        const float fo = 1.0f - sp;
        if (t > 0.02f) { float x = p.x + 12.0f * sc; dl->AddRectFilled(ImVec2(x, p.y + h * 0.5f - 5.0f * sc), ImVec2(x + 2.0f * sc, p.y + h * 0.5f + 5.0f * sc), Cu(A(Mix(g_pal.pri, wht, 0.85f), t * fo)), sc); }
        if (t < 0.98f) dl->AddCircle(ImVec2(p.x + w - 12.0f * sc, p.y + h * 0.5f), 3.6f * sc, Cu(A(g_pal.outl, (1.0f - t) * fo)), 24, 1.6f * sc);
    }
    KeyGfx(dl, tx, ty, tw, th, kr, hv);
    // grip ridges <-> spinner cross-fade (sp eased by the caller): the ridges fade out while the well and comet fade in and grow
    KeyRidges(dl, tx, ty, tw, th, 1.0f - sp);
    if (sp > 0.01f) {   // dark well in the key with an orange comet circling in it
        ImVec2 c(tx + tw * 0.5f, ty + th * 0.5f); const float gr = 0.55f + 0.45f * sp, R = 6.5f * sc * gr, a0 = tm * 7.0f;
        dl->AddCircleFilled(c, R + 2.5f * sc * gr, Cu(A(blk, sp * (lt ? 0.20f : 0.45f))), 32);
        dl->AddCircle(c, R, Cu(A(wht, sp * 0.14f)), 32, 1.5f * sc);
        const int SEG = 28; const float step = 0.10f;
        for (int k = 0; k < SEG; k++) {
            dl->PathArcTo(c, R, a0 - k * step, a0 - (k + 1) * step - 0.01f, 3);
            dl->PathStroke(Cu(A(Mix(g_pal.pri, wht, k < 3 ? 0.5f : 0.15f), sp * (1.0f - (float)k / SEG))), 0, 2.4f * sc);
        }
    }
}
static void SwitchBusy(const char* id, bool target) {
    const float sc = g_sc, w = 52.0f * sc, h = 30.0f * sc;
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, ImVec2(w, h));
    ImGuiID iid = ImGui::GetItemID(); const float t = Anim(iid, target ? 1.0f : 0.0f, 16.0f);
    SwitchGfx(ImGui::GetWindowDrawList(), p, t, 0.0f, Anim(iid ^ 0x99u, 1.0f, 9.0f));
}
static bool Switch(const char* id, bool* v) {
    const float sc = g_sc, w = 52.0f * sc, h = 30.0f * sc, rr = 9.0f * sc;
    ImVec2 p = ImGui::GetCursorScreenPos();
    bool ch = false;
    if (ImGui::InvisibleButton(id, ImVec2(w, h))) { *v = !*v; ch = true; }
    bool hov = ImGui::IsItemHovered();
    if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    ImGuiID iid = ImGui::GetItemID();
    const float t = Anim(iid, *v ? 1.0f : 0.0f, 16.0f), hv = Anim(iid ^ 0x77u, hov ? 1.0f : 0.0f, 14.0f);
    SwitchGfx(ImGui::GetWindowDrawList(), p, t, hv, Anim(iid ^ 0x99u, 0.0f, 9.0f));
    FocusRing(ImGui::GetWindowDrawList(), p, ImVec2(p.x + w, p.y + h), rr);
    return ch;
}
// ---- card building blocks. Hierarchy: title 20 semibold > row label 18 regular > description 16 muted; icons always neutral, inside a tonal tile ----
// rounded tonal tile with a neutral icon centred in it
static void IconTile(ImDrawList* dl, int icon, ImVec2 p, float sz, int isize, bool strong) {
    dl->AddRectFilled(p, ImVec2(p.x + sz, p.y + sz), Cu(g_pal.high), sz * 0.30f);
    Ico(dl, icon, ImVec2(p.x + sz * 0.5f, p.y + sz * 0.5f), isize, Cu(strong ? g_pal.onSurf : g_pal.onVar));
}
// card header: 44dp tile, title and the state line (2dp apart), optional master switch on the right
static bool CardHeader(int icon, const char* title, const char* sub, const ImVec4& subc, const char* id, bool* sw, bool en = true, int busy = 0) {
    const float tile = S(44), gap = S(12), swW = S(52);
    ImVec2 p = ImGui::GetCursorScreenPos();
    float avail = ImGui::GetContentRegionAvail().x;
    float tx = tile + gap, tw = avail - tx - (sw ? swW + gap : 0.0f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 t1 = TSize(f_title, title), t2 = TSize(f_small, sub, tw);
    float block = t1.y + S(4) + t2.y, hh = std::max(tile, block);
    IconTile(dl, icon, ImVec2(p.x, p.y + (hh - tile) * 0.5f), tile, IS_HEAD, true);
    float ty = p.y + (hh - block) * 0.5f;
    DText(dl, f_title, ImVec2(p.x + tx, ty), Cu(g_pal.onSurf), title);
    DText(dl, f_small, ImVec2(p.x + tx, ty + t1.y + S(4)), Cu(subc), sub, tw);
    bool ch = false;
    if (sw) {
        ImGui::SetCursorScreenPos(ImVec2(p.x + avail - swW, p.y + (hh - S(30)) * 0.5f));
        ImGui::BeginDisabled(!en);
        if (busy) SwitchBusy(id, busy == 1); else ch = Switch(id, sw);
        ImGui::EndDisabled();
    }
    ImGui::SetCursorScreenPos(p);
    ImGui::Dummy(ImVec2(avail, hh));
    return ch;
}
// option row: 36dp tile, label, one muted description line, switch on the right
static bool ToggleRow(int icon, const char* label, const char* desc, const char* id, bool* sw) {
    const float tile = S(36), gap = S(12), swW = S(52);
    ImVec2 p = ImGui::GetCursorScreenPos();
    float avail = ImGui::GetContentRegionAvail().x;
    float tx = tile + gap, tw = avail - tx - swW - gap;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 t1 = TSize(f_body, label), t2 = TSize(f_small, desc, tw);
    float block = t1.y + S(2) + t2.y, hh = std::max(tile, block);
    IconTile(dl, icon, ImVec2(p.x, p.y + (hh - tile) * 0.5f), tile, IS_ROW, false);
    float ty = p.y + (hh - block) * 0.5f;
    DText(dl, f_body, ImVec2(p.x + tx, ty), Cu(g_pal.onSurf), label);
    DText(dl, f_small, ImVec2(p.x + tx, ty + t1.y + S(2)), Cu(g_pal.onVar), desc, tw);
    ImGui::SetCursorScreenPos(ImVec2(p.x + avail - swW, p.y + (hh - S(30)) * 0.5f));
    bool ch = Switch(id, sw);
    ImGui::SetCursorScreenPos(p);
    ImGui::Dummy(ImVec2(avail, hh));
    return ch;
}
// meter row: 36dp tile; label and value on one line, a 6dp progress bar under them (frac < 0 = no value yet)
static void MetricRow(int icon, const char* label, const char* value, float frac, const ImVec4& fill, int segs = -1) {   // segs >= 0: four-step signal bars instead of a smooth bar
    const float tile = S(36), gap = S(12), bh = S(6);
    ImVec2 p = ImGui::GetCursorScreenPos();
    float avail = ImGui::GetContentRegionAvail().x;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float x0 = p.x + tile + gap, x1 = p.x + avail;
    ImVec2 ls = TSize(f_body, label), vs = TSize(f_med, value);
    float lh = std::max(ls.y, vs.y), block = lh + S(6) + bh, hh = std::max(tile, block);
    IconTile(dl, icon, ImVec2(p.x, p.y + (hh - tile) * 0.5f), tile, IS_ROW, false);
    float ty = p.y + (hh - block) * 0.5f;
    DText(dl, f_body, ImVec2(x0, ty + (lh - ls.y) * 0.5f), Cu(g_pal.onSurf), label);
    DText(dl, f_med, ImVec2(x1 - vs.x, ty + (lh - vs.y) * 0.5f), Cu(frac < 0 ? g_pal.onVar : g_pal.onSurf), value);
    float by = floorf(ty + lh + S(6));
    ImU32 trk = Cu(Mix(g_pal.high, g_pal.onVar, 0.22f));
    if (segs >= 0) {   // four rectangles, filled left to right: 4 = strong link, 1 = weak
        float sg = S(4), sw = (x1 - x0 - 3 * sg) / 4.0f;
        for (int i = 0; i < 4; i++) {
            float sx = x0 + i * (sw + sg);
            dl->AddRectFilled(ImVec2(sx, by), ImVec2(sx + sw, by + bh), i < segs ? Cu(fill) : trk, bh * 0.5f);
        }
    } else {
    dl->AddRectFilled(ImVec2(x0, by), ImVec2(x1, by + bh), trk, bh * 0.5f);
    if (frac > 0.0f) {
        float fw = std::max(bh, (x1 - x0) * std::min(1.0f, frac));
        dl->AddRectFilled(ImVec2(x0, by), ImVec2(x0 + fw, by + bh), Cu(fill), bh * 0.5f);
    }
    }
    ImGui::Dummy(ImVec2(avail, hh));
}
// small label above a field
static void FieldLabel(const char* t) { TextC(f_med, g_pal.onVar, t); Gap(6); }

// cuts a label with "..." so it is at most maxw wide (UTF-8 safe, ASCII dots because not every font has the ellipsis glyph)
static std::string FitText(ImFont* f, const char* label, float maxw) {
    std::string shown = label;
    if (TSize(f, shown.c_str()).x <= maxw) return shown;
    while (!shown.empty()) {
        size_t n = shown.size() - 1;
        while (n > 0 && ((unsigned char)shown[n] & 0xC0) == 0x80) n--;
        shown.resize(n);
        while (!shown.empty() && shown.back() == ' ') shown.pop_back();
        if (TSize(f, (shown + "...").c_str()).x <= maxw) break;
    }
    return shown + "...";
}
// ---- modern dropdown: rounded field with a chevron, floating rounded menu that fades and slides in, roomy items, check on the chosen one ----
static bool ModernCombo(const char* id, const char* preview, int nItems) {
    const float sc = g_sc, h = 44.0f * sc, r = 12.0f * sc;
    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    bool open = ImGui::IsPopupOpen(id);
    ImGuiStorage* stg = ImGui::GetStateStorage(); ImGuiID sk = ImGui::GetID(id) ^ 0x5bd1e995u;
    bool wasOpen = stg->GetBool(sk, false); stg->SetBool(sk, open);   // a click on the field while the menu is open closes it
    ImGui::InvisibleButton(id, ImVec2(w, h));
    bool hov = ImGui::IsItemHovered();
    if (ImGui::IsItemClicked() && !wasOpen) { ImGui::OpenPopup(id); open = true; }
    if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    float hv = Anim(sk ^ 0x11u, (hov || open) ? 1.0f : 0.0f, 14.0f), ov = Anim(sk ^ 0x22u, open ? 1.0f : 0.0f, 16.0f);
    ImVec2 a = p, b(p.x + w, p.y + h);
    dl->AddRectFilled(a, b, Cu(Mix(g_pal.card, g_pal.onSurf, 0.04f + 0.04f * hv)), r);
    dl->AddRect(a, b, Cu(Mix(Mix(g_pal.outV, g_pal.outl, hv), g_pal.pri, ov)), r, 0, 1.5f * sc);
    FocusRing(dl, a, b, r);
    std::string pv = FitText(f_body, preview, w - 14.0f * sc - 46.0f * sc);   // stop well before the chevron
    ImVec2 ts = TSize(f_body, pv.c_str());
    dl->PushClipRect(ImVec2(a.x, a.y), ImVec2(b.x - 40.0f * sc, b.y), true);
    DText(dl, f_body, ImVec2(a.x + 14.0f * sc, a.y + (h - ts.y) * 0.5f), Cu(g_pal.onSurf), pv.c_str());
    dl->PopClipRect();
    float cx = b.x - 22.0f * sc, cy = a.y + h * 0.5f, q = 4.5f * sc, d = 1.0f - 2.0f * ov;   // chevron turns over as the menu opens
    ImVec2 ch[3] = { ImVec2(cx - q, cy - q * 0.5f * d), ImVec2(cx, cy + q * 0.5f * d), ImVec2(cx + q, cy - q * 0.5f * d) };
    dl->AddPolyline(ch, 3, Cu(Mix(g_pal.onVar, g_pal.pri, ov)), 0, 2.0f * sc);
    if (!open) { stg->SetFloat(sk ^ 0x33u, 0.0f); return false; }
    float ot = stg->GetFloat(sk ^ 0x33u, 0.0f); ot += (1.0f - ot) * std::min(1.0f, std::min(ImGui::GetIO().DeltaTime, 1.0f / 30.0f) * 16.0f); stg->SetFloat(sk ^ 0x33u, ot);
    float e = 1.0f - (1.0f - ot) * (1.0f - ot), slide = 0.0f;   // fade in only: a moving popup looked jittery
    float est = (float)nItems * 40.0f * sc + 12.0f * sc, mx = 320.0f * sc; if (est > mx) est = mx;
    float below = ImGui::GetIO().DisplaySize.y - (b.y + 6.0f * sc) - 8.0f * sc;
    if (below >= est) ImGui::SetNextWindowPos(ImVec2(floorf(a.x), floorf(b.y + 6.0f * sc - slide)), ImGuiCond_Always);
    else ImGui::SetNextWindowPos(ImVec2(floorf(a.x), floorf(a.y - 6.0f * sc + slide)), ImGuiCond_Always, ImVec2(0.0f, 1.0f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(w, 0), ImVec2(w, mx));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, e);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 14.0f * sc);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6.0f * sc, 6.0f * sc));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 2.0f * sc));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_Border, g_pal.outV);
    if (ImGui::BeginPopup(id)) return true;
    ImGui::PopStyleColor(); ImGui::PopStyleVar(5);
    return false;
}
static void ComboEnd() { ImGui::EndPopup(); ImGui::PopStyleColor(); ImGui::PopStyleVar(5); }
static bool ComboItem(int idx, const char* label, bool sel) {
    const float sc = g_sc, h = 38.0f * sc, r = 9.0f * sc;
    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x;
    ImGui::PushID(idx);
    bool pr = ImGui::InvisibleButton("##it", ImVec2(w, h));
    bool hov = ImGui::IsItemHovered();
    ImGuiID iid = ImGui::GetItemID();
    ImGui::PopID();
    if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    float hv = Anim(iid ^ 0x44u, hov ? 1.0f : 0.0f, 18.0f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 a = p, b(p.x + w, p.y + h);
    if (sel) dl->AddRectFilled(a, b, Cu(Mix(g_pal.pop, g_pal.pri, 0.14f + 0.05f * hv)), r);
    else if (hv > 0.01f) dl->AddRectFilled(a, b, Cu(Mix(g_pal.pop, g_pal.onSurf, 0.09f * hv)), r);
    // long names are cut with "..." so they stop before the check mark, with a clear gap (check starts about 27 dp from the right edge)
    std::string shown = FitText(f_body, label, w - 12.0f * sc - 40.0f * sc);
    ImVec2 ts = TSize(f_body, shown.c_str());
    DText(dl, f_body, ImVec2(a.x + 12.0f * sc, a.y + (h - ts.y) * 0.5f), Cu(g_pal.onSurf), shown.c_str());
    if (sel) {
        float cx = b.x - 22.0f * sc, cy = a.y + h * 0.5f;
        ImVec2 ck[3] = { ImVec2(cx - 5.0f * sc, cy), ImVec2(cx - 1.5f * sc, cy + 3.5f * sc), ImVec2(cx + 5.5f * sc, cy - 4.0f * sc) };
        dl->AddPolyline(ck, 3, Cu(g_pal.pri), 0, 2.2f * sc);
        ImGui::SetItemDefaultFocus();
    }
    if (pr) ImGui::CloseCurrentPopup();
    return pr;
}


// M3-style discrete slider: the supported values sit at EQUAL distances (index based, not proportional), so dots and labels are evenly spaced.
// Full-width track with a filled part, a dot + label per step, a round thumb with hover/press halo. Click or drag on the track;
// Left/Right (or Up/Down) move one step while focused. released = true on the frame a change is finished (drag end or key step).
static bool BitrateSlider(const char* id, int* v, const int* st, int n, const char* unit, bool* released) {
    const float sc = g_sc, th = 36.0f * sc, trk = 6.0f * sc, kr = 10.0f * sc;
    char tx[48]; snprintf(tx, sizeof tx, "%d %s", *v, unit);
    TextC(f_med, g_pal.onSurf, tx); Gap(6);
    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x;
    ImGui::InvisibleButton(id, ImVec2(w, th));
    bool act = ImGui::IsItemActive(), hov = ImGui::IsItemHovered(), foc = ImGui::IsItemFocused();
    if (hov || act) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    float x0 = p.x + kr, x1 = p.x + w - kr, cy = p.y + th * 0.5f;   // thumb centre travels x0..x1 so the thumb never leaves the track
    const int last = n - 1;
    int cur = 0; for (int i = 0; i < n; i++) if (abs(st[i] - *v) < abs(st[cur] - *v)) cur = i;
    bool ch = false, kb = false;
    if (act && x1 > x0) {
        float t = (ImGui::GetIO().MousePos.x - x0) / (x1 - x0); t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
        int ni = (int)(t * (float)last + 0.5f);
        if (ni != cur) { cur = ni; *v = st[ni]; ch = true; }
    }
    if (foc && !act) {
        int d = (ImGui::IsKeyPressed(ImGuiKey_RightArrow) || ImGui::IsKeyPressed(ImGuiKey_UpArrow) ? 1 : 0) - (ImGui::IsKeyPressed(ImGuiKey_LeftArrow) || ImGui::IsKeyPressed(ImGuiKey_DownArrow) ? 1 : 0);
        int ni = std::max(0, std::min(last, cur + d));
        if (d != 0 && ni != cur) { cur = ni; *v = st[ni]; ch = true; kb = true; }
    }
    int& edited = *ImGui::GetStateStorage()->GetIntRef(ImGui::GetItemID(), 0);
    if (ch && !kb) edited = 1;
    *released = kb;
    if (ImGui::IsItemDeactivated()) { if (edited) *released = true; edited = 0; }

    const float dv = Anim(ImGui::GetItemID() ^ 0x53u, (float)cur, 24.0f);   // displayed position glides to the chosen step
    float t = dv / (float)last, kx = x0 + (x1 - x0) * t;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    {   // recessed track (same language as the switch): inner shadow, grey outline (>= 3:1), orange fill
        const bool lt = IsLight(); const ImVec4 blk(0, 0, 0, 1); const float t0 = cy - trk * 0.5f, t1 = cy + trk * 0.5f;
        FillRR(dl, p.x, t0, p.x + w, t1, trk * 0.5f, [&](float) { return Mix(g_pal.card, g_pal.outl, 0.55f); });
        if (kx > p.x + trk) FillRR(dl, p.x, t0, kx, t1, trk * 0.5f, [&](float) { return g_pal.pri; });
        FillRR(dl, p.x, t0, p.x + w, t1, trk * 0.5f, [&](float y) { ImVec4 c = blk; c.w = (lt ? 0.26f : 0.55f) * (1.0f - (y - t0) / trk); return c; });
        dl->AddRect(ImVec2(p.x + 0.5f * sc, t0 + 0.5f * sc), ImVec2(p.x + w - 0.5f * sc, t1 - 0.5f * sc), Cu(g_pal.outl), trk * 0.5f, 0, sc);
    }

    // one dot and one label per step, evenly spaced
    const float lh = TSize(f_small, "0").y;
    for (int i = 0; i < n; i++) {
        float mx = x0 + (x1 - x0) * (float)i / (float)last;
        ImVec4 dc = i <= cur ? Mix(g_pal.pri, g_pal.onPri, 0.6f) : g_pal.onVar; if (i > cur) dc.w = 0.6f;
        dl->AddCircleFilled(ImVec2(mx, cy), 1.5f * sc, Cu(dc), 8);
        char lb[8]; snprintf(lb, sizeof lb, "%d", st[i]);
        ImVec2 ts = TSize(f_small, lb);
        float lx = std::max(p.x, std::min(p.x + w - ts.x, mx - ts.x * 0.5f));
        ImVec4 lc = g_pal.onVar; if (i == cur) lc = g_pal.onSurf;   // the chosen value's label is emphasised
        DText(dl, f_small, ImVec2(lx, p.y + th + 2.0f * sc), Cu(lc), lb);
    }

    ImGuiID iid = ImGui::GetItemID();
    float hv = Anim(iid ^ 0x51u, (hov || act) ? 1.0f : 0.0f, 16.0f), ac = Anim(iid ^ 0x52u, act ? 1.0f : 0.0f, 20.0f);
    { const float kw = 22.0f * sc, kh = 26.0f * sc, kx0 = floorf(kx - kw * 0.5f + 0.5f), ky0 = floorf(cy - kh * 0.5f + 0.5f);
      KeyGfx(dl, kx0, ky0, kw, kh, 7.0f * sc, std::max(hv, 0.6f * ac)); KeyRidges(dl, kx0, ky0, kw, kh, 1.0f); }
    FocusRing(dl, p, ImVec2(p.x + w, p.y + th), S(10));
    ImGui::Dummy(ImVec2(0, lh + 4.0f * sc));   // room for the mark labels
    return ch;
}

// M3 segmented button (32dp); returns the (possibly new) selected index
static int Segmented(const char* id, const char* const* lab, int n, int sel) {
    const float sc = g_sc, h = 42.0f * sc, pad = 4.0f * sc;
    float w = ImGui::GetContentRegionAvail().x, sw = (w - pad * 2.0f) / (float)n;
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    int res = sel;
    ImGuiID key = ImGui::GetID(id);
    float& ai = *ImGui::GetStateStorage()->GetFloatRef(key ^ 0xA11u, (float)sel);
    ai += ((float)sel - ai) * std::min(1.0f, std::min(ImGui::GetIO().DeltaTime, 1.0f / 30.0f) * 14.0f);
    if (fabsf((float)sel - ai) < 0.002f) ai = (float)sel;   // indicator slides between segments
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), Cu(Mix(g_pal.card, g_pal.onSurf, 0.06f)), S(10));
    dl->AddRect(p, ImVec2(p.x + w, p.y + h), Cu(g_pal.outV), S(10), 0, 1.0f * sc);
    const float ih = h - pad * 2.0f;
    ImGui::PushID(id);
    for (int i = 0; i < n; i++) {
        ImVec2 a(p.x + pad + sw * (float)i, p.y + pad), b(a.x + sw, a.y + ih);
        ImGui::SetCursorScreenPos(a);
        ImGui::PushID(i);
        bool pr = ImGui::InvisibleButton("##seg", ImVec2(sw, ih));
        bool hov = ImGui::IsItemHovered();
        float hv = Anim(ImGui::GetItemID() ^ 0x66u, (hov && i != sel) ? 1.0f : 0.0f, 16.0f);
        FocusRing(dl, a, b, S(7));
        ImGui::PopID();
        if (pr) res = i;
        if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (hv > 0.01f) dl->AddRectFilled(a, b, Cu(Mix(g_pal.card, g_pal.onSurf, 0.07f * hv + 0.06f)), S(7));
    }
    ImGui::PopID();
    float ix = p.x + pad + sw * ai;
    dl->AddRectFilled(ImVec2(ix, p.y + pad), ImVec2(ix + sw, p.y + pad + ih), Cu(g_pal.pri), S(7));   // rounded-rectangle pill indicator
    for (int i = 0; i < n; i++) {
        float ov = std::max(0.0f, 1.0f - fabsf(ai - (float)i));
        ImVec2 ts = TSize(f_label, lab[i]);
        float cx = p.x + pad + sw * ((float)i + 0.5f), cy = p.y + h * 0.5f;
        DText(dl, f_label, ImVec2(cx - ts.x * 0.5f, cy - ts.y * 0.5f), Cu(Mix(g_pal.onVar, g_pal.onPri, ov)), lab[i]);
    }
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y));
    ImGui::Dummy(ImVec2(w, h));
    return res;
}
// status chip (28dp pill with a dot and a label), drawn at a screen position, right edge at xr; returns nothing
static void ChipAt(ImDrawList* dl, float xr, float cy, const char* t, const ImVec4& bg, const ImVec4& fg, const ImVec4& dot) {
    const float sc = g_sc, h = 32.0f * sc, px = 12.0f * sc, r = 5.0f * sc;
    ImVec2 ts = TSize(f_label, t);
    float w = px + r * 2.0f + 8.0f * sc + ts.x + px;
    float x = xr - w, y = cy - h * 0.5f;
    dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + h), Cu(bg), h * 0.5f);
    dl->AddRect(ImVec2(x, y), ImVec2(x + w, y + h), Cu(g_pal.outV), h * 0.5f, 0, 1.5f * sc);
    { ImVec4 hc = dot; hc.w = 0.22f; dl->AddCircleFilled(ImVec2(x + px + r, cy), r * 1.9f, Cu(hc), 24); }
    dl->AddCircleFilled(ImVec2(x + px + r, cy), r, Cu(dot), 16);
    DText(dl, f_label, ImVec2(x + px + r * 2.0f + 8.0f * sc, y + (h - ts.y) * 0.5f), Cu(fg), t);
}
static float ChipWidth(const char* t) { return 42.0f * g_sc + TSize(f_label, t).x; }
// word-wrapped text, every line centred on cx; returns the height used (dl == nullptr: measure only)
static float CenterWrap(ImDrawList* dl, ImFont* f, float cx, float y, ImU32 col, const std::string& t, float maxw) {
    std::vector<std::string> lines; std::string cur, word;
    auto flush = [&]() { if (!word.empty()) { std::string trial = cur.empty() ? word : cur + " " + word;
        if (!cur.empty() && TSize(f, trial.c_str()).x > maxw) { lines.push_back(cur); cur = word; } else cur = trial; word.clear(); } };
    for (char ch : t) { if (ch == ' ') flush(); else word += ch; }
    flush(); if (!cur.empty()) lines.push_back(cur);
    float lh = TSize(f, "Ag").y, yy = y;
    for (auto& ln : lines) { if (dl) DText(dl, f, ImVec2(cx - TSize(f, ln.c_str()).x * 0.5f, yy), col, ln.c_str()); yy += lh; }
    return yy - y;
}
// rounds the corners of a rectangle that was drawn with square corners: a thick stroke in the background colour just outside it
static void RoundOut(ImDrawList* dl, ImVec2 a, ImVec2 b, float r, float t, ImU32 col) {
    float h = t * 0.5f + 0.5f;
    dl->AddRect(ImVec2(a.x - h, a.y - h), ImVec2(b.x + h, b.y + h), col, r + h, ImDrawFlags_RoundCornersAll, t);
}
static void Overlay(ImDrawList* dl, ImVec2 pos, const char* t) {
    ImVec2 ts = TSize(f_small, t);
    float px = 10.0f * g_sc, h = ts.y + 10.0f * g_sc;
    dl->AddRectFilled(pos, ImVec2(pos.x + ts.x + px * 2.0f, pos.y + h), IM_COL32(0, 0, 0, 185), h * 0.5f);
    DText(dl, f_small, ImVec2(pos.x + px, pos.y + 5.0f * g_sc), IM_COL32(255, 255, 255, 255), t);
}
// Lucide icons: the 96px masks are area-averaged to the exact pixel size of each use (20dp and 56dp, times the UI scale),
// so strokes stay crisp at every DPI / text size. The colour is applied when drawing.
static SDL_Texture* g_ic[3][IC_N];   // [IS_ROW] = 20dp, [IS_STAGE] = 56dp, [IS_HEAD] = 24dp
static int g_icpx[3];
static void icons_build(SDL_Renderer* ren, float sc) {
    const float dp[3] = { 20.0f, 56.0f, 24.0f };
    static unsigned char px[IC_SZ * IC_SZ * 4];
    for (int v = 0; v < 3; v++) {
        int n = (int)(dp[v] * sc + 0.5f); if (n < 8) n = 8;
        g_icpx[v] = n;
        int tn = n < IC_SZ ? n : IC_SZ;   // larger than the mask: keep the mask size and let the GPU scale it up
        for (int i = 0; i < IC_N; i++) {
            if (g_ic[v][i]) { SDL_DestroyTexture(g_ic[v][i]); g_ic[v][i] = nullptr; }
            for (int y = 0; y < tn; y++) for (int x = 0; x < tn; x++) {
                float x0 = (float)x * IC_SZ / tn, x1 = (float)(x + 1) * IC_SZ / tn, y0 = (float)y * IC_SZ / tn, y1 = (float)(y + 1) * IC_SZ / tn;
                float acc = 0, ws = 0;
                for (int sy = (int)y0; sy < IC_SZ && (float)sy < y1; sy++) {
                    float wy = std::min((float)(sy + 1), y1) - std::max((float)sy, y0);
                    for (int sx = (int)x0; sx < IC_SZ && (float)sx < x1; sx++) {
                        float wx = std::min((float)(sx + 1), x1) - std::max((float)sx, x0);
                        acc += (float)g_ic_a[i][sy * IC_SZ + sx] * wx * wy; ws += wx * wy;
                    }
                }
                unsigned char* q = px + ((size_t)y * tn + x) * 4;
                q[0] = q[1] = q[2] = 255; q[3] = (unsigned char)(ws > 0 ? acc / ws + 0.5f : 0);
            }
            g_ic[v][i] = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, tn, tn);
            if (g_ic[v][i]) { SDL_UpdateTexture(g_ic[v][i], nullptr, px, tn * 4); SDL_SetTextureBlendMode(g_ic[v][i], SDL_BLENDMODE_BLEND); }
        }
    }
}
// draws icon i centred on c (size = IS_ROW / IS_STAGE / IS_HEAD), pixel-aligned
static void Ico(ImDrawList* dl, int i, ImVec2 c, int size, ImU32 col) {
    SDL_Texture* t = (i >= 0 && i < IC_N) ? g_ic[size][i] : nullptr;
    if (!t) return;
    float n = (float)g_icpx[size], x = floorf(c.x - n * 0.5f + 0.5f), y = floorf(c.y - n * 0.5f + 0.5f);
    dl->AddImage((ImTextureID)t, ImVec2(x, y), ImVec2(x + n, y + n), ImVec2(0, 0), ImVec2(1, 1), col);
}

// same as Ico but turned by `ang` radians (the refresh icon spins while the update check runs)
static void IcoRot(ImDrawList* dl, int i, ImVec2 c, int size, ImU32 col, float ang) {
    SDL_Texture* t = (i >= 0 && i < IC_N) ? g_ic[size][i] : nullptr;
    if (!t) return;
    float h = (float)g_icpx[size] * 0.5f, cs = cosf(ang), sn = sinf(ang);
    auto P = [&](float x, float y) { return ImVec2(c.x + x * cs - y * sn, c.y + x * sn + y * cs); };
    dl->AddImageQuad((ImTextureID)t, P(-h, -h), P(h, -h), P(h, h), P(-h, h), ImVec2(0, 0), ImVec2(1, 0), ImVec2(1, 1), ImVec2(0, 1), col);
}

// ---------- update dialog, button helpers and the message pill ----------
// 40dp pill button: filled = primary action, otherwise tonal. Returns true when pressed.
// subtly raised button face (pill or circle): the gradient only moves away from the text colour, so text contrast never drops; pressed = inverted; lit rim
static void RaisedGfx(ImDrawList* dl, ImVec2 p, ImVec2 q, float r, const ImVec4& b0, const ImVec4& fg, bool act) {
    const bool lt = IsLight(); const ImVec4 blk(0, 0, 0, 1), wht(1, 1, 1, 1); const float h = q.y - p.y;
    bool darkText = (fg.x * 0.299f + fg.y * 0.587f + fg.z * 0.114f) < 0.5f;
    ImVec4 hi = darkText ? Mix(b0, wht, 0.10f) : b0, lo = darkText ? b0 : Mix(b0, blk, 0.14f);
    if (act) std::swap(hi, lo);
    FillRR(dl, p.x, p.y, q.x, q.y, r, [&](float y) { return Lerp4(hi, lo, (y - p.y) / h); });
    RingRR(dl, p.x, p.y, q.x, q.y, r, std::max(1.0f * g_sc, 1.2f), [&](float y) {
        float u = (y - p.y) / h; if (act) u = 1.0f - u;
        return Lerp4(ImVec4(1, 1, 1, lt ? 0.30f : 0.20f), ImVec4(0, 0, 0, lt ? 0.14f : 0.25f), u); });
}
static bool PillButton(const char* id, const char* label, bool filled) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float h = S(40);
    ImVec2 ts = TSize(f_label, label);
    float w = std::max(S(88), ts.x + S(48));
    ImVec2 p = ImGui::GetCursorScreenPos(), q(p.x + w, p.y + h);
    bool pr = ImGui::InvisibleButton(id, ImVec2(w, h));
    bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    ImVec4 bg = filled ? g_pal.pri : g_pal.secC, fg = filled ? g_pal.onPri : g_pal.onSecC;
    RaisedGfx(dl, p, q, h * 0.5f, Mix(bg, fg, (act ? 0.16f : 0.10f) * Anim(ImGui::GetItemID() ^ 0x89u, hov ? 1.0f : 0.0f, 16.0f)), fg, act);
    DText(dl, f_label, ImVec2(p.x + (w - ts.x) * 0.5f, p.y + (h - ts.y) * 0.5f), Cu(fg), label);
    FocusRing(dl, p, q, h * 0.5f);
    return pr;
}
static float PillWidth(const char* label) { return std::max(S(88), TSize(f_label, label).x + S(48)); }
// 6dp progress bar across the available width; frac < 0 = indeterminate (a segment slides across)
static void UpBar(float frac) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x, h = S(6);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), Cu(Mix(g_pal.high, g_pal.onVar, 0.30f)), h * 0.5f);
    if (frac >= 0.0f) {
        dl->AddRectFilled(p, ImVec2(p.x + std::max(h, w * std::min(1.0f, frac)), p.y + h), Cu(g_pal.pri), h * 0.5f);
    } else {
        float seg = w * 0.3f, x = (w + seg) * fmodf((float)ImGui::GetTime() * 0.8f, 1.0f) - seg;
        float a = std::max(0.0f, x), b = std::min(w, x + seg);
        if (b > a) dl->AddRectFilled(ImVec2(p.x + a, p.y), ImVec2(p.x + b, p.y + h), Cu(g_pal.pri), h * 0.5f);
    }
    ImGui::Dummy(ImVec2(w, h));
}
// modal dialog for the update: release notes + Later / Update; the same dialog shows the download and any failure
static void up_dialog(float ww, float wh) {
    int st = g_up.st.load();
    if (g_up.open_req.exchange(false) && st == UP_AVAIL) ImGui::OpenPopup("##upd");
    ImGui::SetNextWindowPos(ImVec2(ww * 0.5f, wh * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    float dw = std::min(S(460), ww - S(32));
    ImGui::SetNextWindowSizeConstraints(ImVec2(dw, 0), ImVec2(dw, std::max(S(200), wh - S(32))));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(24));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(24), S(24)));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_Border, g_pal.outV);
    bool open = ImGui::BeginPopupModal("##upd", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
    if (!open) return;
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    UpInfo info; std::string err;
    { std::lock_guard<std::mutex> l(g_up.mu); info = g_up.info; err = g_up.err; }
    st = g_up.st.load();
    const bool esc = ImGui::IsKeyPressed(ImGuiKey_Escape, false);

    std::string nm = info.name;
    if (nm.compare(0, 19, "UsbCam for Windows ") == 0) nm = nm.substr(19);
    if (nm.empty()) { char b[32]; snprintf(b, sizeof b, "Build %lld", info.build); nm = b; }
    if (info.size > 0) nm += SEP + up_size_text(info.size);
    const char* title = st == UP_DOWNLOADING ? "Downloading update" : st == UP_APPLYING ? "Installing update" : st == UP_FAILED ? "Update failed" : "Update available";
    CardHeader(st == UP_APPLYING ? IC_REFRESH : (st == UP_FAILED ? IC_ALERT : IC_DOWNLOAD), title, nm.c_str(), g_pal.onVar, nullptr, nullptr);
    Rule();

    auto buttons = [&](const char* a, const char* b, bool* pa, bool* pb) {   // right-aligned: [a] [b]; b is the primary action
        float wa = a ? PillWidth(a) : 0.0f, wb = b ? PillWidth(b) : 0.0f, gap = (a && b) ? S(8) : 0.0f;
        float x0 = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - (wa + gap + wb);
        ImGui::SetCursorPosX(x0);
        if (a) *pa = PillButton("##a", a, false);
        if (a && b) ImGui::SameLine(0, gap);
        if (b) *pb = PillButton("##b", b, true);
    };
    bool ba = false, bb = false;
    if (st == UP_AVAIL) {
        std::string notes = up_plain_notes(info.notes);
        if (notes.empty()) notes = "No release notes were provided.";
        float avail = ImGui::GetContentRegionAvail().x;
        float nh = std::min(TSize(f_body, notes.c_str(), avail).y + S(4), S(220));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::BeginChild("##notes", ImVec2(0, nh), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
        TextC(f_body, g_pal.onSurf, notes.c_str(), true);
        ImGui::EndChild();
        ImGui::PopStyleColor();
        Gap(GUT);
        TextC(f_small, g_pal.onVar, "Timbra closes and reopens by itself. The virtual camera is off for a few seconds.", true);
        Gap(20);
        buttons("Later", "Update", &ba, &bb);
        if (ba || esc) { g_up.dismissed = info.build; ImGui::CloseCurrentPopup(); }
        if (bb) up_download_async();
    } else if (st == UP_DOWNLOADING) {
        int pc = g_up.pct.load();
        char pb[24]; if (pc >= 0) snprintf(pb, sizeof pb, "%d %%", pc); else pb[0] = 0;
        float avail = ImGui::GetContentRegionAvail().x;
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImVec2 l1 = TSize(f_body, pc >= 0 ? "Downloading" : "Getting the update ready..."), v1 = TSize(f_med, pb);
        DText(ImGui::GetWindowDrawList(), f_body, ImVec2(p.x, p.y), Cu(g_pal.onSurf), pc >= 0 ? "Downloading" : "Getting the update ready...");
        if (pc >= 0) DText(ImGui::GetWindowDrawList(), f_med, ImVec2(p.x + avail - v1.x, p.y + (l1.y - v1.y) * 0.5f), Cu(g_pal.onSurf), pb);
        ImGui::Dummy(ImVec2(avail, l1.y));
        Gap(8);
        UpBar(pc >= 0 ? pc / 100.0f : -1.0f);
        Gap(20);
        buttons(nullptr, "Cancel", &ba, &bb);
        if (bb || esc) g_up.cancel = true;
    } else if (st == UP_APPLYING) {
        TextC(f_body, g_pal.onSurf, "Timbra is restarting to finish the update.", true);
        Gap(GUT);
        UpBar(-1.0f);
    } else if (st == UP_FAILED) {
        std::string m = "Couldn't download the update: " + err + ".";
        TextC(f_body, g_pal.err, m.c_str(), true);
        Gap(20);
        buttons("Close", "Try again", &ba, &bb);
        if (ba || esc) { g_up.st = UP_AVAIL; g_up.dismissed = info.build; ImGui::CloseCurrentPopup(); }
        if (bb) up_download_async();
    } else {
        ImGui::CloseCurrentPopup();   // nothing to show (state changed)
    }
    ImGui::PopStyleVar();
    ImGui::EndPopup();
}
// Toast pill at the bottom of the stage. Slides up (ease-out quint) when a message arrives, text change = old text blurs out and the new one
// blur-reveals letter by letter left to right (fake blur: soft ring of faint copies that tightens into the sharp glyph), then slides back down.
struct SnackSt { std::string cur, old; double t_in = 0, t_txt = 0, t_out = -1, auto_hide = 0; bool open = false; };
static float sn_clamp(double v) { return (float)std::min(1.0, std::max(0.0, v)); }
static float sn_ioc(float t) { return t < 0.5f ? 4 * t * t * t : 1 - powf(-2 * t + 2, 3) / 2; }
static size_t sn_u8(const std::string& s, size_t i) { size_t n = 1; while (i + n < s.size() && ((unsigned char)s[i + n] & 0xC0) == 0x80) n++; return n; }
static void sn_text(ImDrawList* dl, const std::string& str, float cx, float y, ImVec4 col, double now, double t0, double stg, double dur, bool out) {
    float x0 = cx - TSize(f_med, str.c_str()).x * 0.5f; int idx = 0;
    for (size_t i = 0; i < str.size(); idx++) {
        size_t n = sn_u8(str, i);
        float p = sn_clamp((now - t0 - idx * stg) / dur);
        float vis = out ? 1.0f - p : p, e = out ? p : 1.0f - powf(1.0f - p, 3.0f);
        float r = out ? e * S(3) : (1.0f - e) * S(6);
        if (vis > 0.001f && str[i] != ' ') {
            ImVec2 pos(x0 + TSize(f_med, str.substr(0, i).c_str()).x, y);
            ImVec4 c = col; 
            if (r > 0.6f) {
                c.w = col.w * vis * 0.22f;
                const float dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
                for (int k = 0; k < 4; k++) DText(dl, f_med, ImVec2(pos.x + dx[k] * r, pos.y + dy[k] * r), Cu(c), str.substr(i, n).c_str());
                c.w = col.w * vis * 0.45f * (out ? 1.0f : e);
            } else c.w = col.w * vis;
            DText(dl, f_med, pos, Cu(c), str.substr(i, n).c_str());
        }
        i += n;
    }
}
static void up_snack(SnackSt& s, const std::string* msg, float cx, float yb, double now) {
    if (msg) {
        if (msg->empty()) { if (s.open && s.t_out < 0) s.t_out = now; }
        else {
            if (!s.open || s.t_out >= 0) { s.old.clear(); s.t_in = now; s.t_out = -1; s.open = true; s.cur = *msg; s.t_txt = now + 0.2; }
            else if (*msg != s.cur) { s.old = s.cur; s.cur = *msg; s.t_txt = now; }
            s.auto_hide = msg->rfind("Checking", 0) == 0 ? 0.0 : s.t_txt + (s.old.empty() ? 0.0 : 0.25) + 0.4 + msg->size() * 0.03 + 2.2;
        }
    }
    if (!s.open) return;
    if (s.auto_hide > 0 && now > s.auto_hide && s.t_out < 0) s.t_out = now;
    float to = s.t_out >= 0 ? sn_clamp((now - s.t_out) / 0.55) : 0.0f;
    if (s.t_out >= 0 && to >= 1.0f) { s.open = false; return; }
    float ti = sn_clamp((now - s.t_in) / 0.65), ein = 1.0f - powf(1.0f - ti, 5.0f), eout = s.t_out >= 0 ? sn_ioc(to) : 0.0f;
    float wn = TSize(f_med, s.cur.c_str()).x, wo = s.old.empty() ? wn : TSize(f_med, s.old.c_str()).x;
    float k = s.old.empty() ? 1.0f : sn_ioc(sn_clamp((now - s.t_txt) / 0.5)), tw = wo + (wn - wo) * k;
    float h = TSize(f_med, "Ag").y + S(24), w = tw + S(44), D = h + S(60);
    float y = yb - h - S(24) + (1.0f - ein) * D + eout * D;
    float a = std::min(1.0f, ti * 2.5f) * (1.0f - sn_clamp((to - 0.35f) * 1.6f));
    ImVec4 bgc = g_pal.onSurf, fgc = g_pal.surf; bgc.w = a; fgc.w = a;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    dl->AddRectFilled(ImVec2(cx - w * 0.5f, y), ImVec2(cx + w * 0.5f, y + h), Cu(bgc), h * 0.5f);
    float ty = y + S(12);
    if (!s.old.empty() && now < s.t_txt + 0.6) sn_text(dl, s.old, cx, ty, fgc, now, s.t_txt, 0.012, 0.22, true);
    sn_text(dl, s.cur, cx, ty, fgc, now, s.t_txt + (s.old.empty() ? 0.0 : 0.25), 0.03, 0.4, false);
}

template <class F> static auto imrender(F f, ImDrawData* d, SDL_Renderer* r, int) -> decltype(f(d, r), void()) { f(d, r); }
template <class F> static void imrender(F f, ImDrawData* d, SDL_Renderer*, long) { f(d); }

// 0 idle, 1 live, 2 waiting / working, 3 error
static int status_view(bool live, const std::string& s, std::string& title) {
    if (live) { title = "Live"; return 1; }
    if (s.rfind("waiting for phone", 0) == 0) { title = "Waiting for phone"; return 2; }
    if (s.rfind("cannot reach", 0) == 0) { title = "Can't reach the phone app"; return 3; }
    if (s.rfind("cannot open video", 0) == 0) { title = "Video connection failed"; return 3; }
    if (s.rfind("decoder open failed", 0) == 0) { title = "Decoder failed"; return 3; }
    if (s.rfind("phone refused", 0) == 0) { title = "Phone refused to start"; return 3; }
    if (s.rfind("phone camera is switched off", 0) == 0) { title = "Phone camera is off"; return 2; }
    if (s.rfind("camera in use by another app", 0) == 0) { title = "Camera in use (OBS?)"; return 2; }
    if (s.rfind("idle", 0) == 0) { title = "Idle"; return 0; }
    if (s.rfind("connection lost", 0) == 0) { title = "Reconnecting"; return 2; }
    if (s.rfind("starting", 0) == 0 || s.rfind("streaming", 0) == 0 || s.rfind("restarting", 0) == 0) { title = "Connecting..."; return 2; }
    title = s.empty() ? std::string("Starting...") : (s.size() > 30 ? s.substr(0, 30) + "..." : s);
    return 2;
}

// The feeder briefly sets "waiting for phone" on every retry cycle (also while the phone camera is switched off), which made the
// window flip between two messages. The window therefore keeps showing the last specific message and only accepts a new one when it
// has been stable for a while; "waiting for phone" must hold for 6 s before it replaces a message that was reached with the phone present.
struct StatusLatch {
    std::string cand, shown, sub; int64_t since = 0;
    void update(const std::string& raw, const std::string& rsub, int64_t now) {
        if (raw != cand) { cand = raw; since = now; }
        if (shown.empty() || raw == shown) { shown = raw; sub = rsub; return; }
        bool blip = raw.rfind("waiting for phone", 0) == 0 && shown.rfind("waiting for phone", 0) != 0 && shown.rfind("starting", 0) != 0;
        if (now - since >= (blip ? 6000000 : 1000000)) { shown = raw; sub = rsub; }
    }
};

// ---------- the window ----------
// (re)builds fonts and style for a given total scale (display DPI x text-size level)
static void build_ui(float sc) {
    g_sc = sc;
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->Clear();
    io.FontGlobalScale = 1.0f;
    f_body = f_small = f_label = f_title = f_head = f_med = nullptr;
    char wd[MAX_PATH]; UINT wn = GetWindowsDirectoryA(wd, MAX_PATH);
    std::string fdir = std::string(wn ? wd : "C:\\Windows") + "\\Fonts\\";
    char md[MAX_PATH]; DWORD mn = GetModuleFileNameA(nullptr, md, MAX_PATH);
    std::string edir = mn ? std::string(md, mn) : std::string();
    { size_t k = edir.find_last_of("\\/"); edir = k == std::string::npos ? std::string() : edir.substr(0, k + 1); }
    auto has = [](const std::string& p) { return GetFileAttributesA(p.c_str()) != INVALID_FILE_ATTRIBUTES; };
    std::string sreg = edir + "fonts\\Sora-Regular.ttf", ssemi = edir + "fonts\\Sora-SemiBold.ttf", inter = edir + "fonts\\Inter-Regular.ttf", imed = edir + "fonts\\Inter-Medium.ttf";
    std::string head, body; float hz = 0.95f, bz = 1.0f;   // Sora runs wide, so its sizes are trimmed a little
    if (has(ssemi)) head = ssemi; else if (has(sreg)) head = sreg;
    if (has(inter)) body = inter; else if (has(sreg)) { body = sreg; bz = 0.95f; }
    if (head.empty()) { head = fdir + "seguisb.ttf"; hz = 1.0f; if (!has(head)) head = fdir + "segoeui.ttf"; }   // fonts missing: Segoe UI
    if (body.empty()) { body = fdir + "segoeui.ttf"; bz = 1.0f; }
    if (has(head) && has(body)) {
        ImFontConfig fc; fc.OversampleH = 2; fc.OversampleV = 2;   // smooth, even strokes
        f_body = io.Fonts->AddFontFromFileTTF(body.c_str(), 18.0f * bz * sc, &fc);    // body (Inter)
        f_small = io.Fonts->AddFontFromFileTTF(body.c_str(), 16.0f * sc, &fc);        // supporting text (never smaller than 16)
        f_med = io.Fonts->AddFontFromFileTTF((has(imed) ? imed : body).c_str(), 16.5f * bz * sc, &fc);   // field labels, values, readouts (Inter Medium)
        f_label = io.Fonts->AddFontFromFileTTF(head.c_str(), 17.0f * hz * sc, &fc);   // buttons, chips, field labels (Sora)
        f_title = io.Fonts->AddFontFromFileTTF(head.c_str(), 22.0f * hz * sc, &fc);   // card titles (Sora)
        f_head = io.Fonts->AddFontFromFileTTF(head.c_str(), 26.0f * hz * sc, &fc);    // app name / empty-state headline (Sora)
    } else io.FontGlobalScale = sc * 1.2f;
    ImGuiStyle& st = ImGui::GetStyle();
    st = ImGuiStyle();
    st.WindowRounding = 0; st.ChildRounding = 12 * sc; st.FrameRounding = 8 * sc; st.GrabRounding = 8 * sc; st.PopupRounding = 8 * sc;
    st.ScrollbarRounding = 4 * sc; st.ScrollbarSize = 8 * sc; st.GrabMinSize = 16 * sc;
    st.ItemSpacing = ImVec2(8 * sc, 6 * sc); st.ItemInnerSpacing = ImVec2(6 * sc, 6 * sc);
    st.FramePadding = ImVec2(10 * sc, 7 * sc); st.WindowPadding = ImVec2(12 * sc, 12 * sc);
    st.WindowBorderSize = 0; st.ChildBorderSize = 0; st.PopupBorderSize = 1; st.FrameBorderSize = 1;
}

static void gui_loop() {
    SetProcessDPIAware();
    UINT dpi = GetDpiForSystem();
    float dsc = dpi ? (float)dpi / 96.0f : 1.0f;
    if (dsc < 1.0f) dsc = 1.0f;
    static const float tmul[4] = { 1.0f, 1.25f, 1.5f, 2.0f };   // text size levels (WCAG: readable up to 200 %)
    GuiState gs;
    settings_load(gs.s);
    if (gs.s.sync_ver < 2) { gs.s.mic_trim = 0; gs.s.sync_ver = 2; settings_save(gs.s); }   // the automatic sensor offset replaces the old hand trim
    int cur_tsz = gs.s.tsz;
    float sc = dsc * tmul[cur_tsz];
    g_sc = sc;
    if (SDL_Init(SDL_INIT_VIDEO) != 0) { ulog("[error] SDL init failed: %s", SDL_GetError()); return; }
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    SDL_Window* win = SDL_CreateWindow("Timbra", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, (int)(1120 * dsc * std::min(tmul[cur_tsz], 1.25f)), (int)(720 * dsc * std::min(tmul[cur_tsz], 1.25f)), SDL_WINDOW_RESIZABLE);
    SDL_Renderer* ren = win ? SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC) : nullptr;
    if (win && !ren) ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    if (!win || !ren) { ulog("[error] window failed: %s", SDL_GetError()); return; }
    auto set_min = [&](float s2) {   // minimum window size, never larger than the screen
        SDL_Rect db; int mw = (int)(860 * s2), mh = (int)(540 * s2);
        if (SDL_GetDisplayBounds(0, &db) == 0) { mw = std::min(mw, db.w); mh = std::min(mh, db.h); }
        SDL_SetWindowMinimumSize(win, mw, mh);
        int cw = 0, ch = 0; SDL_GetWindowSize(win, &cw, &ch);
        if (cw < mw || ch < mh) SDL_SetWindowSize(win, std::max(cw, mw), std::max(ch, mh));
    };
    set_min(sc);
    // same icon as the phone app: window title bar / taskbar icon only
    SDL_Surface* isf = SDL_CreateRGBSurfaceWithFormatFrom((void*)g_icon_rgba, 64, 64, 32, 64 * 4, SDL_PIXELFORMAT_RGBA32);
    if (isf) { SDL_SetWindowIcon(win, isf); SDL_FreeSurface(isf); }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;   // Tab / arrows / Space work on every control
    g_pal = gs.s.light ? pal_light() : pal_dark();
    build_ui(sc);
    apply_theme(g_pal);
    icons_build(ren, sc);
    ImGui_ImplSDL2_InitForSDLRenderer(win, ren);
    ImGui_ImplSDLRenderer2_Init(ren);
    g_mirror = gs.s.mirror ? 1 : 0;
    gui_apply(gs.s, false);
    g_audio.set_mic(ua_widen(gs.s.mic)); g_audio.set_trim_ms(gs.s.mic_trim);
    std::string vcam_msg;
    if (gs.s.vcam) {
        if (g_vcam_supported) { std::string e; if (!vcam_enable(true, e)) { vcam_msg = e; gs.s.vcam = false; } }
        else gs.s.vcam = false;
    }

    { std::lock_guard<std::mutex> l(g_prevmu); g_prev = av_frame_alloc(); }
    AVFrame* show = av_frame_alloc();
    SDL_Texture* tex = nullptr; int tw = 0, th = 0, tfmt = -1;
    bool have_frame = false, running = true;
    StatusLatch latch;
    g_gui_active = true; g_gui_visible = true;
    { std::string r = up_read_result(); if (!r.empty()) up_toast(r); }   // "Updated to ..." / "The update did not finish"
    int64_t next_auto = now_us() + 6000000;   // first automatic update check 6 s after start, then every 6 hours
    SnackSt snack;

    while (running && g_run) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            ImGui_ImplSDL2_ProcessEvent(&e);
            if (e.type == SDL_QUIT) running = false;
        }
        if (g_up.quit.load()) running = false;   // the update script takes over once this program has exited
        g_audio.set_enabled(gs.s.mic_sync && g_vcam_on.load());   // mic sync runs while the virtual camera is on
        if (gs.s.auto_update && UCV_BUILD > 0 && now_us() >= next_auto) { next_auto = now_us() + 6LL * 3600 * 1000000; up_check_async(false); }
        bool mini = (SDL_GetWindowFlags(win) & SDL_WINDOW_MINIMIZED) != 0;
        g_gui_visible = !mini;   // minimised: keep the phone streaming (g_gui_active stays on), only skip the preview work
        if (mini) { SDL_Delay(150); continue; }

        bool newf = false;
        {
            std::lock_guard<std::mutex> l(g_prevmu);
            if (g_prev_new) { av_frame_unref(show); av_frame_move_ref(show, g_prev); g_prev_new = false; newf = true; have_frame = true; }
        }
        const bool pv = gs.s.preview;
        if (!pv && tex) { SDL_DestroyTexture(tex); tex = nullptr; tw = th = 0; tfmt = -1; }   // preview off: free the picture
        if (pv && newf && show->width > 0) {
            int fmt = show->format;
            if (fmt == AV_PIX_FMT_NV12 || fmt == AV_PIX_FMT_YUV420P) {
                if (!tex || tw != show->width || th != show->height || tfmt != fmt) {
                    if (tex) SDL_DestroyTexture(tex);
                    tex = SDL_CreateTexture(ren, fmt == AV_PIX_FMT_NV12 ? SDL_PIXELFORMAT_NV12 : SDL_PIXELFORMAT_IYUV, SDL_TEXTUREACCESS_STREAMING, show->width, show->height);
                    tw = show->width; th = show->height; tfmt = fmt;
                }
                if (tex) {
                    if (fmt == AV_PIX_FMT_NV12) SDL_UpdateNVTexture(tex, nullptr, show->data[0], show->linesize[0], show->data[1], show->linesize[1]);
                    else SDL_UpdateYUVTexture(tex, nullptr, show->data[0], show->linesize[0], show->data[1], show->linesize[1], show->data[2], show->linesize[2]);
                }
            }
        }

        // layout: 56dp app bar, preview stage on the left, 380dp control panel on the right, 36dp status bar, 12dp gutters
        int ww = 0, wh = 0;
        SDL_GetRendererOutputSize(ren, &ww, &wh);
        float panelW = 380 * sc; if (panelW > ww * 0.5f) panelW = ww * 0.5f;
        const float mg = S(GUT), pad = 8 * sc, barH = 62 * sc, statH = 36 * sc;
        const float sx0 = mg, sy0 = barH, sx1 = (float)ww - panelW, sy1 = (float)wh - statH;
        bool live = have_frame && (now_us() - g_prev_us.load()) < 1500000;

        SdlCol(ren, g_pal.surf);
        SDL_RenderClear(ren);
        bool vid = false;
        SDL_Rect dst = { 0, 0, 0, 0 };
        if (pv && tex && live) {
            float aw = sx1 - sx0 - 2 * pad, ah = sy1 - sy0 - 2 * pad;
            float s = std::min(aw / (float)tw, ah / (float)th);
            if (s > 0) {
                int dw = (int)(tw * s), dh = (int)(th * s);
                dst.x = (int)(sx0 + (sx1 - sx0 - dw) * 0.5f); dst.y = (int)(sy0 + pad); dst.w = dw; dst.h = dh;   // top aligned, not centred
                SDL_SetTextureColorMod(tex, 255, 255, 255);
                SDL_RenderCopyEx(ren, tex, nullptr, &dst, 0, nullptr, g_mirror.load() ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE);
                vid = true;
            }
        }

        // phone info (battery etc.) and the code the phone is really sending
        std::string pst, actual;
        { std::lock_guard<std::mutex> l(g_infomu); pst = g_pstatus; actual = g_actual;
          if (g_caps != gs.capsTxt) { gs.capsTxt = g_caps; parse_caps(gs); sync_selection(gs); } }
        adopt_sel(gs, pst, ImGui::GetTime());
        {   static double expT = 0.0; double tn = ImGui::GetTime();   // phone shutter time -> mic sync (once a second)
            if (tn - expT > 1.0) { expT = tn; JV ej; if (!pst.empty() && jparse_all(pst, ej) && ej.t == 'o' && ej.get("expMs")) g_audio.note_exposure(ej.num("expMs")); } }

        if (gs.s.tsz != cur_tsz) {   // text size changed: rebuild fonts and sizes before the frame starts
            cur_tsz = gs.s.tsz; sc = dsc * tmul[cur_tsz];
            build_ui(sc); apply_theme(g_pal); icons_build(ren, sc);
            ImGui_ImplSDLRenderer2_DestroyDeviceObjects();
            set_min(sc);
            settings_save(gs.s);
            continue;
        }
        ImGui_ImplSDLRenderer2_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();

        latch.update(get_status(), get_sub(), now_us());
        std::string title; int kind = status_view(live, latch.shown, title);
        double fps = g_stat_fps.load(), lat = g_stat_lat.load();
        ImDrawList* bg = ImGui::GetBackgroundDrawList();

        // preview stage: rounded corners for the stage and for the picture; state text when nothing is live
        if (vid) {   // round the picture's corners; the stroke is clipped to the stage so it never paints outside it
            bg->PushClipRect(ImVec2(sx0, sy0), ImVec2(sx1, sy1), true);
            RoundOut(bg, ImVec2((float)dst.x, (float)dst.y), ImVec2((float)(dst.x + dst.w), (float)(dst.y + dst.h)), 10 * sc, 14 * sc, Cu(g_pal.surf));
            bg->PopClipRect();
        }
        if (!live || !pv) {
            std::string sub = latch.sub;
            std::string ttl = title;
            if (live) { ttl = "Preview is off"; sub = "The phone is connected and streaming, and the virtual camera still works. Turn on Live preview to see the picture here."; }
            float bw = std::min(sx1 - sx0 - 48 * sc, 400 * sc);
            ImVec2 t1 = TSize(f_head, ttl.c_str(), bw);
            float t2h = CenterWrap(nullptr, f_body, 0, 0, 0, sub, bw);
            float tsz = 112 * sc, gap = 24 * sc;   // icon tile
            float total = tsz + gap + t1.y + 8 * sc + t2h;
            float cx = (sx0 + sx1) * 0.5f, y = (sy0 + sy1) * 0.5f - total * 0.5f;
            // stage fill covers the whole preview area (everything left of the panel, between the bar and the status line)
            bg->AddRectFilled(ImVec2(sx0, sy0), ImVec2(sx1, sy1), Cu(g_pal.stage), 24 * sc);
            bg->AddRectFilled(ImVec2(cx - tsz * 0.5f, y), ImVec2(cx + tsz * 0.5f, y + tsz), Cu(g_pal.card), 32 * sc);
            bg->AddRect(ImVec2(cx - tsz * 0.5f + 0.5f, y + 0.5f), ImVec2(cx + tsz * 0.5f - 0.5f, y + tsz - 0.5f), Cu(g_pal.outV), 32 * sc, 0, 1.0f);
            Ico(bg, live ? IC_VIDOFF : (kind == 3 ? IC_ALERT : IC_PHONE), ImVec2(cx, y + tsz * 0.5f), IS_STAGE, Cu(g_pal.outl));   // neutral: the chip carries the status colour
            y += tsz + gap;
            DText(bg, f_head, ImVec2(cx - t1.x * 0.5f, y), Cu(g_pal.onSurf), ttl.c_str(), bw);
            y += t1.y + 8 * sc;
            CenterWrap(bg, f_body, cx, y, Cu(g_pal.onVar), sub, bw);
        } else if (vid) {
            char ov[96];
            snprintf(ov, sizeof ov, "%d" MUL "%d" SEP "%.0f fps" SEP "%.0f ms", tw, th, fps, lat);
            float oh = TSize(f_small, ov).y + 10 * sc;
            Overlay(bg, ImVec2((float)dst.x + 10 * sc, (float)(dst.y + dst.h) - 10 * sc - oh), ov);
        }

        // ----- app bar: logo, name, status chip, theme button -----
        {
            ImGui::SetNextWindowPos(ImVec2(0, 0));
            ImGui::SetNextWindowSize(ImVec2((float)ww, (float)wh));   // one window holds the bar and the panel (flattened child) so Tab follows one order
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
            ImGui::Begin("##bar", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                                           ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBringToFrontOnFocus);
            ImGui::PopStyleVar();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            float cy = barH * 0.5f, lx = mg;

            // round tonal buttons on the right: text smaller, text larger, theme
            const float bs = 40 * sc;
            auto tbtn = [&](const char* id, ImVec2 pp, bool en, const char* tip, const char* txt, bool glyph) -> bool {
                ImGui::SetCursorScreenPos(pp);
                bool pr = ImGui::InvisibleButton(id, ImVec2(bs, bs));
                bool hv = ImGui::IsItemHovered(), pac = ImGui::IsItemActive() && en;
                if (hv) { ImGui::SetMouseCursor(ImGuiMouseCursor_Hand); ImGui::PushFont(f_small); ImGui::SetTooltip("%s", tip); ImGui::PopFont(); }
                ImVec4 fill = Mix(g_pal.secC, g_pal.onSecC, 0.10f * Anim(ImGui::GetItemID() ^ 0x88u, (hv && en) ? 1.0f : 0.0f, 16.0f));
                ImVec2 ctr(pp.x + bs * 0.5f, pp.y + bs * 0.5f);
                RaisedGfx(dl, pp, ImVec2(pp.x + bs, pp.y + bs), bs * 0.5f, fill, g_pal.onSecC, pac);
                if (glyph) Ico(dl, gs.s.light ? IC_MOON : IC_SUN, ctr, IS_ROW, Cu(g_pal.onSecC));
                else { ImVec2 ts = TSize(f_label, txt); DText(dl, f_label, ImVec2(ctr.x - ts.x * 0.5f, ctr.y - ts.y * 0.5f), Cu(en ? g_pal.onSecC : g_pal.outl), txt); }
                FocusRing(dl, pp, ImVec2(pp.x + bs, pp.y + bs), bs * 0.5f);
                return pr && en;
            };
            ImVec2 bp((float)ww - mg - bs, cy - bs * 0.5f);
            ImVec2 bpl(bp.x - bs - 8 * sc, bp.y), bmi(bpl.x - bs - 8 * sc, bp.y);
            ImVec2 bup(bmi.x - bs - 8 * sc, bp.y);
            // updates: refresh icon (spins while checking; the toast gives the feedback, so no tooltip then); turns into a filled download button when a newer build is waiting
            {
                int ust = g_up.st.load();
                bool uav = ust == UP_AVAIL, ubusy = ust == UP_CHECKING || ust == UP_DOWNLOADING || ust == UP_APPLYING;
                ImGui::SetCursorScreenPos(bup);
                bool upr = ImGui::InvisibleButton("##update", ImVec2(bs, bs));
                bool uhv = ImGui::IsItemHovered(), uac = ImGui::IsItemActive();
                if (uhv) {
                    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                    if (ust != UP_CHECKING) {
                        std::string tip;
                        if (uav) { std::lock_guard<std::mutex> l(g_up.mu); char b[64]; snprintf(b, sizeof b, "Update available (build %lld)", g_up.info.build); tip = b; }
                        else if (ubusy) tip = "Updating...";
                        else tip = "Check for updates" SEP "Timbra " + up_version_text();
                        ImGui::PushFont(f_small); ImGui::SetTooltip("%s", tip.c_str()); ImGui::PopFont();
                    }
                }
                ImVec4 ubg = uav ? g_pal.pri : g_pal.secC, ufg = uav ? g_pal.onPri : g_pal.onSecC;
                ImVec2 uc(bup.x + bs * 0.5f, bup.y + bs * 0.5f);
                RaisedGfx(dl, bup, ImVec2(bup.x + bs, bup.y + bs), bs * 0.5f, uhv && !ubusy ? Mix(ubg, ufg, 0.10f) : ubg, ufg, uac && !ubusy);
                if (uav) Ico(dl, IC_DOWNLOAD, uc, IS_ROW, Cu(ufg));
                else IcoRot(dl, IC_REFRESH, uc, IS_ROW, Cu(ufg), ust == UP_CHECKING ? (float)ImGui::GetTime() * 6.0f : 0.0f);
                FocusRing(dl, bup, ImVec2(bup.x + bs, bup.y + bs), bs * 0.5f);
                if (upr && !ubusy) { if (uav) g_up.open_req = true; else up_check_async(true); }
            }

            if (tbtn("##tminus", bmi, gs.s.tsz > 0, "Smaller text", "A-", false)) gs.s.tsz--;
            if (tbtn("##tplus", bpl, gs.s.tsz < 3, "Larger text", "A+", false)) gs.s.tsz++;
            if (tbtn("##theme", bp, true, gs.s.light ? "Switch to dark theme" : "Switch to light theme", "", true)) {
                gs.s.light = !gs.s.light;
                g_pal = gs.s.light ? pal_light() : pal_dark();
                apply_theme(g_pal);
                settings_save(gs.s);
            }

            // status chip, left of the theme button
            ImVec4 cbg = g_pal.card, cfg = g_pal.onSurf, cdot = g_pal.outl;   // neutral outlined pill, only the dot carries the status colour
            if (kind == 1) { cdot = g_pal.ok; cdot.w = 0.55f + 0.45f * (0.5f + 0.5f * sinf((float)ImGui::GetTime() * 4.0f)); }
            else if (kind == 2) cdot = g_pal.warn;
            else if (kind == 3) cdot = g_pal.err;
            float cw = ChipWidth(title.c_str());
            float room = bup.x - 12 * sc - lx;
            std::string ct = title;
            if (cw > room && ct.size() > 14) ct = ct.substr(0, 12) + "...";
            ChipAt(dl, lx + ChipWidth(ct.c_str()), cy, ct.c_str(), cbg, cfg, cdot);
        }   // the bar window stays open: the panel below is its child

        // ----- control panel (right), scrolls if the window is short -----
        ImGui::SetCursorScreenPos(ImVec2((float)ww - panelW, barH));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(mg, 0));
        ImGui::BeginChild("##panel", ImVec2(panelW, sy1 - barH), ImGuiChildFlags_NavFlattened | ImGuiChildFlags_AlwaysUseWindowPadding,
                          ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollWithMouse);
        ImGui::PopStyleVar();
        {   // eased mouse-wheel scrolling (the panel's own wheel handling is off)
            static float stgt = 0.0f, slast = 0.0f;
            ImGuiIO& sio = ImGui::GetIO();
            float scur = ImGui::GetScrollY(), smax = ImGui::GetScrollMaxY();
            if (fabsf(scur - slast) > 1.5f) stgt = scur;   // moved by the scrollbar or a resize
            if (sio.MouseWheel != 0.0f && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && !ImGui::IsPopupOpen((const char*)nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) stgt -= sio.MouseWheel * 80.0f * sc;
            stgt = std::max(0.0f, std::min(stgt, smax));
            scur += (stgt - scur) * std::min(1.0f, std::min(sio.DeltaTime, 1.0f / 30.0f) * 14.0f);
            if (fabsf(stgt - scur) < 1.0f) scur = stgt;
            scur = floorf(scur + 0.5f);
            if (scur != ImGui::GetScrollY()) ImGui::SetScrollY(scur);
            slast = scur;
        }

        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));   // vertical gaps between cards are explicit (Gap)

        // virtual camera: master switch + state line, then the two output options
        CardBegin("##vcam");
        {
            bool v = g_vcam_on.load();
            if (g_vbusy.load() && [&] { std::lock_guard<std::mutex> l(g_vmu); return g_vdone; }()) {   // worker finished: apply the result
                std::lock_guard<std::mutex> l(g_vmu);
                vcam_msg = g_vok ? std::string() : g_verr; gs.s.vcam = g_vok ? g_vwant : false; settings_save(gs.s);
                g_vdone = false; g_vbusy = 0; v = g_vcam_on.load();
            }
            int vb = g_vbusy.load();
            std::string vsub; const ImVec4* vcol = &g_pal.onVar;
            bool hint = false;
            if (!g_vcam_supported) { vsub = g_vcam_why; vcol = &g_pal.err; }
            else if (!vcam_msg.empty()) { vsub = vcam_msg; vcol = &g_pal.err; }
            else if (vb) { vsub = vb == 1 ? "Turning on..." : "Turning off..."; }
            else if (g_vcam_on.load()) {
                if (consumer_recent(2000)) { vsub = "In use by an app"; vcol = &g_pal.ok; }
                else { vsub = "On" SEP "ready for your apps"; hint = true; }
            } else vsub = "Off";
            if (CardHeader(IC_VIDEO, "Virtual camera", vsub.c_str(), *vcol, "##vc", &v, g_vcam_supported, vb)) vcam_toggle_async(v);
            Rule();
            bool mir = g_mirror.load() != 0;
            if (ToggleRow(IC_FLIP, "Mirror picture", "Flip left to right", "##mir", &mir)) {
                g_mirror = mir ? 1 : 0;
                if (g_sh.hdr) g_sh.hdr->mirror = g_mirror.load();
                gs.s.mirror = mir; settings_save(gs.s);
            }
            Gap(IGAP);
            bool pvv = gs.s.preview;
            if (ToggleRow(pvv ? IC_EYE : IC_EYEOFF, "Live preview", pvv ? "Show the picture here" : "Off, saves PC resources", "##pv", &pvv)) { gs.s.preview = pvv; settings_save(gs.s); }
            if (hint) { Gap(IGAP); TextC(f_small, g_pal.onVar, "Choose \"Timbra Camera\" in your app.", true); }
        }
        CardEnd();
        Gap(GUT);

        // microphone sync: the real microphone, held back by the video delay, played into the virtual cable
        CardBegin("##mic");
        {
            UaStatus us = g_audio.status();
            static std::vector<UaDev> mics; static double micT = -10.0;
            if (ImGui::GetTime() - micT > 3.0) { micT = ImGui::GetTime(); mics = ua_list(true); }
            std::string msub; const ImVec4* mcol = &g_pal.onVar;
            if (!gs.s.mic_sync) msub = "Off";
            else if (!g_vcam_on.load()) msub = "Starts with the virtual camera";
            else if (us.cable_missing) { msub = "Needs the free VB-Cable"; mcol = &g_pal.warn; }
            else if (us.running && us.live && gs.s.mic == "phone" && !us.phone_ok) { msub = "No phone mic: turn it on in the phone app"; mcol = &g_pal.warn; }
            else if (us.running && us.live) { char b[96]; snprintf(b, sizeof b, "In sync" SEP "voice delayed %.0f ms", us.delay_ms); msub = b; mcol = &g_pal.ok; }
            else if (us.running) msub = "Waiting for the video";
            else msub = us.state.empty() ? "Starting" : us.state;
            bool msw = gs.s.mic_sync;
            if (CardHeader(IC_MIC, "Microphone sync", msub.c_str(), *mcol, "##ms", &msw)) { gs.s.mic_sync = msw; settings_save(gs.s); }
            if (gs.s.mic_sync) {
                Rule();
                if (us.cable_missing) {
                    TextC(f_small, g_pal.onVar, "Needs the free VB-Cable. Install it, restart the PC, reopen Timbra.", true);
                    Gap(IGAP);
                    if (PillButton("##getcable", "Get VB-Cable", true)) ShellExecuteA(nullptr, "open", "https://vb-audio.com/Cable/", nullptr, nullptr, SW_SHOWNORMAL);
                } else {
                    FieldLabel("Microphone");
                    std::vector<const UaDev*> pick;
                    for (const UaDev& d : mics) if (!ua_is_cable_name(d.name)) pick.push_back(&d);
                    std::string cur = "Windows default microphone";
                    for (const UaDev* d : pick) if (!gs.s.mic.empty() && ua_utf8(d->id.c_str()) == gs.s.mic) cur = d->name;
                    if (gs.s.mic == "phone") cur = "Phone microphone";
                    if (ModernCombo("##micsel", cur.c_str(), (int)pick.size() + 2)) {
                        if (ComboItem(0, "Windows default microphone", gs.s.mic.empty())) { gs.s.mic.clear(); g_audio.set_mic(std::wstring()); settings_save(gs.s); }
                        if (ComboItem(1, "Phone microphone", gs.s.mic == "phone")) { gs.s.mic = "phone"; gs.s.mic_trim = 0; g_audio.set_trim_ms(0); g_audio.set_mic(L"phone"); settings_save(gs.s); }
                        for (int i = 0; i < (int)pick.size(); i++) {
                            std::string id8 = ua_utf8(pick[i]->id.c_str());
                            if (ComboItem(i + 2, pick[i]->name.c_str(), id8 == gs.s.mic)) { gs.s.mic = id8; g_audio.set_mic(pick[i]->id); settings_save(gs.s); }
                        }
                        ComboEnd();
                    }
                    Gap(IGAP);
                    if (us.running) {
                        float f = (float)((us.level_db + 60.0) / 60.0); f = f < 0.0f ? 0.0f : (f > 1.0f ? 1.0f : f);
                        char lv[32]; snprintf(lv, sizeof lv, "%.0f dB", us.level_db);
                        MetricRow(IC_WAVE, "Microphone level", lv, f, g_pal.pri);
                        Gap(IGAP);
                    }
                    char tb[64]; snprintf(tb, sizeof tb, "Fine tune: %+d ms", gs.s.mic_trim);
                    FieldLabel(tb);
                    if (PillButton("##trm", "- 10 ms", false)) { gs.s.mic_trim = std::max(-200, gs.s.mic_trim - 10); g_audio.set_trim_ms(gs.s.mic_trim); settings_save(gs.s); }
                    ImGui::SameLine(0.0f, S(8));
                    if (PillButton("##trp", "+ 10 ms", false)) { gs.s.mic_trim = std::min(500, gs.s.mic_trim + 10); g_audio.set_trim_ms(gs.s.mic_trim); settings_save(gs.s); }
                    Gap(IGAP);
                    TextC(f_small, g_pal.onVar, "Sync is automatic. Pick \"CABLE Output\" as the mic in your app.", true);
                }
            }
        }
        CardEnd();
        Gap(GUT);

        // phone: three meters (battery, temperature, connection). Bars carry the value, the text carries the exact number and any warning.
        CardBegin("##phone");
        {
            JV pj;
            bool conn = !pst.empty() && jparse_all(pst, pj) && pj.t == 'o' && pj.get("batt");
            CardHeader(IC_PHONE, "Phone", conn ? (live ? "Connected" : "Last known status") : "Not connected", g_pal.onVar, nullptr, nullptr);
            Rule();
            char vb[48];
            if (conn) {
                bool chg = pj.num("plugged") > 0;
                int bt = (int)pj.num("batt");
                bool low = !chg && bt <= 20, crit = !chg && bt <= 10;
                snprintf(vb, sizeof vb, "%d%%%s", bt, chg ? SEP "charging" : (crit ? SEP "very low" : (low ? SEP "low" : "")));
                MetricRow(chg ? IC_CHARGE : IC_BATT, "Battery", vb, bt / 100.0f, crit ? g_pal.err : (low ? g_pal.warn : g_pal.pri));
                Gap(IGAP);
                double tc = pj.num("tempC");
                bool hot = tc >= 46.0, warm = tc >= 42.0;
                snprintf(vb, sizeof vb, "%.1f " DEG "C%s", tc, hot ? SEP "too hot" : (warm ? SEP "warm" : ""));
                MetricRow(IC_THERM, "Temperature", vb, (float)((tc - 20.0) / 30.0), hot ? g_pal.err : (warm ? g_pal.warn : g_pal.pri));
            } else {
                MetricRow(IC_BATT, "Battery", "No data", -1.0f, g_pal.pri);
                Gap(IGAP);
                MetricRow(IC_THERM, "Temperature", "No data", -1.0f, g_pal.pri);
            }
            Gap(IGAP);
            // connection: how much of the requested frame rate really arrives, plus the delay
            if (live && fps > 0.0) {
                // bars follow the (smoothed) delay: <=150 ms = 4, <=250 = 3, <=400 = 2, slower = 1
                static double smLat = -1.0; smLat = smLat < 0 ? lat : smLat + (lat - smLat) * 0.04;
                int bars = smLat <= 150.0 ? 4 : (smLat <= 250.0 ? 3 : (smLat <= 400.0 ? 2 : 1));
                const char* q = bars >= 3 ? "Good" : (bars == 2 ? "Fair" : "Weak");
                snprintf(vb, sizeof vb, "%s" SEP "%.0f ms", q, smLat);
                MetricRow(IC_SIGNAL, "Connection", vb, 1.0f, bars >= 3 ? g_pal.pri : (bars == 2 ? g_pal.warn : g_pal.err), bars);
            } else MetricRow(IC_SIGNAL, "Connection", "No video", -1.0f, g_pal.pri, 0);
            if (conn && !pj.str("gov").empty()) {
                Gap(GUT);
                TextC(f_small, g_pal.warn, pj.str("gov").c_str(), true);
            }
            if (conn && !pj.str("drain").empty()) {
                Gap(IGAP);
                TextC(f_small, g_pal.warn, pj.str("drain").c_str(), true);
            }
            if (conn && pj.num("guardStage") > 0) {
                std::string gm = pj.str("guard");
                Gap(IGAP);
                TextC(f_small, g_pal.warn, gm.empty() ? "The phone is protecting itself (heat or battery)." : gm.c_str(), true);
            }
        }
        CardEnd();
        Gap(GUT);

        // phone picture
        CardBegin("##pic");
        {
            CardHeader(IC_CAMERA, "Phone picture", "Same settings as on the phone", g_pal.onVar, nullptr, nullptr);
            Rule();
            {   // always shown: the choice is saved on the phone, so both apps show and change the same settings
                if (gs.cams.empty()) {
                    TextC(f_small, g_pal.onVar, "The camera list appears once the phone is connected.", true);
                    Gap(IGAP);
                } else {
                    bool changed = false;
                    FieldLabel("Camera");
                    if (ModernCombo("##cam", gs.cams[gs.ci].name.c_str(), (int)gs.cams.size())) {
                        for (int i = 0; i < (int)gs.cams.size(); i++) {
                            if (ComboItem(i, gs.cams[i].name.c_str(), i == gs.ci)) { gs.ci = i; pick_mode(gs, 1920, 1080, 30); changed = true; }
                        }
                        ComboEnd();
                    }
                    Gap(IGAP);
                    GCam& c = gs.cams[gs.ci];
                    FieldLabel("Resolution");
                    if (ModernCombo("##res", c.modes[gs.mi].label.c_str(), (int)c.modes.size())) {
                        for (int i = 0; i < (int)c.modes.size(); i++) {
                            if (ComboItem(i, c.modes[i].label.c_str(), i == gs.mi)) { int wf = c.modes[gs.mi].fps[gs.fi]; gs.mi = i; gs.fi = 0; GMode& m = c.modes[i]; for (size_t k = 0; k < m.fps.size(); k++) if (m.fps[k] == wf) gs.fi = (int)k; changed = true; }
                        }
                        ComboEnd();
                    }
                    Gap(IGAP);
                    GMode& m = c.modes[gs.mi];
                    char fb[32]; snprintf(fb, sizeof fb, "%d fps", m.fps[gs.fi]);
                    FieldLabel("Frame rate");
                    if (ModernCombo("##fps", fb, (int)m.fps.size())) {
                        for (int i = 0; i < (int)m.fps.size(); i++) {
                            char b2[32]; snprintf(b2, sizeof b2, "%d fps", m.fps[i]);
                            if (ComboItem(i, b2, i == gs.fi)) { gs.fi = i; changed = true; }
                        }
                        ComboEnd();
                    }
                    Gap(IGAP);
                    if (changed) push_selection(gs);
                }
                FieldLabel("Bitrate");
                static const char* const qLab[2] = { "Automatic", "Manual" };
                int qsel = gs.s.br == 0 ? 0 : 1;
                int qn = Segmented("##q", qLab, 2, qsel);
                if (qn != qsel) { gs.s.br = qn == 0 ? 0 : 12000000; push_selection(gs); }
                if (gs.s.br != 0) {
                    Gap(12);
                    int mb = gs.s.br / 1000000; if (mb < 4) mb = 4;
                    bool done = false;
                    if (BitrateSlider("##br", &mb, k_br_steps, (int)(sizeof k_br_steps / sizeof k_br_steps[0]), "Mbit/s", &done)) gs.s.br = mb * 1000000;
                    if (done) { gs.s.br = snap_br(gs.s.br / 1000000) * 1000000; push_selection(gs); }
                }
            }
        }
        CardEnd();
        Gap(GUT);
        {   // soft fade where the controls scroll under the top and bottom edge (drawn last; the scrollbar is drawn after it)
            ImDrawList* fd = ImGui::GetWindowDrawList();
            ImVec2 wp = ImGui::GetWindowPos(); float fw = ImGui::GetWindowWidth(), fh = S(28), wh2 = ImGui::GetWindowHeight();
            float sy = ImGui::GetScrollY(), smx = ImGui::GetScrollMaxY();
            float ta = std::min(1.0f, sy / fh), ba = std::min(1.0f, (smx - sy) / fh);
            ImVec4 o = g_pal.surf, z = g_pal.surf; z.w = 0.0f;
            ImVec4 ot = o; ot.w = ta; ImVec4 ob = o; ob.w = ba;
            if (ta > 0.01f) fd->AddRectFilledMultiColor(wp, ImVec2(wp.x + fw, wp.y + fh), Cu(ot), Cu(ot), Cu(z), Cu(z));
            if (ba > 0.01f) fd->AddRectFilledMultiColor(ImVec2(wp.x, wp.y + wh2 - fh), ImVec2(wp.x + fw, wp.y + wh2), Cu(z), Cu(z), Cu(ob), Cu(ob));
        }
        ImGui::PopStyleVar();
        ImGui::EndChild();
        ImGui::End();   // ##bar (root of bar + panel)

        up_dialog((float)ww, (float)wh);
        { std::string m; bool hn = up_take_toast(m); up_snack(snack, hn ? &m : nullptr, (sx0 + sx1) * 0.5f, sy1, ImGui::GetTime()); }

        // OBS and Timbra can't share the camera: tell the user once when OBS opens, and keep a hint in the status bar
        static bool obsOpen = false; static double obsT = -10.0;
        if (ImGui::GetTime() - obsT > 2.0) {
            obsT = ImGui::GetTime(); bool o = obs_is_open();
            if (o && !obsOpen) up_toast("OBS is open. To see the camera in OBS, close Timbra.");
            obsOpen = o;
        }
        // ----- status bar: hint on the left -----
        {
            const char* hint = obsOpen ? "OBS is open: close Timbra to see the camera in OBS."
                                       : "Minimise to keep the camera running. Closing this window turns it off.";
            float ty = (float)wh - statH + (statH - TSize(f_small, hint).y) * 0.5f;
            float rw = 0.0f;
            float hw = TSize(f_small, hint).x;
            if (mg + hw + 16 * sc < (float)ww - mg - rw) DText(bg, f_small, ImVec2(mg, ty), Cu(g_pal.onVar), hint);
        }

        ImGui::Render();
        imrender(ImGui_ImplSDLRenderer2_RenderDrawData, ImGui::GetDrawData(), ren, 0);
        SDL_RenderPresent(ren);
    }

    g_audio.set_enabled(false);
    g_gui_active = false; g_gui_visible = false;
    ImGui_ImplSDLRenderer2_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();
    if (tex) SDL_DestroyTexture(tex);
    for (int v = 0; v < 3; v++) for (int i = 0; i < IC_N; i++) if (g_ic[v][i]) SDL_DestroyTexture(g_ic[v][i]);
    av_frame_free(&show);
    SDL_DestroyRenderer(ren); SDL_DestroyWindow(win); SDL_Quit();
}
