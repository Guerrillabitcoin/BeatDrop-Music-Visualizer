// milkilla_fx.h — efectos VJ en directo para VisualizadorDrop (fork BeatDrop, BSD-3-Clause).
// El panel Milkilla escribe 18 valores 0..1 (+4 del reloj musical desde t100) (los strips de las paginas Color / Geometria / FX del Maschine Jam) en
//   Local\MilkillaBeatDropFx   (deck 1)   o   Local\MilkillaBeatDropFx2   (deck 2)
// Escritor C#: MilkillaDropVJ-bars\Services\BeatDropFxChannel.cs
//
// Se aplican sobre la imagen FINAL de cualquier preset (pase composite):
//  - Geometria por vertice del pase composite (no toca shaders, funciona con todos los presets):
//    zoom, rotar, giro continuo, desplazar X/Y, temblor al bajo, espejo, ondas, ojo de pez.
//  - Color / caleidoscopio / pixelar inyectados en el shader composite (si un preset no compila con ellos,
//    se compila sin ellos y ese preset solo tiene la parte geometrica).
#pragma once
#include <windows.h>
#include <stdint.h>
#include <cstring>
#include <cmath>
#include <cwchar>
#include "milkilla_log.h"

#pragma pack(push, 1)
struct MilkillaFxV1 {
    uint32_t magic;          // 0   'MKFX' = 0x4D4B4658
    uint32_t version;        // 4   1
    volatile uint32_t seq;   // 8   seqlock: impar = escribiendo
    uint32_t flags;          // 12  bit0 = enabled
    uint32_t writerPid;      // 16
    uint32_t readerPid;      // 20  el visualizador escribe su PID
    uint64_t writerTickMs;   // 24
    uint64_t readerTickMs;   // 32  el visualizador escribe GetTickCount64() cada frame
    float v[24];             // 40  valores 0..1 (ver MilkillaFxIndex)
    uint64_t clockQpc;       // 136 t100: instante (QueryPerformanceCounter) de la fase del reloj del panel
    uint8_t pad[112];        // 144
};
#pragma pack(pop)
static_assert(sizeof(MilkillaFxV1) == 256, "MilkillaFxV1 debe medir 256 bytes");

enum MilkillaFxIndex {
    MKFX_BRIGHT = 0, MKFX_CONTRAST, MKFX_SAT, MKFX_HUE, MKFX_INVERT, MKFX_MASTER,      // pagina Color (A / E)
    MKFX_ZOOM, MKFX_ROTATE, MKFX_SPIN, MKFX_KALEIDO, MKFX_MIRROR, MKFX_PIXEL,          // pagina Geometria (C / G)
    MKFX_STROBE, MKFX_SHAKE, MKFX_POSX, MKFX_POSY, MKFX_WAVE, MKFX_BULGE,              // pagina FX (D / H)
    // t100: reloj musical del panel (strobe a tempo). Paneles antiguos dejan esto a 0 = sin cambios.
    MKFX_SYNC,      // 18  1 = el strobe sigue el reloj del panel
    MKFX_BARPHASE,  // 19  fase dentro del compas (0..1) en el instante clockQpc
    MKFX_BPM,       // 20  BPM / 300
    MKFX_DIV,       // 21  division / 8: 0 negra, 1 corchea, 2 semicorchea, 3 blanca, 4 solo el 1
    MKFX_COUNT
};

// Valores crudos neutros (sin efecto).
static const float kMilkillaFxNeutral[MKFX_COUNT] = {
    0.5f, 0.5f, 0.5f, 0.0f, 0.0f, 1.0f,
    0.5f, 0.5f, 0.5f, 0.0f, 0.0f, 0.0f,
    0.0f, 0.0f, 0.5f, 0.5f, 0.0f, 0.5f,
    0.0f, 0.0f, 0.0f, 0.0f
};

struct MilkillaFxRaw {
    float v[MKFX_COUNT];
    bool connected = false;
    uint64_t clockQpc = 0;   // t100
    MilkillaFxRaw() { memcpy(v, kMilkillaFxNeutral, sizeof(v)); }
};

class MilkillaFxReader {
public:
    MilkillaFxRaw Poll(HWND hwnd = NULL) {
        MilkillaFxRaw out;
        UpdateDeck(hwnd);
        if (!m_view && !TryOpen()) return out;

        MilkillaFxV1 snap{};
        bool ok = false;
        for (int i = 0; i < 8 && !ok; ++i) {
            uint32_t s1 = m_view->seq;
            if (s1 & 1) continue;
            MemoryBarrier();
            memcpy(&snap, (const void*)m_view, sizeof(snap));
            MemoryBarrier();
            ok = (s1 == m_view->seq);
        }
        if (!ok || snap.magic != 0x4D4B4658u || snap.version != 1u || !(snap.flags & 1u))
            return out;
        if (snap.writerPid) {
            HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, snap.writerPid);
            if (!h) return out;
            DWORD w = WaitForSingleObject(h, 0);
            CloseHandle(h);
            if (w == WAIT_OBJECT_0) return out; // panel cerrado -> sin efectos
        }
        for (int i = 0; i < MKFX_COUNT; ++i) {
            float x = snap.v[i];
            if (!(x == x)) x = kMilkillaFxNeutral[i];
            out.v[i] = x < 0.f ? 0.f : (x > 1.f ? 1.f : x);
        }
        out.clockQpc = snap.clockQpc;
        out.connected = true;
        m_view->readerPid = GetCurrentProcessId();
        m_view->readerTickMs = GetTickCount64();
        return out;
    }

    ~MilkillaFxReader() { Close(); }

private:
    HANDLE m_map = NULL;
    MilkillaFxV1* m_view = NULL;
    int m_deck = 0;
    ULONGLONG m_lastDeckCheck = 0;
    ULONGLONG m_lastTry = 0;

    void Close() {
        if (m_view) UnmapViewOfFile((LPCVOID)m_view);
        if (m_map) CloseHandle(m_map);
        m_view = NULL;
        m_map = NULL;
    }

    static int DeckFromTitle(HWND hwnd) {
        if (!hwnd) return 0;
        wchar_t t[256] = {0};
        GetWindowTextW(hwnd, t, 255);
        if (wcsstr(t, L"Milkilla2")) return 2;
        if (wcsstr(t, L"Milkilla1")) return 1;
        return 0;
    }

    static int DeckFromEnv() {
        wchar_t buf[8] = {0};
        DWORD n = GetEnvironmentVariableW(L"MILKILLA_DECK", buf, 8);
        return (n > 0 && n < 8 && buf[0] == L'2') ? 2 : 1;
    }

    void UpdateDeck(HWND hwnd) {
        ULONGLONG now = GetTickCount64();
        if (m_deck != 0 && now - m_lastDeckCheck < 1000) return;
        m_lastDeckCheck = now;
        int d = DeckFromTitle(hwnd);
        if (d == 0) d = (m_deck != 0) ? m_deck : DeckFromEnv();
        if (d != m_deck) {
            Close();
            MilkillaLog::Write(L"canal de efectos: deck %d (antes %d)", d, m_deck);
            m_deck = d;
            m_lastTry = 0;
        }
    }

    bool TryOpen() {
        ULONGLONG now = GetTickCount64();
        if (now - m_lastTry < 1000) return false;
        m_lastTry = now;
        m_map = OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE,
            m_deck == 2 ? L"Local\\MilkillaBeatDropFx2" : L"Local\\MilkillaBeatDropFx");
        if (!m_map) return false;
        m_view = (MilkillaFxV1*)MapViewOfFile(m_map, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, sizeof(MilkillaFxV1));
        if (!m_view) { CloseHandle(m_map); m_map = NULL; return false; }
        return true;
    }
};

// Estado calculado una vez por frame a partir de los valores crudos.
struct MilkillaFxState {
    // geometria (por vertice)
    float zoom = 1.f;        // 0.25 .. 4
    float angle = 0.f;       // radianes (rotar + giro acumulado)
    float offX = 0.f, offY = 0.f;   // en fraccion de pantalla (incluye temblor)
    int   mirror = 0;        // 0 off, 1 X, 2 Y, 3 X+Y
    float wave = 0.f;        // amplitud de ondas
    float waveTime = 0.f;
    float bulge = 0.f;       // -1 .. 1 (ojo de pez / pellizco)
    // shader
    float kaleidoN = 0.f;    // 0 = off, 2..12
    float pixelCells = 0.f;  // 0 = off; celdas en el eje corto
    float bright = 0.f, contrast = 1.f, sat = 1.f, invert = 0.f, flash = 0.f, dimmer = 1.f;
    float hue[3][4] = { {1,0,0,0}, {0,1,0,0}, {0,0,1,0} };
    bool  geomActive = false;
};

class MilkillaFxEngine {
public:
    // dt: segundos desde el frame anterior. bass: nivel relativo de graves (1 = medio).
    const MilkillaFxState& Update(const MilkillaFxRaw& r, float dt, float bass) {
        if (dt < 0.f || dt > 0.5f) dt = 0.f;
        const float* v = r.v;
        MilkillaFxState& s = m_state;

        // --- Color ---
        s.bright = (v[MKFX_BRIGHT] - 0.5f) * 1.0f;                       // -0.5 .. +0.5
        s.contrast = powf(2.f, (v[MKFX_CONTRAST] - 0.5f) * 3.f);          // 0.35 .. 2.8
        s.sat = v[MKFX_SAT] * 2.f;                                        // 0 .. 2
        s.invert = v[MKFX_INVERT];
        s.dimmer = v[MKFX_MASTER];
        SetHue(v[MKFX_HUE]);

        // --- Geometria ---
        s.zoom = powf(2.f, (v[MKFX_ZOOM] - 0.5f) * 4.f);                 // 0.25 .. 4
        float spin = (v[MKFX_SPIN] - 0.5f) * 2.f;                         // -1 .. 1
        if (fabsf(spin) < 0.04f) spin = 0.f;                              // zona muerta en el centro
        m_spinAngle += spin * spin * (spin < 0 ? -1.f : 1.f) * 6.2831853f * 1.5f * dt; // hasta 1.5 vueltas/s
        if (m_spinAngle > 62.831853f || m_spinAngle < -62.831853f) m_spinAngle = fmodf(m_spinAngle, 6.2831853f);
        s.angle = (v[MKFX_ROTATE] - 0.5f) * 6.2831853f + m_spinAngle;
        s.kaleidoN = v[MKFX_KALEIDO] < 0.05f ? 0.f : floorf(2.f + v[MKFX_KALEIDO] * 10.f + 0.5f);
        int m = (int)(v[MKFX_MIRROR] * 4.f);
        s.mirror = m < 0 ? 0 : (m > 3 ? 3 : m);
        s.pixelCells = v[MKFX_PIXEL] < 0.02f ? 0.f : 260.f * powf(12.f / 260.f, v[MKFX_PIXEL]);

        // --- FX ---
        // Strobe: zona muerta al principio del strip (rozarlo no lo enciende), destello mas suave y corto.
        float strobe = v[MKFX_STROBE];
        float synced = -1.f;
        if (strobe >= 0.10f && v[MKFX_SYNC] > 0.5f) synced = SyncedFlash(r, (strobe - 0.10f) / 0.90f);
        if (strobe < 0.10f) { s.flash = 0.f; m_strobePhase = 0.f; }
        else if (synced >= 0.f) { s.flash = synced; }
        else {
            // t100b: mas suave. Curva al cuadrado (la primera mitad del strip es sutil), 1..8 Hz,
            // y cada destello cae en rampa en vez de ser un bloque cuadrado.
            float k = (strobe - 0.10f) / 0.90f;                           // 0..1
            float hz = 1.f * powf(8.f, k);                                // 1 .. 8 Hz
            m_strobePhase = fmodf(m_strobePhase + hz * dt, 1.f);
            float peak = StrobePeak(k);
            float d = 1.f - m_strobePhase / 0.22f;                        // cae en el 22 % del ciclo
            s.flash = d > 0.f ? peak * d : 0.f;
        }
        float shake = v[MKFX_SHAKE];
        float kick = bass - 1.f; if (kick < 0.f) kick = 0.f; if (kick > 2.f) kick = 2.f;
        float amp = shake * 0.06f * (0.25f + kick);
        float jx = (float)(Rand() * 2.0 - 1.0) * amp, jy = (float)(Rand() * 2.0 - 1.0) * amp;
        s.offX = (v[MKFX_POSX] - 0.5f) + jx;
        s.offY = (v[MKFX_POSY] - 0.5f) + jy;
        s.wave = v[MKFX_WAVE] * 0.06f;
        m_waveTime += dt * (1.f + 3.f * v[MKFX_WAVE]);
        s.waveTime = m_waveTime;
        s.bulge = (v[MKFX_BULGE] - 0.5f) * 2.f;
        if (fabsf(s.bulge) < 0.03f) s.bulge = 0.f;

        s.geomActive = fabsf(s.zoom - 1.f) > 1e-3f || fabsf(s.angle) > 1e-4f || fabsf(s.offX) > 1e-4f ||
                       fabsf(s.offY) > 1e-4f || s.mirror != 0 || s.wave > 1e-4f || s.bulge != 0.f;
        return s;
    }

    const MilkillaFxState& State() const { return m_state; }

    // t100b: intensidad del destello segun el strip (0..1): 0.08 .. 0.45 con curva al cuadrado.
    static float StrobePeak(float k) {
        if (k < 0.f) k = 0.f; if (k > 1.f) k = 1.f;
        return 0.08f + 0.37f * k * k;
    }

    // t100: destello a tempo. El panel publica la fase del compas medida en el instante clockQpc y el BPM;
    // aqui se extrapola con el mismo reloj (QueryPerformanceCounter es comun a todos los procesos).
    // Devuelve -1 si el reloj no es valido (se usa entonces el strobe libre de siempre).
    static float SyncedFlash(const MilkillaFxRaw& r, float k) {
        const float* v = r.v;
        float bpm = v[MKFX_BPM] * 300.f;
        if (bpm < 40.f || bpm > 260.f || r.clockQpc == 0) return -1.f;
        LARGE_INTEGER now, freq;
        if (!QueryPerformanceCounter(&now) || !QueryPerformanceFrequency(&freq) || freq.QuadPart <= 0) return -1.f;
        double dt = (double)((int64_t)now.QuadPart - (int64_t)r.clockQpc) / (double)freq.QuadPart;
        if (dt < -0.5 || dt > 2.0) return -1.f;   // panel parado o reloj viejo
        double barSec = 240.0 / bpm;
        double barPhase = v[MKFX_BARPHASE] + dt / barSec;
        barPhase -= floor(barPhase);
        int div = (int)floorf(v[MKFX_DIV] * 8.f + 0.5f);
        double pulses = div == 1 ? 8.0 : div == 2 ? 16.0 : div == 3 ? 2.0 : div == 4 ? 1.0 : 4.0;
        double p = barPhase * pulses;
        p -= floor(p);
        double pulseSec = barSec / pulses;
        double t = p * pulseSec;                               // segundos desde el ultimo golpe
        double tau = pulseSec * 0.22; if (tau > 0.06) tau = 0.06; if (tau < 0.012) tau = 0.012;
        if (t > tau * 4.0) return 0.f;
        return StrobePeak(k) * (float)exp(-t / tau);
    }

    // Transforma una coordenada de textura (u,v en 0..1) del pase composite. w,h = tamano de la ventana.
    static void TransformUV(const MilkillaFxState& s, float& u, float& v, float w, float h) {
        if (!s.geomActive) return;
        // espejo en coordenadas de pantalla (la malla tiene una columna/fila de vertices justo en 0.5)
        if (s.mirror & 1) u = 0.5f - fabsf(u - 0.5f);
        if (s.mirror & 2) v = 0.5f - fabsf(v - 0.5f);
        // a pixeles centrados
        float x = (u - 0.5f) * w, y = (v - 0.5f) * h;
        float half = 0.5f * (w < h ? w : h);
        // ojo de pez / pellizco
        if (s.bulge != 0.f && half > 0.f) {
            float rr = sqrtf(x * x + y * y) / half;
            float k = 1.f - s.bulge * 0.45f * (1.f - (rr > 1.5f ? 1.5f : rr) / 1.5f);
            x *= k; y *= k;
        }
        // ondas
        if (s.wave > 0.f) {
            x += s.wave * w * sinf(v * 9.42478f + s.waveTime * 2.1f);
            y += s.wave * h * sinf(u * 7.85398f + s.waveTime * 1.7f);
        }
        // zoom + rotacion
        float c = cosf(s.angle), sn = sinf(s.angle);
        float xr = (x * c - y * sn) / s.zoom;
        float yr = (x * sn + y * c) / s.zoom;
        u = Fold(xr / w + 0.5f - s.offX);
        v = Fold(yr / h + 0.5f - s.offY);
    }

    // t100b: al desplazar / alejar / rotar, lo que queda fuera de la imagen se ve en espejo
    // (antes podia salir blanco o con cortes segun el preset).
    static float Fold(float t) {
        float m = fmodf(t, 2.f);
        if (m < 0.f) m += 2.f;
        return m > 1.f ? 2.f - m : m;
    }

private:
    MilkillaFxState m_state;
    float m_spinAngle = 0.f;
    float m_strobePhase = 0.f;
    float m_waveTime = 0.f;
    uint32_t m_rng = 0x9E3779B9u;

    double Rand() {
        m_rng ^= m_rng << 13; m_rng ^= m_rng >> 17; m_rng ^= m_rng << 5;
        return (m_rng & 0xFFFFFF) / 16777216.0;
    }

    // Matriz de rotacion de tono (alrededor del eje gris), t = vueltas 0..1
    void SetHue(float t) {
        float a = t * 6.2831853f;
        float c = cosf(a), s = sinf(a);
        const float k = 0.57735026f, kk = 1.f / 3.f;
        float (*m)[4] = m_state.hue;
        m[0][0] = c + (1 - c) * kk;      m[0][1] = kk * (1 - c) - k * s; m[0][2] = kk * (1 - c) + k * s; m[0][3] = 0;
        m[1][0] = kk * (1 - c) + k * s;  m[1][1] = c + kk * (1 - c);     m[1][2] = kk * (1 - c) - k * s; m[1][3] = 0;
        m[2][0] = kk * (1 - c) - k * s;  m[2][1] = kk * (1 - c) + k * s; m[2][2] = c + kk * (1 - c);     m[2][3] = 0;
    }
};

// ---- Codigo HLSL que se inyecta en el shader composite ----
// Constantes: _mk_c0 = (caleido N, celdas pixel, aspecto x, aspecto y)
//             _mk_c1 = (brillo, contraste, saturacion, invertir)
//             _mk_c2/_mk_c3/_mk_c4 = filas de la matriz de tono
//             _mk_c5 = (flash, master, 0, 0)   flash = subida de brillo (no blanco)
static const char kMilkillaFxCompDecl[] =
    "float4 _mk_c0;\n"
    "float4 _mk_c1;\n"
    "float4 _mk_c2;\n"
    "float4 _mk_c3;\n"
    "float4 _mk_c4;\n"
    "float4 _mk_c5;\n";

// Va justo despues de "float3 ret = 0;" (antes del codigo del preset): transforma uv.
static const char kMilkillaFxCompFirst[] =
    "    {\n"
    "        float2 _mkp = _uv.xy;\n"
    "        float2 _mkcell = max(_mk_c0.y, 1) * _mk_c0.zw;\n"
    "        _mkp = (_mk_c0.y > 0) ? (floor(_mkp * _mkcell) + 0.5) / _mkcell : _mkp;\n"
    "        float2 _mkd = (_mkp - 0.5) * _mk_c0.zw;\n"
    "        float _mkr = length(_mkd);\n"
    "        float _mks = 6.2831853 / max(_mk_c0.x, 1);\n"
    "        float _mka = abs(fmod(atan2(_mkd.y, _mkd.x) + 62.831853, _mks) - 0.5 * _mks);\n"
    "        float2 _mkk = float2(cos(_mka), sin(_mka)) * _mkr / _mk_c0.zw + 0.5;\n"
    "        _uv.xy = (_mk_c0.x > 1.5) ? _mkk : _mkp;\n"
    "    }\n";

// Va justo antes de "_return_value = ...": color sobre ret.
static const char kMilkillaFxCompLast[] =
    "    {\n"
    "        float3 _mkc = (ret - 0.5) * _mk_c1.y + 0.5 + _mk_c1.x;\n"
    "        _mkc = lerp(dot(_mkc, float3(0.299, 0.587, 0.114)).xxx, _mkc, _mk_c1.z);\n"
    "        _mkc = float3(dot(_mkc, _mk_c2.xyz), dot(_mkc, _mk_c3.xyz), dot(_mkc, _mk_c4.xyz));\n"
    "        _mkc = lerp(_mkc, 1 - _mkc, _mk_c1.w);\n"
    "        ret = (_mkc * (1.0 + 1.6 * _mk_c5.x) + 0.12 * _mk_c5.x) * _mk_c5.y;\n"
    "    }\n";
