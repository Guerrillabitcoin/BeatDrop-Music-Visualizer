// milkilla_rates.h — PROPUESTA para el fork de rates de VisualizadorDrop (base VisualizadorDrop (BeatDrop OSS), BSD-3-Clause).
// Lector (solo lectura) del canal de rates que escribe el panel Milkilla en
//   Local\MilkillaBeatDropRates   (64 bytes, layout MilkillaRatesV1, little-endian)
// Escritor C#: MilkillaDropVJ-bars\Services\BeatDropRatesChannel.cs
// Contrato completo: docs\RATES-BEATDROP.md
#pragma once
#include <windows.h>
#include <stdint.h>
#include <cstring>

#pragma pack(push, 1)
struct MilkillaRatesV1 {
    uint32_t magic;        // 0  'MKRT' = 0x4D4B5254
    uint32_t version;      // 4  1
    volatile uint32_t seq; // 8  seqlock: impar = escribiendo, par = estable
    uint32_t flags;        // 12 bit0 = enabled
    float anim;            // 16 AnimSpeed      (1 = normal)
    float zoom;            // 20 ZoomSpeed      (1 = normal)
    float zoomExp;         // 24 ZoomExp        (1 = normal)
    float rot;             // 28 RotationSpeed  (1 = normal)
    float wrap;            // 32 WrapSpeed      (1 = normal)
    float stretch;         // 36 StretchSpeed   (1 = normal)
    uint32_t writerPid;    // 40
    uint32_t readerPid;    // 44  el visualizador escribe su PID
    uint64_t writerTickMs; // 48
    uint64_t readerTickMs; // 56  el visualizador escribe GetTickCount64() cada frame
};
#pragma pack(pop)
static_assert(sizeof(MilkillaRatesV1) == 64, "MilkillaRatesV1 debe medir 64 bytes");

struct MilkillaRates {
    float anim = 1.f, zoom = 1.f, zoomExp = 1.f, rot = 1.f, wrap = 1.f, stretch = 1.f;
    bool connected = false;
};

class MilkillaRatesReader {
public:
    // Llamar una vez por frame (inicio de MyRenderFn, si !redraw).
    // Devuelve los rates; si el panel no esta, todos = 1 (motor sin modificar).
    MilkillaRates Poll() {
        MilkillaRates out;
        if (!m_view && !TryOpen()) return out;

        MilkillaRatesV1 snap{};
        bool ok = false;
        for (int i = 0; i < 8 && !ok; ++i) {
            uint32_t s1 = m_view->seq;
            if (s1 & 1) continue;
            MemoryBarrier();
            memcpy(&snap, (const void*)m_view, sizeof(snap));
            MemoryBarrier();
            uint32_t s2 = m_view->seq;
            ok = (s1 == s2);
        }
        if (!ok || snap.magic != 0x4D4B5254u || snap.version != 1u || !(snap.flags & 1u))
            return out;

        // Panel cerrado -> volver a 1.0 (no dejar rates "pegados").
        if (snap.writerPid) {
            HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, snap.writerPid);
            if (!h) return out;
            DWORD w = WaitForSingleObject(h, 0);
            CloseHandle(h);
            if (w == WAIT_OBJECT_0) return out;
        }

        out.anim = Clean(snap.anim);
        out.zoom = Clean(snap.zoom);
        out.zoomExp = Clean(snap.zoomExp);
        out.rot = Clean(snap.rot);
        out.wrap = Clean(snap.wrap);
        out.stretch = Clean(snap.stretch);
        out.connected = true;

        // Heartbeat para que el panel sepa que el fork esta leyendo.
        m_view->readerPid = GetCurrentProcessId();
        m_view->readerTickMs = GetTickCount64();
        return out;
    }

    ~MilkillaRatesReader() {
        if (m_view) UnmapViewOfFile((LPCVOID)m_view);
        if (m_map) CloseHandle(m_map);
    }

private:
    HANDLE m_map = NULL;
    MilkillaRatesV1* m_view = NULL;

    bool TryOpen() {
        // Reintento espaciado: si el panel aun no existe, no abrir cada frame.
        ULONGLONG now = GetTickCount64();
        if (now - m_lastTry < 1000) return false;
        m_lastTry = now;
        m_map = OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, L"Local\\MilkillaBeatDropRates");
        if (!m_map) return false;
        m_view = (MilkillaRatesV1*)MapViewOfFile(m_map, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, sizeof(MilkillaRatesV1));
        if (!m_view) { CloseHandle(m_map); m_map = NULL; return false; }
        return true;
    }
    ULONGLONG m_lastTry = 0;

    static float Clean(float v) {
        if (!(v == v)) return 1.f;          // NaN
        if (v < 0.f) return 0.f;
        if (v > 10.f) return 10.f;
        return v;
    }
};
