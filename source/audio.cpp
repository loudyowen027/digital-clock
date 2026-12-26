// Listens to the sound this PC is playing and turns it into bar heights for the visualizer.
// Nothing is stored: only the last fraction of a second is kept in memory, and only while the visualizer moves.
#include "app.h"
#include <objbase.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <math.h>

static const int N = 2048;  // samples per analysis, about 43 ms
static HANDLE g_thread;
static volatile LONG g_stop;
static volatile float g_level[BANDS];

template <class T> static void drop(T*& p) { if (p) { p->Release(); p = 0; } }

static void fft(float* re, float* im) {
    for (int i = 1, j = 0; i < N; i++) {
        int bit = N >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) { float t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
    }
    for (int len = 2; len <= N; len <<= 1) {
        float a = -6.2831853f / len, cr = cosf(a), ci = sinf(a);
        for (int i = 0; i < N; i += len) {
            float wr = 1, wi = 0;
            for (int k = 0; k < len / 2; k++) {
                int u = i + k, v = u + len / 2;
                float xr = re[v] * wr - im[v] * wi, xi = re[v] * wi + im[v] * wr;
                re[v] = re[u] - xr; im[v] = im[u] - xi;
                re[u] += xr; im[u] += xi;
                float t = wr * cr - wi * ci;
                wi = wr * ci + wi * cr; wr = t;
            }
        }
    }
}

struct Analyser {
    float ring[N] = {}, window[N], re[N], im[N], top = -40;
    int at = 0;
    Analyser() { for (int i = 0; i < N; i++) window[i] = .5f - .5f * cosf(6.2831853f * i / (N - 1)); }
    void run(float rate, float dt) {
        float peak = 0, db[BANDS], best = -200;
        for (int i = 0; i < N; i++) { float v = ring[(at + i) % N]; peak = fmaxf(peak, fabsf(v)); re[i] = v * window[i]; im[i] = 0; }
        if (peak < 1e-5f) { for (auto& l : g_level) l = 0; return; }
        fft(re, im);
        for (int b = 0; b < BANDS; b++) {  // 45 Hz to 14 kHz, evenly spaced to the ear
            float f0 = 45 * powf(311, (float)b / BANDS), f1 = 45 * powf(311, (b + 1.f) / BANDS);
            float k0 = f0 * N / rate, k1 = f1 * N / rate, m = 0;
            auto mag = [&](int i) { return i < N / 2 ? sqrtf(re[i] * re[i] + im[i] * im[i]) : 0.f; };
            if (k1 - k0 < 1) { float c = (k0 + k1) / 2; int i = (int)c; m = mag(i) + (mag(i + 1) - mag(i)) * (c - i); }
            else for (int i = (int)k0; i < (int)k1 + 1; i++) m = fmaxf(m, mag(i));
            db[b] = 20 * log10f(m * 4 / N + 1e-9f) + 3 * log2f(sqrtf(f0 * f1) / 1000);  // high tones are naturally weaker
            best = fmaxf(best, db[b]);
        }
        top = fmaxf(best, fmaxf(-70, top - 5 * dt));  // follows the loudness, so quiet music moves as well
        for (int b = 0; b < BANDS; b++) {
            float v = (db[b] - top + 36) / 36;
            g_level[b] = v <= 0 ? 0 : v * sqrtf(v);
        }
    }
};

static DWORD WINAPI worker(void*) {
    SYS("ole32.dll", CoInitializeEx)(0, COINIT_MULTITHREADED);
    auto create = SYS("ole32.dll", CoCreateInstance);
    auto release = SYS("ole32.dll", CoTaskMemFree);
    IMMDeviceEnumerator* en = 0;
    if (create) create(__uuidof(MMDeviceEnumerator), 0, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en);
    Analyser* an = new Analyser();
    while (en && !g_stop) {  // one round per output device
        IMMDevice* dev = 0; IAudioClient* cl = 0; IAudioCaptureClient* cap = 0; WAVEFORMATEX* wf = 0; LPWSTR id = 0;
        bool ok = SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) && SUCCEEDED(dev->GetId(&id)) &&
                  SUCCEEDED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, 0, (void**)&cl)) && SUCCEEDED(cl->GetMixFormat(&wf)) && wf->wBitsPerSample == 32 &&
                  SUCCEEDED(cl->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 2000000, 0, wf, 0)) &&
                  SUCCEEDED(cl->GetService(__uuidof(IAudioCaptureClient), (void**)&cap)) && SUCCEEDED(cl->Start());
        ULONGLONG heard = GetTickCount64(), ran = heard, checked = heard;
        while (ok && !g_stop) {
            Sleep(15);
            UINT32 n = 0;
            while (SUCCEEDED(cap->GetNextPacketSize(&n)) && n) {
                BYTE* d = 0; DWORD fl = 0; UINT32 got = 0;
                if (FAILED(cap->GetBuffer(&d, &got, &fl, 0, 0))) break;
                const float* s = (const float*)d;
                for (UINT32 i = 0; i < got; i++, s += wf->nChannels) {
                    float v = fl & AUDCLNT_BUFFERFLAGS_SILENT ? 0 : wf->nChannels > 1 ? (s[0] + s[1]) / 2 : s[0];
                    an->ring[an->at] = v; an->at = (an->at + 1) % N;
                }
                cap->ReleaseBuffer(got);
                heard = GetTickCount64();
            }
            ULONGLONG now = GetTickCount64();
            if (now - heard > 150) for (auto& v : an->ring) v = 0;  // Windows sends nothing at all during silence
            if (now - ran >= 28) { an->run((float)wf->nSamplesPerSec, (now - ran) / 1000.f); ran = now; }
            if (now - checked > 2000) {  // headphones plugged in, or another output chosen?
                checked = now;
                IMMDevice* d2 = 0; LPWSTR i2 = 0; UINT32 pad;
                ok = SUCCEEDED(cl->GetCurrentPadding(&pad)) && SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eConsole, &d2)) && SUCCEEDED(d2->GetId(&i2)) && !lstrcmpW(id, i2);
                if (i2) release(i2);
                drop(d2);
            }
        }
        if (cl) cl->Stop();
        drop(cap); drop(cl); drop(dev);
        if (wf) release(wf);
        if (id) release(id);
        for (auto& l : g_level) l = 0;
        for (int i = 0; i < 20 && !g_stop; i++) Sleep(25);  // then try again with the current device
    }
    delete an;
    drop(en);
    SYS("ole32.dll", CoUninitialize)();
    return 0;
}

void audioStart() {
    if (g_thread) return;
    g_stop = 0;
    g_thread = CreateThread(0, 0, worker, 0, 0, 0);
}

void audioStop() {
    if (!g_thread) return;
    InterlockedExchange(&g_stop, 1);
    WaitForSingleObject(g_thread, 2000);
    CloseHandle(g_thread);
    g_thread = 0;
    for (auto& l : g_level) l = 0;
}

void audioLevels(float* out) { for (int i = 0; i < BANDS; i++) out[i] = g_level[i]; }
