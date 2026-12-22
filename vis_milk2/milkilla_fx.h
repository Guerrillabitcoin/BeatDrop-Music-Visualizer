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
    float v2[24];            // 144 indices 24..47 (v[22..23] + v2 = banco 2); solo valen si flags bit1 = 1
    uint8_t pad[16];         // 240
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
    // Banco 2 (flechas de pagina del Jam). Paneles antiguos no los mandan (flags bit1 = 0) -> neutros.
    MKFX_SENS_BASS, MKFX_SENS_MID, MKFX_SENS_TREB, MKFX_SENS_GAIN, MKFX_SENS_SMOOTH, MKFX_SENS_PUNCH, // 22 Sensibilidad
    MKFX_GLOW, MKFX_RGB, MKFX_GRAIN, MKFX_VIGNETTE, MKFX_SCAN, MKFX_POSTER,                         // 28 Textura
    MKFX_TRAIL, MKFX_TUNNEL, MKFX_SWIRL, MKFX_DRIFTX, MKFX_DRIFTY, MKFX_WARPADD,                   // 34 Movimiento
    MKFX_TINT_HUE, MKFX_TINT_AMT, MKFX_GAMMA, MKFX_TEMP, MKFX_SOLAR, MKFX_CRUSH,                   // 40 Ambiente
    MKFX_COUNT
};

// Valores crudos neutros (sin efecto).
static const float kMilkillaFxNeutral[MKFX_COUNT] = {
    0.5f, 0.5f, 0.5f, 0.0f, 0.0f, 1.0f,
    0.5f, 0.5f, 0.5f, 0.0f, 0.0f, 0.0f,
    0.0f, 0.0f, 0.5f, 0.5f, 0.0f, 0.5f,
    0.0f, 0.0f, 0.0f, 0.0f,
    0.5f, 0.5f, 0.5f, 0.5f, 0.0f, 0.5f,   // Sensibilidad
    0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,   // Textura
    0.0f, 0.5f, 0.5f, 0.5f, 0.5f, 0.0f,   // Movimiento
    0.0f, 0.0f, 0.5f, 0.5f, 0.0f, 0.0f    // Ambiente
};
static_assert(sizeof(kMilkillaFxNeutral) / sizeof(float) == MKFX_COUNT, "neutros incompletos");

struct MilkillaFxRaw {
    float v[MKFX_COUNT];
    bool connected = false;
    bool straighten = false; // t116: flags bit2 = el panel pide enderezar el giro acumulado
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
        const bool bank2 = (snap.flags & 2u) != 0;
        for (int i = 0; i < MKFX_COUNT; ++i) {
            // 0..21 = banco 1 + reloj (siempre); 22.. = banco 2, solo si el panel lo manda (flags bit1)
            float x = i < MKFX_SENS_BASS ? snap.v[i]
                    : !bank2 ? kMilkillaFxNeutral[i]
                    : (i < 24 ? snap.v[i] : snap.v2[i - 24]);
            if (!(x == x)) x = kMilkillaFxNeutral[i];
            out.v[i] = x < 0.f ? 0.f : (x > 1.f ? 1.f : x);
        }
        out.clockQpc = snap.clockQpc;
        out.straighten = (snap.flags & 4u) != 0;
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
    // banco 2: sensibilidad (se aplica a bass/mid/treb del motor)
    float sensGain[3] = { 1.f, 1.f, 1.f };   // por banda, ya multiplicado por la ganancia general
    float sensSmooth = 0.f;                   // 0 = sin suavizado .. 1 = muy suave
    float sensPunch = 1.f;                    // exponente: <1 aplana, >1 da mas pegada
    // banco 2: textura (composite) -> _mk_c6 (glow, rgb, grano, vineta), _mk_c7 (lineas, posterizar)
    float glow = 0.f, rgb = 0.f, grain = 0.f, vignette = 0.f, scan = 0.f, poster = 0.f;
    // banco 2: ambiente (composite) -> _mk_c8 (tinte rgb, cantidad), _mk_c9 (gamma, temperatura, solarizar, negros)
    float tint[3] = { 1.f, 1.f, 1.f };
    float tintAmt = 0.f, gamma = 1.f, temp = 0.f, solar = 0.f, crush = 0.f;
    // banco 2: movimiento (malla de warp + estela en el warp shader -> _mk_w0)
    float trail = 0.f;                        // 0 .. 0.985: cuanto de la imagen anterior se conserva
    float tunnel = 0.f, swirl = 0.f, driftX = 0.f, driftY = 0.f, warpAdd = 0.f;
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
        // t116: con el giro parado y el panel pidiendo reset, volver suave a la vuelta entera mas cercana (imagen recta)
        if (r.straighten && spin == 0.f && m_spinAngle != 0.f) {
            float a = fmodf(m_spinAngle, 6.2831853f);
            if (a > 3.1415927f) a -= 6.2831853f; else if (a < -3.1415927f) a += 6.2831853f;
            a *= expf(-5.f * dt);
            m_spinAngle = fabsf(a) < 1e-3f ? 0.f : a;
        }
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

        // --- Banco 2: Sensibilidad ---
        {
            float g = SensGain(v[MKFX_SENS_GAIN]);
            s.sensGain[0] = SensGain(v[MKFX_SENS_BASS]) * g;
            s.sensGain[1] = SensGain(v[MKFX_SENS_MID]) * g;
            s.sensGain[2] = SensGain(v[MKFX_SENS_TREB]) * g;
            s.sensSmooth = v[MKFX_SENS_SMOOTH];
            s.sensPunch = powf(2.f, (v[MKFX_SENS_PUNCH] - 0.5f) * 2.f);      // 0.5 .. 2
            if (fabsf(s.sensPunch - 1.f) < 0.03f) s.sensPunch = 1.f;
        }
        // --- Banco 2: Textura ---
        s.glow = v[MKFX_GLOW];
        s.rgb = v[MKFX_RGB];
        s.grain = v[MKFX_GRAIN];
        s.vignette = v[MKFX_VIGNETTE];
        s.scan = v[MKFX_SCAN];
        s.poster = v[MKFX_POSTER];
        // --- Banco 2: Movimiento ---
        s.trail = v[MKFX_TRAIL] < 0.02f ? 0.f : 0.80f + 0.185f * v[MKFX_TRAIL];   // 0.80 .. 0.985
        s.tunnel = Centered(v[MKFX_TUNNEL]) * 0.08f;     // +-8 % de zoom por frame
        s.swirl = Centered(v[MKFX_SWIRL]) * 0.08f;       // +-0.08 rad por frame
        s.driftX = Centered(v[MKFX_DRIFTX]) * 0.03f;
        s.driftY = Centered(v[MKFX_DRIFTY]) * 0.03f;
        s.warpAdd = v[MKFX_WARPADD] * 3.f;
        // --- Banco 2: Ambiente ---
        {
            float a = v[MKFX_TINT_HUE] * 6.2831853f;     // tono del tinte (rueda de color)
            s.tint[0] = 0.5f + 0.5f * cosf(a);
            s.tint[1] = 0.5f + 0.5f * cosf(a - 2.0943951f);
            s.tint[2] = 0.5f + 0.5f * cosf(a + 2.0943951f);
            s.tintAmt = v[MKFX_TINT_AMT];
            s.gamma = powf(2.f, (v[MKFX_GAMMA] - 0.5f) * 2.f);           // 0.5 .. 2 (mas = mas oscuro)
            if (fabsf(s.gamma - 1.f) < 0.03f) s.gamma = 1.f;
            s.temp = Centered(v[MKFX_TEMP]) * 0.35f;                     // - frio .. + calido
            s.solar = v[MKFX_SOLAR];
            s.crush = v[MKFX_CRUSH] * 0.4f;                              // negros mas negros
        }

        s.geomActive = fabsf(s.zoom - 1.f) > 1e-3f || fabsf(s.angle) > 1e-4f || fabsf(s.offX) > 1e-4f ||
                       fabsf(s.offY) > 1e-4f || s.mirror != 0 || s.wave > 1e-4f || s.bulge != 0.f;
        return s;
    }

    const MilkillaFxState& State() const { return m_state; }

    // Banco 2: 0..1 con centro 0.5 = neutro -> -1..1, con zona muerta en el centro.
    static float Centered(float x) {
        float c = (x - 0.5f) * 2.f;
        return fabsf(c) < 0.04f ? 0.f : c;
    }

    // Banco 2: ganancia de una banda. 0 = casi muda (0.05), 0.5 = normal (1), 1 = x2.5.
    static float SensGain(float x) {
        if (x < 0.f) x = 0.f; if (x > 1.f) x = 1.f;
        if (fabsf(x - 0.5f) < 0.02f) return 1.f;
        return x < 0.5f ? 0.05f + 0.95f * (x / 0.5f) : 1.f + 1.5f * ((x - 0.5f) / 0.5f);
    }

    // Banco 2: aplica la sensibilidad a los niveles de graves/medios/agudos (imm = instantaneos, avg = suavizados).
    // fps para que el suavizado no dependa de los frames por segundo.
    void ApplySensitivity(float imm[3], float avg[3], float fps) {
        const MilkillaFxState& s = m_state;
        float k = 1.f;
        if (s.sensSmooth > 0.01f) {
            // constante de tiempo 0 .. 0.6 s
            float tau = 0.6f * s.sensSmooth * s.sensSmooth;
            float dt = fps > 1.f ? 1.f / fps : 1.f / 60.f;
            k = 1.f - expf(-dt / (tau > 1e-4f ? tau : 1e-4f));
        }
        for (int i = 0; i < 3; ++i) {
            float g = s.sensGain[i];
            float x = imm[i] < 0.f ? 0.f : imm[i];
            float a = avg[i] < 0.f ? 0.f : avg[i];
            if (s.sensPunch != 1.f) { x = powf(x, s.sensPunch); a = powf(a, s.sensPunch); }
            x *= g; a *= g;
            if (!m_sensInit) m_sensImm[i] = x;
            m_sensImm[i] += (x - m_sensImm[i]) * k;
            imm[i] = m_sensImm[i];
            avg[i] = a;
        }
        m_sensInit = true;
    }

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
    // t132: affineInShader = zoom, rotar, giro y desplazar los hace el shader DESPUES del caleidoscopio (ver kMilkillaFxCompFirstK).
    // Asi el dibujo del caleidoscopio se queda siempre en el centro de la pantalla y lo que se mueve es lo de dentro.
    static void TransformUV(const MilkillaFxState& s, float& u, float& v, float w, float h, bool affineInShader = false) {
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
            // t132: el centro no se mueve con las ondas (crecen hasta un cuarto de pantalla del centro)
            float k = half > 0.f ? 2.f * sqrtf(x * x + y * y) / half : 1.f;
            if (k > 1.f) k = 1.f;
            x += k * s.wave * w * sinf(v * 9.42478f + s.waveTime * 2.1f);
            y += k * s.wave * h * sinf(u * 7.85398f + s.waveTime * 1.7f);
        }
        if (affineInShader) {
            u = x / w + 0.5f;
            v = y / h + 0.5f;
            return;
        }
        // zoom + rotacion
        float c = cosf(s.angle), sn = sinf(s.angle);
        float xr = (x * c - y * sn) / s.zoom;
        float yr = (x * sn + y * c) / s.zoom;
        u = Fold(xr / w + 0.5f - s.offX);
        v = Fold(yr / h + 0.5f - s.offY);
    }

    // ---- Zoom real: acercarse ANTES de dibujar ----
    // Al ampliar, el composite estira una imagen ya dibujada y salen escalones. Si el warp del preset dibuja la
    // escena entera desde uv (sin leer la imagen anterior), el warp puede dibujar solo la zona visible a resolucion
    // completa. La ampliacion se reparte: `zoom` y (kx, ky) van en el warp; `rest` es lo que queda para el composite.
    // La imagen resultante es la misma que antes, con mas detalle.
    struct RealZoom {
        bool  active = false;
        float zoom = 1.f;              // ampliacion en el warp
        float kx = 0.f, ky = 0.f;      // centro de la zona visible, respecto a 0.5
        MilkillaFxState rest;          // efectos para el composite
    };

    // affineInShader: el caleidoscopio lleva zoom / giro / desplazar dentro de los gajos (constante _mk_ca).
    static RealZoom SplitZoom(const MilkillaFxState& s, float w, float h, bool affineInShader) {
        RealZoom r;
        r.rest = s;
        if (s.zoom <= 1.f || w <= 0.f || h <= 0.f) return r;
        if (s.pixelCells > 0.f || s.trail > 0.f) return r;          // Pixelar amplia sus celdas; la estela lee la imagen anterior
        const bool kaleido = s.kaleidoN > 1.5f;
        if (kaleido && !affineInShader) return r;                   // orden antiguo: el caleidoscopio va despues del zoom

        // Cuanto sobresale de la pantalla lo que pide el composite sin zoom (1 = nada). El warp deja ese margen.
        float ex = 0.f, ey = 0.f;
        const float hw = 0.5f * w, hh = 0.5f * h;
        if (kaleido) {
            const float R = sqrtf(hw * hw + hh * hh);
            const float half = 3.14159265f / s.kaleidoN;            // angulos 0 .. medio gajo
            for (int i = 0; i <= 16; ++i) {
                const float a = s.angle + half * i / 16.f;
                ex = max(ex, fabsf(cosf(a)) * R);
                ey = max(ey, fabsf(sinf(a)) * R);
            }
        } else {
            const float c = fabsf(cosf(s.angle)), sn = fabsf(sinf(s.angle));
            ex = hw * c + hh * sn;
            ey = hw * sn + hh * c;
        }
        float margin = max(ex / hw, ey / hh);
        if (kaleido) margin *= 1.01f;                               // muestreo por angulos
        margin *= 1.f + 2.f * s.wave;                               // ondas: hasta `wave` de pantalla por lado
        if (s.bulge < 0.f) margin *= 1.f - 0.15f * s.bulge;         // pellizco: maximo en el borde corto

        const float zw = s.zoom / margin;
        if (zw <= 1.02f) return r;
        const float lim = 0.5f * (1.f - 1.f / zw);                  // la zona visible no se sale del dibujo original
        r.active = true;
        r.zoom = zw;
        r.kx = max(-lim, min(lim, -s.offX));
        r.ky = max(-lim, min(lim, -s.offY));
        r.rest.zoom = s.zoom / zw;
        r.rest.offX = (s.offX + r.kx) * zw;
        r.rest.offY = (s.offY + r.ky) * zw;
        r.rest.geomActive = fabsf(r.rest.zoom - 1.f) > 1e-3f || fabsf(s.angle) > 1e-4f || fabsf(r.rest.offX) > 1e-4f ||
                            fabsf(r.rest.offY) > 1e-4f || s.mirror != 0 || s.wave > 1e-4f || s.bulge != 0.f;
        return r;
    }

    // true si el texto del warp dibuja solo a partir de uv: no lee la imagen anterior ni los desenfoques,
    // ni usa las coordenadas que no pasan por el zoom (uv_orig, rad, ang).
    static bool WarpIsProcedural(const char* text) {
        if (!text || !strstr(text, "uv")) return false;
        static const char* const kReads[] = { "main", "GetPixel", "GetBlur", "sampler_blur", "uv_orig" };
        for (const char* k : kReads)
            if (strstr(text, k)) return false;
        return !HasWord(text, "rad") && !HasWord(text, "ang");
    }

    // t100b: al desplazar / alejar / rotar, lo que queda fuera de la imagen se ve en espejo
    // (antes podia salir blanco o con cortes segun el preset).
    static float Fold(float t) {
        float m = fmodf(t, 2.f);
        if (m < 0.f) m += 2.f;
        return m > 1.f ? 2.f - m : m;
    }

private:
    static bool IsIdent(char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
    }
    static bool HasWord(const char* text, const char* word) {
        const size_t n = strlen(word);
        for (const char* p = text; (p = strstr(p, word)) != NULL; p += n)
            if ((p == text || !IsIdent(p[-1])) && !IsIdent(p[n])) return true;
        return false;
    }

    MilkillaFxState m_state;
    float m_spinAngle = 0.f;
    float m_strobePhase = 0.f;
    float m_waveTime = 0.f;
    float m_sensImm[3] = { 1.f, 1.f, 1.f };
    bool  m_sensInit = false;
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
    "float4 _mk_c5;\n"
    "float4 _mk_c6;\n"
    "float4 _mk_c7;\n"
    "float4 _mk_c8;\n"
    "float4 _mk_c9;\n"
    "float4 _mk_ca;\n";   // t132: (cos/zoom, sen/zoom, desplazar x, desplazar y); solo lo usa kMilkillaFxCompFirstK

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

// t132: igual, pero con el caleidoscopio en coordenadas de PANTALLA: primero los gajos y luego zoom / giro / desplazar dentro.
// Solo con el nivel completo (banco 2); si un preset no compila con el, se usa la version de arriba, que gasta menos instrucciones.
// El motor sabe cual lleva cada preset mirando si el shader usa _mk_ca.
static const char kMilkillaFxCompFirstK[] =
    "    {\n"
    "        float2 _mkp = _uv.xy;\n"
    "        float2 _mkcell = max(_mk_c0.y, 1) * _mk_c0.zw;\n"
    "        _mkp = (_mk_c0.y > 0) ? (floor(_mkp * _mkcell) + 0.5) / _mkcell : _mkp;\n"
    "        float2 _mkd = (_mkp - 0.5) * _mk_c0.zw;\n"
    "        float _mkr = length(_mkd);\n"
    "        float _mks = 6.2831853 / max(_mk_c0.x, 1);\n"
    "        float _mka = abs(fmod(atan2(_mkd.y, _mkd.x) + 62.831853, _mks) - 0.5 * _mks);\n"
    "        float2 _mkg = float2(cos(_mka), sin(_mka)) * _mkr;\n"
    "        _mkg = float2(_mkg.x * _mk_ca.x - _mkg.y * _mk_ca.y, _mkg.x * _mk_ca.y + _mkg.y * _mk_ca.x);\n"
    "        _mkg = _mkg / _mk_c0.zw + 0.5 - _mk_ca.zw;\n"
    "        _mkg = 1 - abs(frac(_mkg * 0.5) * 2 - 1);\n"
    "        _uv.xy = (_mk_c0.x > 1.5) ? _mkg : _mkp;\n"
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

// ---- Banco 2: textura + ambiente en el composite (segundo nivel: si el preset no compila con esto,
//      se compila con los FX del banco 1 solamente, y si tampoco, sin nada) ----
// _mk_c6 = (glow, rgb, grano, vineta)   _mk_c7 = (lineas, posterizar, 0, 0)
// _mk_c8 = (tinte r, g, b, cantidad)    _mk_c9 = (gamma, temperatura, solarizar, negros)
// Va despues del codigo del preset y antes del bloque de color del banco 1.
static const char kMilkillaFxCompTex[] =
    "    {\n"
    "        float3 _mkm = tex2D(sampler_main, uv).xyz;\n"
    "        float2 _mko = texsize.zw * float2(2.0 + 14.0 * _mk_c6.y, 0);\n"
    "        ret.x += (tex2D(sampler_main, uv + _mko).x - _mkm.x) * _mk_c6.y * 1.5;\n"
    "        ret.z += (tex2D(sampler_main, uv - _mko).z - _mkm.z) * _mk_c6.y * 1.5;\n"
    "        float2 _mkg = texsize.zw * 5.0;\n"
    "        float3 _mkb = tex2D(sampler_main, uv + _mkg).xyz + tex2D(sampler_main, uv - _mkg).xyz\n"
    "                    + tex2D(sampler_main, uv + float2(_mkg.x, -_mkg.y)).xyz + tex2D(sampler_main, uv + float2(-_mkg.x, _mkg.y)).xyz;\n"
    "        ret += max(_mkb * 0.25 - 0.3, 0) * _mk_c6.x * 2.5;\n"
    "        float _mkl = dot(ret, float3(0.299, 0.587, 0.114));\n"
    "        ret = lerp(ret, _mkl * _mk_c8.xyz * 1.7, _mk_c8.w);\n"
    "        ret = pow(max(ret, 0.0001), _mk_c9.x);\n"
    "        ret *= float3(1 + _mk_c9.y, 1, 1 - _mk_c9.y);\n"
    "        ret = lerp(ret, 1 - abs(1 - 2 * saturate(ret)), _mk_c9.z);\n"
    "        ret = max(ret - _mk_c9.w, 0) / (1 - _mk_c9.w);\n"
    "        float _mkq = 2.0 + (1.0 - _mk_c7.y) * 14.0;\n"
    "        ret = lerp(ret, floor(saturate(ret) * _mkq + 0.5) / _mkq, step(0.02, _mk_c7.y));\n"
    "        ret *= 1.0 - _mk_c7.x * 0.6 * abs(frac(uv.y * texsize.y * 0.25) * 2 - 1);\n"
    "        float2 _mkv = (uv - 0.5) * 1.5;\n"
    "        ret *= 1.0 - _mk_c6.w * saturate(dot(_mkv, _mkv));\n"
    "        float _mkn = frac(sin(dot(uv + frac(time * 7.13), float2(12.9898, 78.233))) * 43758.5453);\n"
    "        ret += (_mkn - 0.5) * _mk_c6.z * 0.4;\n"
    "    }\n";

// ---- Banco 2: estela en el warp shader (la imagen anterior se conserva: rastros) ----
// _mk_w0.x = 0 .. 0.985
static const char kMilkillaFxWarpDecl[] = "float4 _mk_w0;\n";
static const char kMilkillaFxWarpLast[] =
    "    ret = max(ret, tex2D(sampler_main, uv).xyz * _mk_w0.x);\n";
