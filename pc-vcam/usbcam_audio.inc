// usbcam_audio.inc - "Mic sync": keeps the sound in step with the picture, automatically.
//
// Why: the phone picture reaches the apps ~90-300 ms after it was exposed, a PC microphone is heard at once, so in a call the
// voice runs ahead of the lips. This module captures the chosen microphone (WASAPI), holds the sound back by exactly the delay
// the video has right now, and plays it into a virtual audio cable (VB-Cable). In Zoom / Meet / Teams / OBS the person picks
// "CABLE Output" as the microphone instead of the real one.
//
// Automatic parts (no user action):
//  - the delay follows the measured video delay (camera exposure -> frame handed to the apps, median of the last ~1 s, plus the
//    Frame Server hand-off), so it adapts when the phone, the resolution, the heat or the load change it;
//  - every microphone packet carries its capture time (QPC) and the render side knows how much sound is still queued in the
//    output device, so the real delay is controlled end to end, whatever buffer sizes the two devices use;
//  - clock drift between the microphone and the cable is removed by a tiny resample (< 0.8 %, inaudible); large changes jump
//    with a 10 ms crossfade;
//  - without live video (phone unplugged, no stream) the delay falls back to the minimum so plain audio calls are not delayed.
// One thread, no locks on the audio path. Included only in the GUI build (UCV_GUI).
#pragma once
#include <shellapi.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <algorithm>
#include <cmath>

static const PROPERTYKEY kUaFriendlyName = { { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 14 };

struct UaDev { std::wstring id; std::string name; };

static std::string ua_utf8(const wchar_t* w) {
    if (!w || !*w) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return std::string();
    std::string s((size_t)n - 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], n, nullptr, nullptr);
    return s;
}
static std::wstring ua_widen(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (n <= 1) return std::wstring();
    std::wstring w((size_t)n - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
    return w;
}
static std::string ua_lower(std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c + 32); return s; }
static bool ua_is_cable_name(const std::string& n) { return ua_lower(n).find("cable") != std::string::npos; }

static std::string ua_dev_name(IMMDevice* d) {
    std::string out;
    IPropertyStore* ps = nullptr;
    if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, &ps)) && ps) {
        PROPVARIANT pv; PropVariantInit(&pv);
        if (SUCCEEDED(ps->GetValue(kUaFriendlyName, &pv)) && pv.vt == VT_LPWSTR) out = ua_utf8(pv.pwszVal);
        PropVariantClear(&pv);
        ps->Release();
    }
    return out;
}
static std::wstring ua_dev_id(IMMDevice* d) {
    std::wstring out; LPWSTR id = nullptr;
    if (SUCCEEDED(d->GetId(&id)) && id) { out = id; CoTaskMemFree(id); }
    return out;
}

// active endpoints of one kind (capture = microphones, else playback devices)
static std::vector<UaDev> ua_list(bool capture) {
    std::vector<UaDev> v;
    IMMDeviceEnumerator* en = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en)) || !en) return v;
    IMMDeviceCollection* col = nullptr;
    if (SUCCEEDED(en->EnumAudioEndpoints(capture ? eCapture : eRender, DEVICE_STATE_ACTIVE, &col)) && col) {
        UINT n = 0; col->GetCount(&n);
        for (UINT i = 0; i < n; i++) {
            IMMDevice* d = nullptr;
            if (FAILED(col->Item(i, &d)) || !d) continue;
            UaDev x; x.id = ua_dev_id(d); x.name = ua_dev_name(d);
            if (!x.id.empty()) v.push_back(x);
            d->Release();
        }
        col->Release();
    }
    en->Release();
    return v;
}
// the virtual cable we play into: "CABLE Input (VB-Audio Virtual Cable)" (also "Hi-Fi Cable Input")
static bool ua_find_cable(UaDev& out) {
    std::vector<UaDev> r = ua_list(false);
    const UaDev* best = nullptr;
    for (const UaDev& d : r) {
        std::string n = ua_lower(d.name);
        if (n.find("cable input") == std::string::npos) continue;
        if (!best || n.compare(0, 11, "cable input") == 0) best = &d;
    }
    if (!best) return false;
    out = *best;
    return true;
}
// the Windows default microphone, but never one of the cable's own devices (that would be a feedback loop)
static bool ua_default_mic(UaDev& out) {
    IMMDeviceEnumerator* en = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en)) || !en) return false;
    IMMDevice* d = nullptr; bool ok = false;
    if (SUCCEEDED(en->GetDefaultAudioEndpoint(eCapture, eCommunications, &d)) && d) {
        UaDev x; x.id = ua_dev_id(d); x.name = ua_dev_name(d);
        d->Release();
        if (!x.id.empty() && !ua_is_cable_name(x.name)) { out = x; ok = true; }
    }
    en->Release();
    if (ok) return true;
    for (const UaDev& m : ua_list(true)) if (!ua_is_cable_name(m.name)) { out = m; return true; }
    return false;
}
static bool ua_find_dev(bool capture, const std::wstring& id, UaDev& out) {
    for (const UaDev& d : ua_list(capture)) if (d.id == id) { out = d; return true; }
    return false;
}

static int64_t ua_now100() {   // QPC in 100 ns units (the unit WASAPI uses for capture time stamps)
    static LARGE_INTEGER f = [] { LARGE_INTEGER x; QueryPerformanceFrequency(&x); return x; }();
    LARGE_INTEGER c; QueryPerformanceCounter(&c);
    return (int64_t)((double)c.QuadPart * 1e7 / (double)f.QuadPart);
}

// phone clock -> PC now_us() offset, filled by the video session
static std::atomic<int64_t> g_ap_off{0};
static std::atomic<bool> g_ap_off_ok{false};

struct PhoneChunk { std::vector<int16_t> pcm; int64_t pts = 0; };

// reads the phone microphone (port 5004) on its own thread; connects only while video is live
class PhoneFeed {
public:
    std::atomic<bool> want{false};
    void start() { th_ = std::thread([this] { run(); }); }
    void stop() { quit_ = true; if (th_.joinable()) th_.join(); }
    bool take(PhoneChunk& c) {
        std::lock_guard<std::mutex> l(mu_);
        if (q_.empty()) return false;
        c = std::move(q_.front()); q_.pop_front(); return true;
    }
private:
    std::thread th_; std::atomic<bool> quit_{false}; std::mutex mu_; std::deque<PhoneChunk> q_;
    bool read_all(SOCKET s, void* p, int n) {
        char* c = (char*)p; int idle = 0;
        while (n > 0) {
            if (quit_ || !want) return false;
            int k = recv(s, c, n, 0);
            if (k > 0) { c += k; n -= k; idle = 0; continue; }
            if (k < 0 && WSAGetLastError() == WSAETIMEDOUT && ++idle < 6) continue;
            return false;
        }
        return true;
    }
    void run() {
        while (!quit_) {
            if (!want) { sleep_ms(200); continue; }
            SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            sockaddr_in a = {}; a.sin_family = AF_INET; a.sin_port = htons(5004); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            DWORD tmo = 500; setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tmo, sizeof tmo);
            if (s != INVALID_SOCKET && connect(s, (const sockaddr*)&a, sizeof a) == 0) {
                ulog("[audio] phone mic port open");
                uint8_t h[12];
                while (read_all(s, h, 12)) {
                    uint32_t len = ((uint32_t)h[0] << 24) | (h[1] << 16) | (h[2] << 8) | h[3];
                    if (len == 0 || len > 65536 || (len & 1)) break;
                    PhoneChunk c; for (int i = 4; i < 12; i++) c.pts = (c.pts << 8) | h[i];
                    c.pcm.resize(len / 2);
                    if (!read_all(s, c.pcm.data(), (int)len)) break;
                    std::lock_guard<std::mutex> l(mu_);
                    q_.push_back(std::move(c));
                    if (q_.size() > 200) q_.pop_front();
                }
            }
            if (s != INVALID_SOCKET) closesocket(s);
            for (int i = 0; i < 5 && !quit_; i++) sleep_ms(200);
        }
    }
};

struct UaStatus {
    bool enabled = false, running = false;
    std::string state;          // short line for the window
    std::string mic, out;       // device names in use
    double delay_ms = 0;        // delay the listener really gets now (capture -> played into the cable), measured
    double goal_ms = 0;         // what it should be: video delay + hand-off + trim
    double video_ms = 0;        // measured video delay (median)
    double fs_ms = 0;
    double level_db = -90;      // microphone level
    int underruns = 0, jumps = 0;
    bool cable_missing = false, live = false, phone_ok = false;
};

class AudioSync {
public:
    static constexpr int RATE = 48000;

    void set_enabled(bool on) {
        if (on == enabled_.load()) return;
        enabled_ = on;
        if (on) {
            stop_thread_ = false;
            th_ = std::thread([this] { thread_main(); });
        } else {
            stop_thread_ = true;
            if (th_.joinable()) th_.join();
            std::lock_guard<std::mutex> l(smu_); st_.running = false; st_.state = "Off";
        }
    }
    void set_mic(const std::wstring& id) {   // empty = Windows default microphone
        { std::lock_guard<std::mutex> l(cmu_); if (id == mic_id_) return; mic_id_ = id; }
        gen_++;
    }
    void set_trim_ms(int ms) { trim_ms_ = std::max(-200, std::min(500, ms)); }

    // called for every video frame handed to the apps: camera exposure -> frame written (ms). Cheap.
    void note_video(double lat_ms) {
        if (lat_ms < -20 || lat_ms > 3000) return;
        std::lock_guard<std::mutex> l(vmu_);
        hist_[hn_ % 31] = lat_ms; hn_++;
        int n = (int)std::min<uint64_t>(hn_, 31);
        double t[31]; for (int i = 0; i < n; i++) t[i] = hist_[i];
        std::nth_element(t, t + n / 2, t + n);
        vid_med_ = t[n / 2];
        last_video_100_ = ua_now100();
    }
    void note_framesrv(double ms) { if (ms >= 0 && ms < 500) fs_ms_ = ms; }
    // live shutter time of the phone camera (ms). The video clock starts when the exposure starts but the picture shows the middle of it
    // (plus half the rolling-shutter read-out), so the voice must be held back that much less. Unknown (old phone app) = 20 ms.
    void note_exposure(double ms) { if (ms >= 0.2 && ms <= 100.0) exp_ms_ = ms; }

    UaStatus status() { std::lock_guard<std::mutex> l(smu_); UaStatus s = st_; s.enabled = enabled_.load(); return s; }
    ~AudioSync() { set_enabled(false); }

private:
    std::atomic<bool> enabled_{false}, stop_thread_{false};
    std::atomic<int> gen_{0}, trim_ms_{0};
    std::thread th_;
    std::mutex cmu_; std::wstring mic_id_;
    std::mutex vmu_; double hist_[31] = {}; uint64_t hn_ = 0; double vid_med_ = 0; int64_t last_video_100_ = 0;
    std::atomic<double> fs_ms_{0}, exp_ms_{20.0};
    std::mutex smu_; UaStatus st_;

    void set_state(const std::string& s, bool running, bool cable_missing = false) {
        std::lock_guard<std::mutex> l(smu_);
        st_.state = s; st_.running = running; st_.cable_missing = cable_missing;
        if (!running) { st_.delay_ms = 0; st_.level_db = -90; }
    }

    void thread_main() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
        std::string lastMsg;
        while (!stop_thread_) {
            UaDev out, mic;
            if (!ua_find_cable(out)) {
                set_state("Install the free VB-Cable, then restart Timbra", false, true);
                if (lastMsg != "nocable") { ulog("[audio] no virtual cable found (VB-Cable): mic sync waits"); lastMsg = "nocable"; }
                sleep_ms(1500); continue;
            }
            std::wstring want; { std::lock_guard<std::mutex> l(cmu_); want = mic_id_; }
            bool have;
            if (want == L"phone") { mic.id = want; mic.name = "Phone microphone"; have = true; }
            else have = want.empty() ? ua_default_mic(mic) : ua_find_dev(true, want, mic);
            if (!have && !want.empty()) have = ua_default_mic(mic);   // the chosen microphone is unplugged: use the default one meanwhile
            if (!have) {
                set_state("No microphone found", false);
                if (lastMsg != "nomic") { ulog("[audio] no microphone found"); lastMsg = "nomic"; }
                sleep_ms(1500); continue;
            }
            lastMsg.clear();
            int g0 = gen_.load();
            std::string err = run_session(mic, out, g0);
            if (stop_thread_) break;
            if (!err.empty()) { ulog("[audio] %s", err.c_str()); set_state(err, false); sleep_ms(2000); }
        }
        CoUninitialize();
    }

    static bool open_client(const UaDev& d, bool capture, IAudioClient** cl, HANDLE ev, std::string& err) {
        IMMDeviceEnumerator* en = nullptr; IMMDevice* dev = nullptr;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en)) || !en) { err = "audio system not available"; return false; }
        HRESULT hr = en->GetDevice(d.id.c_str(), &dev);
        en->Release();
        if (FAILED(hr) || !dev) { err = "audio device not available"; return false; }
        hr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)cl);
        dev->Release();
        if (FAILED(hr) || !*cl) { err = "could not open " + d.name; return false; }
        WAVEFORMATEX wf = {};
        wf.wFormatTag = WAVE_FORMAT_IEEE_FLOAT; wf.nChannels = 2; wf.nSamplesPerSec = RATE; wf.wBitsPerSample = 32;
        wf.nBlockAlign = 8; wf.nAvgBytesPerSec = RATE * 8; wf.cbSize = 0;
        DWORD fl = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        hr = (*cl)->Initialize(AUDCLNT_SHAREMODE_SHARED, fl, 0, 0, &wf, nullptr);
        if (FAILED(hr)) { err = std::string(capture ? "microphone" : "cable") + " would not start (0x" + hex(hr) + "): " + d.name; (*cl)->Release(); *cl = nullptr; return false; }
        if (FAILED((*cl)->SetEventHandle(ev))) { err = "audio event failed"; (*cl)->Release(); *cl = nullptr; return false; }
        return true;
    }
    static std::string hex(HRESULT hr) { char b[16]; snprintf(b, sizeof b, "%08lX", (unsigned long)hr); return b; }

    // one working session with fixed devices; returns an error text, or "" when asked to stop / the setting changed
    std::string run_session(const UaDev& mic, const UaDev& out, int gen0) {
        std::string err;
        HANDLE evC = CreateEventW(nullptr, FALSE, FALSE, nullptr), evR = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        IAudioClient *cc = nullptr, *rc = nullptr;
        IAudioCaptureClient* cap = nullptr; IAudioRenderClient* ren = nullptr;
        const bool phone = mic.id == L"phone";
        PhoneFeed feed;
        int64_t t_phone = 0;
        auto cleanup = [&]() {
            feed.stop();
            if (cc) cc->Stop();
            if (rc) rc->Stop();
            if (cap) cap->Release();
            if (ren) ren->Release();
            if (cc) cc->Release();
            if (rc) rc->Release();
            CloseHandle(evC); CloseHandle(evR);
        };
        if ((!phone && !open_client(mic, true, &cc, evC, err)) || !open_client(out, false, &rc, evR, err)) { cleanup(); return err; }
        if ((!phone && FAILED(cc->GetService(__uuidof(IAudioCaptureClient), (void**)&cap))) || FAILED(rc->GetService(__uuidof(IAudioRenderClient), (void**)&ren))) { cleanup(); return "audio service not available"; }
        UINT32 rbuf = 0; rc->GetBufferSize(&rbuf);
        {   // start the cable with one buffer of silence
            BYTE* p = nullptr;
            if (SUCCEEDED(ren->GetBuffer(rbuf, &p)) && p) ren->ReleaseBuffer(rbuf, AUDCLNT_BUFFERFLAGS_SILENT);
        }
        if ((!phone && FAILED(cc->Start())) || FAILED(rc->Start())) { cleanup(); return "could not start audio"; }
        { std::lock_guard<std::mutex> l(smu_); st_.mic = mic.name; st_.out = out.name; st_.underruns = 0; st_.jumps = 0; }
        ulog("[audio] mic sync running: \"%s\" -> \"%s\"", mic.name.c_str(), out.name.c_str());
        set_state("Running", true);
        if (phone) feed.start();

        // ring of captured sound: stereo float, absolute frame index w (never wraps), time of the end of the newest packet
        const int64_t CAP = (int64_t)RATE * 8;
        std::vector<float> ring((size_t)CAP * 2, 0.0f);
        int64_t w = 0;                       // frames written so far
        int64_t tw = 0;                      // capture time (100 ns) of frame index w (= end of newest packet)
        bool have_tw = false;
        double rpos = 0.0;                   // read position (frames, fractional)
        bool started = false;                // output has begun (the pre-roll is filled)
        double dcur = 0.0; bool dinit = false;   // smoothed delay goal (ms)
        double serr = 0.0;                   // smoothed control error (s)
        double xf_old = 0.0; int xf_left = 0; const int XF = RATE / 100;   // 10 ms crossfade after a jump
        double lvl = 0.0;                    // microphone level (mean square, smoothed)
        int64_t t_prev = ua_now100(), t_log = t_prev; int jumps = 0, underruns = 0;
        double act_delay = 0.0;
        HANDLE ev[2] = { evC, evR };
        const double JUMP_S = 0.060;

        auto rd = [&](double pos, float& L, float& R) {
            int64_t i = (int64_t)std::floor(pos); double fr = pos - (double)i;
            if (i < 0 || i + 1 >= w) { int64_t j = std::max<int64_t>(0, std::min<int64_t>(i, w - 1)); size_t k = (size_t)(j % CAP) * 2; L = ring[k]; R = ring[k + 1]; if (w == 0) L = R = 0; return; }
            size_t a = (size_t)(i % CAP) * 2, b = (size_t)((i + 1) % CAP) * 2;
            L = (float)(ring[a] + (ring[b] - ring[a]) * fr); R = (float)(ring[a + 1] + (ring[b + 1] - ring[a + 1]) * fr);
        };

        while (!stop_thread_ && gen_.load() == gen0) {
            DWORD wr = WaitForMultipleObjects(2, ev, FALSE, 100);
            if (wr == WAIT_FAILED) { cleanup(); return "audio wait failed"; }
            // ---- capture: drain every waiting packet into the ring ----
            if (phone) {
                { std::lock_guard<std::mutex> l(vmu_); feed.want = g_ap_off_ok && last_video_100_ != 0 && ua_now100() - last_video_100_ < 25000000LL; }
                PhoneChunk c;
                while (feed.take(c)) {
                    const UINT32 n = (UINT32)c.pcm.size();
                    double ms = 0;
                    for (UINT32 i = 0; i < n; i++) {
                        float v = c.pcm[i] / 32768.0f;
                        size_t k = (size_t)((w + i) % CAP) * 2; ring[k] = v; ring[k + 1] = v;
                        ms += (double)v * v;
                    }
                    const int64_t ago_us = now_us() - (c.pts + g_ap_off.load());   // how long since this sound was captured
                    w += n; tw = ua_now100() - ago_us * 10 + (int64_t)n * 10000000LL / RATE; have_tw = true;
                    t_phone = ua_now100();
                    lvl = lvl * 0.9 + 0.1 * (ms / n);
                }
            }
            if (phone && have_tw && ua_now100() - t_phone > 10000000LL) {   // no sound for 1 s: start clean instead of counting up
                ulog("[audio] phone mic stopped sending, waiting for it");
                have_tw = false; started = false; dinit = false;
            }
            while (!phone) {
                UINT32 np = 0;
                HRESULT hr = cap->GetNextPacketSize(&np);
                if (hr == AUDCLNT_E_DEVICE_INVALIDATED) { cleanup(); return "microphone was unplugged"; }
                if (FAILED(hr) || np == 0) break;
                BYTE* data = nullptr; UINT32 n = 0; DWORD fl = 0; UINT64 dpos = 0, qpc = 0;
                hr = cap->GetBuffer(&data, &n, &fl, &dpos, &qpc);
                if (FAILED(hr) || !n) break;
                const float* src = (const float*)data;
                bool silent = (fl & AUDCLNT_BUFFERFLAGS_SILENT) != 0;
                double ms = 0;
                for (UINT32 i = 0; i < n; i++) {
                    float l = silent ? 0.0f : src[2 * i], r = silent ? 0.0f : src[2 * i + 1];
                    size_t k = (size_t)((w + i) % CAP) * 2; ring[k] = l; ring[k + 1] = r;
                    ms += 0.5 * ((double)l * l + (double)r * r);
                }
                int64_t t_start = (qpc && !(fl & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR)) ? (int64_t)qpc : (have_tw ? tw : ua_now100() - (int64_t)n * 10000000LL / RATE);
                if (have_tw && (fl & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY)) { /* gap: the time stamp below re-anchors the ring */ }
                w += n; tw = t_start + (int64_t)n * 10000000LL / RATE; have_tw = true;
                cap->ReleaseBuffer(n);
                lvl = lvl * 0.9 + 0.1 * (ms / n);
            }
            if (!have_tw) { if (phone) { std::lock_guard<std::mutex> l(smu_); st_.phone_ok = false; st_.delay_ms = 0; st_.level_db = -90; st_.live = feed.want; } continue; }

            // ---- render: fill whatever the cable can take, reading the ring at the controlled position ----
            UINT32 pad = 0;
            HRESULT hr = rc->GetCurrentPadding(&pad);
            if (hr == AUDCLNT_E_DEVICE_INVALIDATED) { cleanup(); return "the virtual cable was removed"; }
            if (FAILED(hr) || pad >= rbuf) continue;
            UINT32 nfree = rbuf - pad;
            int64_t now = ua_now100();
            double dt = (double)(now - t_prev) / 1e7; t_prev = now; if (dt < 0 || dt > 1) dt = 0.01;

            // goal delay: video delay + Frame Server hand-off + trim; minimum when there is no live video
            double vid; bool live; int64_t lv;
            { std::lock_guard<std::mutex> l(vmu_); vid = vid_med_; lv = last_video_100_; }
            live = lv != 0 && (now - lv) < 25000000LL;   // a frame within 2.5 s
            double fsm = fs_ms_.load();
            const double sens = 0.5 * exp_ms_.load() + 7.0;            // half exposure + half read-out: camera clock -> what the picture shows
            double goal = live ? std::max(0.0, vid + fsm - sens + trim_ms_.load()) : 0.0;
            if (!dinit) { dcur = goal; dinit = true; }
            dcur += (goal - dcur) * std::min(1.0, dt / 1.2);          // time constant ~1.2 s: follows real changes, ignores jitter
            double queued = (double)pad / RATE, age = (double)(now - tw) / 1e7;
            double tgt = std::max(0.020, dcur / 1000.0 - queued - age) * RATE;   // wanted distance (frames) between write index and read position
            double fill = (double)w - rpos;
            double err = (fill - tgt) / RATE;                          // + = too much delay

            double wmin = (double)std::max<int64_t>(0, w - CAP + RATE);   // oldest sample still intact
            double want_pos = (double)w - tgt;
            bool jump = false;
            if (!started) {
                if (want_pos < wmin || want_pos < 0) { /* pre-roll: not enough sound captured yet, play silence */ }
                else { rpos = want_pos; started = true; serr = 0; }
            } else if (std::fabs(err) > JUMP_S || rpos < wmin) {
                if (want_pos >= wmin && want_pos >= 0) jump = true;
                else started = false;                                      // fell behind far more than we hold: start over with pre-roll
            }
            if (jump) {
                xf_old = rpos; xf_left = XF; rpos = want_pos; serr = 0; jumps++;
            }
            serr += (err - serr) * 0.1;
            const double fill0 = (double)w - rpos;                     // distance behind the newest sound for the first frame written now
            double ratio = 1.0 + std::max(-0.008, std::min(0.008, 0.6 * serr));

            BYTE* p = nullptr;
            if (FAILED(ren->GetBuffer(nfree, &p)) || !p) continue;
            float* o = (float*)p;
            bool starved = false;
            for (UINT32 i = 0; i < nfree; i++) {
                float L = 0, R = 0;
                if (!started || rpos + 1 >= (double)w) { if (started) starved = true; o[2 * i] = 0; o[2 * i + 1] = 0; continue; }
                rd(rpos, L, R);
                if (xf_left > 0) {
                    float L2 = 0, R2 = 0;
                    if (xf_old + 1 < (double)w && xf_old >= wmin) rd(xf_old, L2, R2); else { L2 = L; R2 = R; }
                    float a = 1.0f - (float)xf_left / (float)XF;
                    L = L2 + (L - L2) * a; R = R2 + (R - R2) * a;
                    xf_old += ratio; xf_left--;
                }
                o[2 * i] = L; o[2 * i + 1] = R;
                rpos += ratio;
            }
            if (starved) underruns++;
            ren->ReleaseBuffer(nfree, 0);

            // real delay of the first frame written now = capture -> played into the cable
            act_delay = (age + queued + std::max(0.0, fill0) / RATE) * 1000.0;
            if (started && (now - t_log) > 5LL * 10000000) {
                t_log = now;
                ulog("[audio] delay %.0f ms (goal %.0f = video %.0f + hand-off %.1f - sensor %.0f + trim %d) | %s | underruns %d, jumps %d", act_delay, dcur, vid, fsm, sens, trim_ms_.load(), live ? "video live" : "no live video: minimum delay", underruns, jumps);
            }
            {
                std::lock_guard<std::mutex> l(smu_);
                st_.phone_ok = !phone || (ua_now100() - t_phone) < 10000000LL; st_.delay_ms = started ? act_delay : 0; st_.goal_ms = dcur; st_.video_ms = vid; st_.fs_ms = fsm; st_.live = live;
                st_.level_db = lvl > 1e-9 ? 10.0 * std::log10(lvl) : -90.0; st_.underruns = underruns; st_.jumps = jumps;
                st_.state = started ? (live ? "In sync with the video" : "No live video") : "Starting";
            }
        }
        cleanup();
        return std::string();
    }
};

static AudioSync g_audio;
