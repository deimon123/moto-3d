// ============================================================================
//  MINI MOTO: EL PATIO GIGANTE  -  arcade 3D
//  C++17 + SDL2 + OpenGL ES 3 (WebGL2) + Emscripten. Todo en este archivo.
//
//  Compilar:
//    emcc main.cpp -std=c++17 -O2 -sUSE_SDL=2 -sMIN_WEBGL_VERSION=2 \
//         -sMAX_WEBGL_VERSION=2 -sALLOW_MEMORY_GROWTH=1 -sSINGLE_FILE=1 \
//         -o index.html
//
//  Escala: 1 unidad = 1 cm  (100 unidades = 1 m). El patio mide 900 x 700.
//  Ejes:   X = avance hacia la meta, Z = ancho del patio, Y = altura.
// ============================================================================

#include <SDL2/SDL.h>
#include <GLES3/gl3.h>
#include <emscripten.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <string>
#include <vector>

// ----------------------------------------------------------------------------
//  1. AJUSTES DEL JUEGO
// ----------------------------------------------------------------------------
namespace cfg {
constexpr int ANCHO = 900, ALTO = 700;            // ventana
constexpr float PATIO_X = 900.f, PATIO_Z = 700.f; // 9 m x 7 m
constexpr float INICIO_X = 50.f, INICIO_Z = 350.f;
constexpr float META_X = 855.f;
constexpr float APARICION_X = 180.f;
constexpr float DT = 1.f / 120.f;                 // paso fijo de física

constexpr float VEL_BASE = 130.f;
constexpr float VEL_TURBO = 235.f;
constexpr float VEL_REVERSA = 70.f;
constexpr float ACEL = 260.f;
constexpr float ACEL_TURBO = 520.f;
constexpr float FRENADA = 340.f;
constexpr float RODADURA = 95.f;
constexpr float AGARRE = 11.f;                    // fricción lateral normal
constexpr float AGARRE_DERRAPE = 1.3f;            // fricción lateral derrapando
constexpr float GIRO = 2.9f;
constexpr float GIRO_DERRAPE = 4.6f;
constexpr float TURBO_GASTO = 42.f;               // puntos por segundo
constexpr float TURBO_RECARGA = 14.f;             // x2 al derrapar
constexpr float GRAVEDAD = 640.f;
constexpr float SALTO = 250.f;
constexpr float SUSTENTACION = 560.f;
constexpr float DODGE_VEL = 310.f;
constexpr float DODGE_DUR = 0.45f;

constexpr float SERP_VEL = VEL_BASE * 1.10f;      // un 10 % más rápida
constexpr float ATURDIDA_SEG = 2.0f;
constexpr int SEGMENTOS = 20;
constexpr float SEPARACION = 15.f;
constexpr float RADIO_CABEZA = 19.f;
constexpr float RADIO_MOTO = 9.f;

constexpr int TAM_SOMBRA = 2048;
}  // namespace cfg

// ----------------------------------------------------------------------------
//  2. MATEMÁTICAS
// ----------------------------------------------------------------------------
constexpr float PI = 3.14159265358979f;
constexpr float TAU = 6.28318530717959f;

struct V3 {
    float x = 0.f, y = 0.f, z = 0.f;
};
inline V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline V3 operator*(V3 a, V3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
inline V3& operator+=(V3& a, V3 b) { a = a + b; return a; }
inline V3& operator-=(V3& a, V3 b) { a = a - b; return a; }
inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(V3 a, V3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float len(V3 a) { return std::sqrt(dot(a, a)); }
inline V3 norm(V3 a) {
    float l = len(a);
    return l > 1e-6f ? a * (1.f / l) : V3{0, 0, 0};
}
inline V3 mix(V3 a, V3 b, float t) { return a + (b - a) * t; }
inline float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
inline float mixf(float a, float b, float t) { return a + (b - a) * t; }
inline float suave(float t) {
    t = clampf(t, 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}
inline float envolver(float a) {
    while (a > PI) a -= TAU;
    while (a < -PI) a += TAU;
    return a;
}
inline V3 dirYaw(float y) { return {std::cos(y), 0.f, std::sin(y)}; }

// Matriz 4x4 en orden de columnas (como OpenGL)
struct M4 {
    float m[16];
};
M4 identidad() {
    M4 r{};
    r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.f;
    return r;
}
M4 operator*(const M4& a, const M4& b) {
    M4 r{};
    for (int c = 0; c < 4; ++c)
        for (int f = 0; f < 4; ++f)
            for (int k = 0; k < 4; ++k) r.m[c * 4 + f] += a.m[k * 4 + f] * b.m[c * 4 + k];
    return r;
}
M4 trasl(V3 t) {
    M4 r = identidad();
    r.m[12] = t.x; r.m[13] = t.y; r.m[14] = t.z;
    return r;
}
M4 trasl(float x, float y, float z) { return trasl(V3{x, y, z}); }
M4 escala(V3 s) {
    M4 r = identidad();
    r.m[0] = s.x; r.m[5] = s.y; r.m[10] = s.z;
    return r;
}
M4 rotX(float a) {
    M4 r = identidad();
    float c = std::cos(a), s = std::sin(a);
    r.m[5] = c; r.m[6] = s; r.m[9] = -s; r.m[10] = c;
    return r;
}
M4 rotY(float a) {
    M4 r = identidad();
    float c = std::cos(a), s = std::sin(a);
    r.m[0] = c; r.m[2] = -s; r.m[8] = s; r.m[10] = c;
    return r;
}
M4 rotZ(float a) {
    M4 r = identidad();
    float c = std::cos(a), s = std::sin(a);
    r.m[0] = c; r.m[1] = s; r.m[4] = -s; r.m[5] = c;
    return r;
}
M4 perspectiva(float fovy, float aspecto, float n, float f) {
    M4 r{};
    float t = 1.f / std::tan(fovy * 0.5f);
    r.m[0] = t / aspecto; r.m[5] = t;
    r.m[10] = (f + n) / (n - f); r.m[11] = -1.f;
    r.m[14] = 2.f * f * n / (n - f);
    return r;
}
M4 ortografica(float l, float rr, float b, float t, float n, float f) {
    M4 r = identidad();
    r.m[0] = 2.f / (rr - l); r.m[5] = 2.f / (t - b); r.m[10] = -2.f / (f - n);
    r.m[12] = -(rr + l) / (rr - l); r.m[13] = -(t + b) / (t - b); r.m[14] = -(f + n) / (f - n);
    return r;
}
M4 mirar(V3 ojo, V3 obj, V3 arriba) {
    V3 f = norm(obj - ojo), s = norm(cross(f, arriba)), u = cross(s, f);
    M4 r = identidad();
    r.m[0] = s.x; r.m[4] = s.y; r.m[8] = s.z;
    r.m[1] = u.x; r.m[5] = u.y; r.m[9] = u.z;
    r.m[2] = -f.x; r.m[6] = -f.y; r.m[10] = -f.z;
    r.m[12] = -dot(s, ojo); r.m[13] = -dot(u, ojo); r.m[14] = dot(f, ojo);
    return r;
}
inline V3 punto(const M4& m, V3 p) {
    return {m.m[0] * p.x + m.m[4] * p.y + m.m[8] * p.z + m.m[12],
            m.m[1] * p.x + m.m[5] * p.y + m.m[9] * p.z + m.m[13],
            m.m[2] * p.x + m.m[6] * p.y + m.m[10] * p.z + m.m[14]};
}
inline V3 direccion(const M4& m, V3 d) {
    return {m.m[0] * d.x + m.m[4] * d.y + m.m[8] * d.z,
            m.m[1] * d.x + m.m[5] * d.y + m.m[9] * d.z,
            m.m[2] * d.x + m.m[6] * d.y + m.m[10] * d.z};
}

// Generador pseudoaleatorio (xorshift)
struct Azar {
    uint32_t s;
    explicit Azar(uint32_t semilla) : s(semilla ? semilla : 1u) {}
    float uno() {
        s ^= s << 13; s ^= s >> 17; s ^= s << 5;
        return (s & 0xFFFFFF) / 16777216.f;
    }
    float entre(float a, float b) { return a + (b - a) * uno(); }
};
static Azar azar(20261229u);

// ----------------------------------------------------------------------------
//  3. AUDIO PROCEDURAL (SDL_Audio, sin archivos externos)
// ----------------------------------------------------------------------------
enum TipoSonido {
    S_SALTO, S_FLIP, S_TACKLE, S_SERPIENTE, S_VICTORIA, S_DERROTA, S_GOLPE, S_ATERRIZA, S_DESPIERTA
};

struct Voz {
    int tipo;
    float t, fase, filtro;
};

struct Sintetizador {
    SDL_AudioDeviceID disp = 0;
    float frecuencia = 44100.f;
    // sonidos continuos: valor actual y valor objetivo
    float motorHz = 55.f, motorHzObj = 55.f, motorVol = 0.f, motorVolObj = 0.f;
    float turboVol = 0.f, turboVolObj = 0.f, siseoVol = 0.f, siseoVolObj = 0.f;
    float fase1 = 0.f, fase2 = 0.f, filtroTurbo = 0.f, filtroSiseo = 0.f;
    uint32_t semilla = 22222u;
    std::vector<Voz> voces;
    bool mudo = false;

    float ruido() {
        semilla = semilla * 1664525u + 1013904223u;
        return ((semilla >> 16) & 0xFFFF) / 32768.f - 1.f;
    }
    static float seno(float f) { return std::sin(f * TAU); }
    static float cuadrada(float f) { return (f - std::floor(f)) < 0.5f ? 1.f : -1.f; }
    static float sierra(float f) { return (f - std::floor(f)) * 2.f - 1.f; }

    float muestraVoz(Voz& v, float dt, bool& fin) {
        const float t = v.t;
        v.t += dt;
        fin = false;
        switch (v.tipo) {
            case S_SALTO: {
                const float d = 0.18f;
                fin = t >= d;
                v.fase += (220.f + 2400.f * t) * dt;
                return cuadrada(v.fase) * 0.16f * std::max(0.f, 1.f - t / d);
            }
            case S_FLIP: {
                const float d = 0.32f;
                fin = t >= d;
                v.fase += (300.f + 1900.f * t) * dt;
                v.filtro += (ruido() - v.filtro) * 0.22f;
                return (cuadrada(v.fase) * 0.11f + v.filtro * 0.35f) * std::max(0.f, 1.f - t / d);
            }
            case S_TACKLE: {
                fin = t >= 0.55f;
                v.fase += (38.f + 150.f * std::exp(-7.f * t)) * dt;
                return seno(v.fase) * 0.9f * std::exp(-6.f * t) + ruido() * 0.55f * std::exp(-16.f * t) +
                       cuadrada(v.fase * 3.1f) * 0.16f * std::exp(-11.f * t);
            }
            case S_SERPIENTE: {
                const float d = 1.8f;
                fin = t >= d;
                float env = std::min(1.f, t * 5.f) * clampf((d - t) * 2.f, 0.f, 1.f);
                v.fase += (46.f + 8.f * std::sin(t * 9.f)) * dt;
                float n = ruido();
                v.filtro += (n - v.filtro) * 0.55f;
                float rugido = sierra(v.fase) * (0.6f + 0.4f * std::sin(t * 38.f)) * 0.30f;
                return (rugido + (n - v.filtro) * 0.55f) * env;
            }
            case S_VICTORIA: {
                static const float notas[] = {523.f, 659.f, 784.f, 1047.f, 784.f, 1047.f, 1319.f};
                const float paso = 0.13f;
                fin = t >= 1.35f;
                int i = std::min(6, static_cast<int>(t / paso));
                float local = t - i * paso;
                v.fase += notas[i] * dt;
                float env = i < 6 ? std::exp(-5.f * local) : std::exp(-3.f * local);
                return (cuadrada(v.fase) * 0.10f + seno(v.fase * 0.5f) * 0.18f) * env;
            }
            case S_DERROTA: {
                static const float notas[] = {392.f, 330.f, 262.f, 196.f, 131.f};
                const float paso = 0.22f;
                fin = t >= 1.45f;
                int i = std::min(4, static_cast<int>(t / paso));
                float local = t - i * paso;
                v.fase += notas[i] * (1.f - 0.18f * std::min(local, 0.5f)) * dt;
                float env = i < 4 ? 1.f : clampf((1.45f - t) * 2.f, 0.f, 1.f);
                return (cuadrada(v.fase) * 0.12f + sierra(v.fase * 0.5f) * 0.10f) * env;
            }
            case S_GOLPE: {
                fin = t >= 0.14f;
                v.fase += 90.f * dt;
                v.filtro += (ruido() - v.filtro) * 0.12f;
                return (seno(v.fase) * 0.35f + v.filtro * 0.6f) * std::exp(-28.f * t);
            }
            case S_ATERRIZA: {
                fin = t >= 0.10f;
                v.filtro += (ruido() - v.filtro) * 0.10f;
                return v.filtro * 0.7f * std::exp(-35.f * t);
            }
            case S_DESPIERTA: {
                const float d = 0.45f;
                fin = t >= d;
                float n = ruido();
                v.filtro += (n - v.filtro) * 0.5f;
                return (n - v.filtro) * 0.6f * std::sin(PI * clampf(t / d, 0.f, 1.f));
            }
        }
        fin = true;
        return 0.f;
    }

    void rellenar(float* salida, int n) {
        const float dt = 1.f / frecuencia;
        for (int i = 0; i < n; ++i) {
            motorHz += (motorHzObj - motorHz) * 0.0015f;
            motorVol += (motorVolObj - motorVol) * 0.0015f;
            turboVol += (turboVolObj - turboVol) * 0.002f;
            siseoVol += (siseoVolObj - siseoVol) * 0.0008f;
            fase1 += motorHz * dt;
            fase2 += motorHz * 0.503f * dt;
            fase1 -= std::floor(fase1);
            fase2 -= std::floor(fase2);
            float s = (sierra(fase1) * 0.6f + cuadrada(fase2) * 0.4f) * motorVol;
            float r = ruido();
            filtroTurbo += (r - filtroTurbo) * 0.16f;
            s += filtroTurbo * turboVol;
            filtroSiseo += (r - filtroSiseo) * 0.6f;
            s += (r - filtroSiseo) * siseoVol;
            for (size_t k = 0; k < voces.size();) {
                bool fin = false;
                s += muestraVoz(voces[k], dt, fin);
                if (fin) voces.erase(voces.begin() + k);
                else ++k;
            }
            salida[i] = mudo ? 0.f : std::tanh(s) * 0.8f;
        }
    }

    static void retrollamada(void* datos, Uint8* flujo, int bytes) {
        static_cast<Sintetizador*>(datos)->rellenar(reinterpret_cast<float*>(flujo),
                                                    bytes / static_cast<int>(sizeof(float)));
    }

    void iniciar() {
        SDL_AudioSpec quiero{}, tengo{};
        quiero.freq = 44100;
        quiero.format = AUDIO_F32SYS;
        quiero.channels = 1;
        quiero.samples = 1024;
        quiero.callback = retrollamada;
        quiero.userdata = this;
        disp = SDL_OpenAudioDevice(nullptr, 0, &quiero, &tengo, SDL_AUDIO_ALLOW_FREQUENCY_CHANGE);
        if (disp) {
            frecuencia = static_cast<float>(tengo.freq);
            SDL_PauseAudioDevice(disp, 0);
        } else {
            std::printf("Sin audio: %s\n", SDL_GetError());
        }
    }

    void tocar(int tipo) {
        if (!disp) return;
        SDL_LockAudioDevice(disp);
        if (voces.size() < 12) voces.push_back({tipo, 0.f, 0.f, 0.f});
        SDL_UnlockAudioDevice(disp);
    }

    void callar() {
        if (!disp) return;
        SDL_LockAudioDevice(disp);
        voces.clear();
        SDL_UnlockAudioDevice(disp);
    }
};
static Sintetizador audio;

// ----------------------------------------------------------------------------
//  4. ESCENARIO: RAMPAS (HOJAS) Y PIEDRAS
// ----------------------------------------------------------------------------
struct Rampa {
    float x, z, ang, largo, ancho, alto;  // (x, z) = extremo bajo
    V3 color;
};
struct Piedra {
    float x, z, r, alto;
};

static const Rampa RAMPAS[] = {
    {215, 318, 0.00f, 105, 66, 30, {0.86f, 0.48f, 0.10f}},
    {415, 478, -0.35f, 112, 72, 34, {0.74f, 0.25f, 0.09f}},
    {492, 178, 0.25f, 104, 62, 30, {0.88f, 0.68f, 0.12f}},
    {628, 345, 0.00f, 118, 74, 36, {0.62f, 0.36f, 0.12f}},
    {292, 566, -0.10f, 98, 62, 26, {0.45f, 0.56f, 0.16f}},
    {700, 566, -0.60f, 94, 58, 28, {0.83f, 0.38f, 0.08f}},
};

static const Piedra PIEDRAS[] = {
    {300, 405, 24, 26}, {392, 248, 31, 34}, {562, 396, 22, 24}, {545, 560, 34, 36},
    {742, 236, 28, 30}, {790, 446, 22, 22}, {250, 126, 20, 22}, {682, 88, 32, 34},
    {170, 618, 26, 26}, {606, 268, 15, 15}, {462, 335, 13, 13},
};

static float anchoHoja(const Rampa& r, float u) {
    return r.ancho * 0.5f * std::pow(std::sin(PI * (0.08f + 0.86f * u)), 0.65f);
}

static bool sobreRampa(const Rampa& r, float x, float z, float& u) {
    float dx = x - r.x, dz = z - r.z;
    float c = std::cos(r.ang), s = std::sin(r.ang);
    float a = dx * c + dz * s, l = -dx * s + dz * c;
    u = a / r.largo;
    if (u < 0.f || u > 1.f) return false;
    return std::fabs(l) <= anchoHoja(r, u);
}

// Altura transitable bajo la moto. yActual evita "teletransportarse" encima de algo alto.
static float alturaSuelo(float x, float z, float yActual) {
    float h = 0.f;
    for (const Rampa& r : RAMPAS) {
        float u;
        if (sobreRampa(r, x, z, u)) {
            float rh = r.alto * u;
            if (rh <= yActual + 7.f) h = std::max(h, rh);
        }
    }
    for (const Piedra& p : PIEDRAS) {
        float dx = x - p.x, dz = z - p.z, rr = p.r * 0.85f;
        if (dx * dx + dz * dz < rr * rr && yActual >= p.alto - 5.f) h = std::max(h, p.alto);
    }
    return h;
}

// Relieve suave que usa la serpiente para pasar por encima de las piedras
static float domoPiedra(float x, float z) {
    float h = 0.f;
    for (const Piedra& p : PIEDRAS) {
        float dx = x - p.x, dz = z - p.z, rr = p.r + 10.f;
        float k = 1.f - (dx * dx + dz * dz) / (rr * rr);
        if (k > 0.f) h = std::max(h, p.alto * std::sqrt(k));
    }
    return h;
}

// ----------------------------------------------------------------------------
//  5. TIPOGRAFÍA DE PÍXELES 5x7 (con tildes, Ñ, ¡ y ¿)
// ----------------------------------------------------------------------------
struct Glifo {
    char c;
    unsigned char f[7];
};
static const Glifo FUENTE[] = {
    {'A', {14, 17, 17, 31, 17, 17, 17}}, {'B', {30, 17, 17, 30, 17, 17, 30}},
    {'C', {14, 17, 16, 16, 16, 17, 14}}, {'D', {30, 17, 17, 17, 17, 17, 30}},
    {'E', {31, 16, 16, 30, 16, 16, 31}}, {'F', {31, 16, 16, 30, 16, 16, 16}},
    {'G', {14, 17, 16, 23, 17, 17, 15}}, {'H', {17, 17, 17, 31, 17, 17, 17}},
    {'I', {14, 4, 4, 4, 4, 4, 14}},      {'J', {7, 2, 2, 2, 2, 18, 12}},
    {'K', {17, 18, 20, 24, 20, 18, 17}}, {'L', {16, 16, 16, 16, 16, 16, 31}},
    {'M', {17, 27, 21, 21, 17, 17, 17}}, {'N', {17, 25, 25, 21, 19, 19, 17}},
    {'O', {14, 17, 17, 17, 17, 17, 14}}, {'P', {30, 17, 17, 30, 16, 16, 16}},
    {'Q', {14, 17, 17, 17, 21, 18, 13}}, {'R', {30, 17, 17, 30, 20, 18, 17}},
    {'S', {15, 16, 16, 14, 1, 1, 30}},   {'T', {31, 4, 4, 4, 4, 4, 4}},
    {'U', {17, 17, 17, 17, 17, 17, 14}}, {'V', {17, 17, 17, 17, 17, 10, 4}},
    {'W', {17, 17, 17, 21, 21, 21, 10}}, {'X', {17, 17, 10, 4, 10, 17, 17}},
    {'Y', {17, 17, 10, 4, 4, 4, 4}},     {'Z', {31, 1, 2, 4, 8, 16, 31}},
    {'0', {14, 17, 19, 21, 25, 17, 14}}, {'1', {4, 12, 4, 4, 4, 4, 14}},
    {'2', {14, 17, 1, 2, 4, 8, 31}},     {'3', {31, 2, 4, 2, 1, 17, 14}},
    {'4', {2, 6, 10, 18, 31, 2, 2}},     {'5', {31, 16, 30, 1, 1, 17, 14}},
    {'6', {6, 8, 16, 30, 17, 17, 14}},   {'7', {31, 1, 2, 4, 8, 8, 8}},
    {'8', {14, 17, 17, 14, 17, 17, 14}}, {'9', {14, 17, 17, 15, 1, 2, 12}},
    {'.', {0, 0, 0, 0, 0, 12, 12}},      {',', {0, 0, 0, 0, 12, 4, 8}},
    {':', {0, 12, 12, 0, 12, 12, 0}},    {'!', {4, 4, 4, 4, 4, 0, 4}},
    {'?', {14, 17, 1, 2, 4, 0, 4}},      {'-', {0, 0, 0, 31, 0, 0, 0}},
    {'+', {0, 4, 4, 31, 4, 4, 0}},       {'/', {0, 1, 2, 4, 8, 16, 0}},
    {'(', {2, 4, 8, 8, 8, 4, 2}},        {')', {8, 4, 2, 2, 2, 4, 8}},
    {'%', {24, 25, 2, 4, 8, 19, 3}},     {'=', {0, 0, 31, 0, 31, 0, 0}},
    {'>', {8, 4, 2, 1, 2, 4, 8}},        {'<', {2, 4, 8, 16, 8, 4, 2}},
    {'|', {4, 4, 4, 4, 4, 4, 4}},
};

static const unsigned char* filasGlifo(char c) {
    for (const Glifo& g : FUENTE)
        if (g.c == c) return g.f;
    return nullptr;
}

struct Letra {
    char base;
    int marca;  // 0 nada, 1 tilde, 2 virgulilla, 3 invertida (¡ ¿)
};

static std::vector<Letra> decodificar(const std::string& s) {
    std::vector<Letra> r;
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        Letra l{static_cast<char>(c), 0};
        if (c >= 0xC0 && i + 1 < s.size()) {
            int cp = ((c & 0x1F) << 6) | (static_cast<unsigned char>(s[++i]) & 0x3F);
            switch (cp) {
                case 0xC1: case 0xE1: l = {'A', 1}; break;
                case 0xC9: case 0xE9: l = {'E', 1}; break;
                case 0xCD: case 0xED: l = {'I', 1}; break;
                case 0xD3: case 0xF3: l = {'O', 1}; break;
                case 0xDA: case 0xFA: l = {'U', 1}; break;
                case 0xD1: case 0xF1: l = {'N', 2}; break;
                case 0xA1: l = {'!', 3}; break;
                case 0xBF: l = {'?', 3}; break;
                default: l = {' ', 0}; break;
            }
        }
        if (l.base >= 'a' && l.base <= 'z') l.base = static_cast<char>(l.base - 'a' + 'A');
        r.push_back(l);
    }
    return r;
}

// Llama a pintar(columna, fila, anchoEnColumnas) por cada tramo encendido
template <class F>
static void recorrerTexto(const std::string& s, F pintar) {
    int col = 0;
    for (const Letra& l : decodificar(s)) {
        const unsigned char* g = filasGlifo(l.base);
        if (g) {
            for (int fila = 0; fila < 7; ++fila) {
                unsigned char bits = g[l.marca == 3 ? 6 - fila : fila];
                for (int x = 0; x < 5;) {
                    if (bits & (16 >> x)) {
                        int x0 = x;
                        while (x < 5 && (bits & (16 >> x))) ++x;
                        pintar(col + x0, fila, x - x0);
                    } else {
                        ++x;
                    }
                }
            }
            if (l.marca == 1) { pintar(col + 3, -2, 1); pintar(col + 2, -1, 1); }
            if (l.marca == 2) { pintar(col + 1, -2, 2); pintar(col + 3, -1, 1); pintar(col + 4, -2, 1); }
        }
        col += 6;
    }
}

// ----------------------------------------------------------------------------
//  6. GEOMETRÍA PROCEDURAL
// ----------------------------------------------------------------------------
struct Vert {
    V3 p, n, c;
    float a;  // vaivén del pasto, o transparencia en partículas
};
using Buf = std::vector<Vert>;

static void tri(Buf& b, V3 p0, V3 p1, V3 p2, V3 n0, V3 n1, V3 n2, V3 c) {
    b.push_back({p0, n0, c, 0.f});
    b.push_back({p1, n1, c, 0.f});
    b.push_back({p2, n2, c, 0.f});
}

// Triángulo plano; la normal se orienta alejándose de "dentro"
static void triPlano(Buf& b, V3 p0, V3 p1, V3 p2, V3 dentro, V3 c) {
    V3 n = norm(cross(p1 - p0, p2 - p0));
    if (dot(n, (p0 + p1 + p2) * (1.f / 3.f) - dentro) < 0.f) n = n * -1.f;
    tri(b, p0, p1, p2, n, n, n, c);
}

static void caja(Buf& b, const M4& m, V3 h, V3 col) {
    const V3 ejes[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (int e = 0; e < 3; ++e) {
        for (int s = -1; s <= 1; s += 2) {
            V3 n = ejes[e] * static_cast<float>(s), u = ejes[(e + 1) % 3], v = ejes[(e + 2) % 3];
            auto P = [&](float a, float c) { return punto(m, (n + u * a + v * c) * h); };
            V3 wn = direccion(m, n);
            tri(b, P(-1, -1), P(1, -1), P(1, 1), wn, wn, wn, col);
            tri(b, P(-1, -1), P(1, 1), P(-1, 1), wn, wn, wn, col);
        }
    }
}

static void elipsoide(Buf& b, const M4& m, V3 r, V3 col, int pilas = 10, int gajos = 14) {
    auto vert = [&](int i, int j, V3& p, V3& n) {
        float th = PI * i / pilas, ph = TAU * j / gajos;
        V3 u{std::sin(th) * std::cos(ph), std::cos(th), std::sin(th) * std::sin(ph)};
        p = punto(m, u * r);
        n = norm(direccion(m, {u.x / r.x, u.y / r.y, u.z / r.z}));
    };
    for (int i = 0; i < pilas; ++i) {
        for (int j = 0; j < gajos; ++j) {
            V3 p[4], n[4];
            vert(i, j, p[0], n[0]);
            vert(i + 1, j, p[1], n[1]);
            vert(i + 1, j + 1, p[2], n[2]);
            vert(i, j + 1, p[3], n[3]);
            tri(b, p[0], p[1], p[2], n[0], n[1], n[2], col);
            tri(b, p[0], p[2], p[3], n[0], n[2], n[3], col);
        }
    }
}

static void esfera(Buf& b, V3 c, float r, V3 col, int pilas = 8, int gajos = 12) {
    elipsoide(b, trasl(c), {r, r, r}, col, pilas, gajos);
}

static void cilindro(Buf& b, V3 p0, V3 p1, float r0, float r1, V3 col, int lados = 10, bool tapas = true) {
    V3 eje = norm(p1 - p0);
    V3 ref = std::fabs(eje.y) < 0.95f ? V3{0, 1, 0} : V3{1, 0, 0};
    V3 u = norm(cross(eje, ref)), v = cross(eje, u);
    for (int i = 0; i < lados; ++i) {
        float a0 = TAU * i / lados, a1 = TAU * (i + 1) / lados;
        V3 n0 = u * std::cos(a0) + v * std::sin(a0), n1 = u * std::cos(a1) + v * std::sin(a1);
        V3 q0 = p0 + n0 * r0, q1 = p0 + n1 * r0, q2 = p1 + n1 * r1, q3 = p1 + n0 * r1;
        tri(b, q0, q1, q2, n0, n1, n1, col);
        tri(b, q0, q2, q3, n0, n1, n0, col);
        if (tapas) {
            V3 abajo = eje * -1.f;
            tri(b, p0, q1, q0, abajo, abajo, abajo, col);
            tri(b, p1, q3, q2, eje, eje, eje, col);
        }
    }
}

// Toro en el plano XY local (eje Z)
static void toro(Buf& b, const M4& m, float R, float r, V3 col, int na = 20, int nb = 8) {
    auto vert = [&](int i, int j, V3& p, V3& n) {
        float a = TAU * i / na, c = TAU * j / nb;
        V3 radial{std::cos(a), std::sin(a), 0.f};
        V3 nl = radial * std::cos(c) + V3{0, 0, std::sin(c)};
        p = punto(m, radial * R + nl * r);
        n = direccion(m, nl);
    };
    for (int i = 0; i < na; ++i) {
        for (int j = 0; j < nb; ++j) {
            V3 p[4], n[4];
            vert(i, j, p[0], n[0]);
            vert(i + 1, j, p[1], n[1]);
            vert(i + 1, j + 1, p[2], n[2]);
            vert(i, j + 1, p[3], n[3]);
            tri(b, p[0], p[1], p[2], n[0], n[1], n[2], col);
            tri(b, p[0], p[2], p[3], n[0], n[2], n[3], col);
        }
    }
}

static void roca(Buf& b, V3 c, float radio, float alto, V3 col, uint32_t semilla) {
    Azar a(semilla);
    const int P = 5, G = 11;
    std::vector<V3> pts((P + 1) * G);
    for (int i = 0; i <= P; ++i) {
        float th = PI * 0.5f * i / P;
        for (int j = 0; j < G; ++j) {
            float ph = TAU * j / G + (i % 2) * 0.28f;
            float k = a.entre(0.86f, 1.12f);
            V3 p = c + V3{std::sin(th) * std::cos(ph) * radio * k, std::cos(th) * alto * k,
                          std::sin(th) * std::sin(ph) * radio * k};
            if (i == 0) p = c + V3{0, alto, 0};
            if (i == P) p.y = c.y - 1.f;
            pts[i * G + j] = p;
        }
    }
    V3 dentro = c + V3{0, alto * 0.2f, 0};
    for (int i = 0; i < P; ++i) {
        for (int j = 0; j < G; ++j) {
            V3 p0 = pts[i * G + j], p1 = pts[(i + 1) * G + j];
            V3 p2 = pts[(i + 1) * G + (j + 1) % G], p3 = pts[i * G + (j + 1) % G];
            V3 t1 = col * a.entre(0.86f, 1.12f), t2 = col * a.entre(0.86f, 1.12f);
            triPlano(b, p0, p1, p2, dentro, t1);
            if (i > 0) triPlano(b, p0, p2, p3, dentro, t2);
        }
    }
}

static void hoja(Buf& b, const Rampa& r) {
    const int NU = 22, NV = 12;
    V3 f = dirYaw(r.ang), d{-std::sin(r.ang), 0, std::cos(r.ang)};
    auto P = [&](int i, int j) {
        float u = static_cast<float>(i) / NU, v = static_cast<float>(j) / NV * 2.f - 1.f;
        V3 p = V3{r.x, 0, r.z} + f * (u * r.largo) + d * (v * anchoHoja(r, u));
        p.y = r.alto * u + 0.7f + v * v * 3.5f * std::sin(PI * u);
        return p;
    };
    for (int i = 0; i < NU; ++i) {
        for (int j = 0; j < NV; ++j) {
            V3 col = r.color;
            int lado = j < NV / 2 ? NV / 2 - 1 - j : j - NV / 2;  // distancia al nervio
            if (lado == 0) col = mix(r.color, V3{1.f, 0.92f, 0.55f}, 0.55f);
            else if ((i + 40 - lado) % 5 == 0) col = mix(r.color, V3{1.f, 0.88f, 0.45f}, 0.30f);
            if (j == 0 || j == NV - 1) col = col * 0.68f;
            col = col * (0.92f + 0.16f * azar.uno());
            V3 p0 = P(i, j), p1 = P(i + 1, j), p2 = P(i + 1, j + 1), p3 = P(i, j + 1);
            triPlano(b, p0, p1, p2, p0 - V3{0, 40, 0}, col);
            triPlano(b, p0, p2, p3, p0 - V3{0, 40, 0}, col);
        }
    }
    V3 base{r.x, 1.f, r.z};
    cilindro(b, base - f * 18.f, base + f * 6.f, 1.4f, 2.2f, {0.36f, 0.24f, 0.10f}, 7);
    // ramitas que sostienen el extremo alto
    for (int s = -1; s <= 1; s += 2) {
        V3 pie = base + f * (r.largo * 0.84f) + d * (s * r.ancho * 0.22f);
        pie.y = 0;
        V3 tope = pie + f * 3.f;
        tope.y = r.alto * 0.82f;
        cilindro(b, pie, tope, 2.4f, 1.6f, {0.34f, 0.22f, 0.11f}, 7);
    }
}

static void brizna(Buf& b, V3 base, float alto, float ancho, float yaw, float curva, V3 col) {
    const int N = 5;
    V3 f = dirYaw(yaw), s{-std::sin(yaw), 0, std::cos(yaw)};
    V3 izqAnt{}, derAnt{};
    float vaivenAnt = 0.f;
    for (int i = 0; i <= N; ++i) {
        float t = static_cast<float>(i) / N;
        V3 c = base + f * (curva * alto * t * t) + V3{0, alto * (t - 0.22f * curva * t * t), 0};
        float w = ancho * (1.f - t * 0.93f);
        V3 izq = c - s * w, der = c + s * w;
        float vaiven = t * t * alto * 0.045f;
        if (i > 0) {
            V3 n = norm(V3{-f.x, 0.6f, -f.z});
            V3 tono = col * (0.65f + 0.55f * t);
            b.push_back({izqAnt, n, tono, vaivenAnt});
            b.push_back({derAnt, n, tono, vaivenAnt});
            b.push_back({der, n, tono, vaiven});
            b.push_back({izqAnt, n, tono, vaivenAnt});
            b.push_back({der, n, tono, vaiven});
            b.push_back({izq, n, tono, vaiven});
        }
        izqAnt = izq;
        derAnt = der;
        vaivenAnt = vaiven;
    }
}

static void mata(Buf& b, float x, float z, int cuantas, float hMin, float hMax) {
    for (int i = 0; i < cuantas; ++i) {
        V3 base{x + azar.entre(-16, 16), 0, z + azar.entre(-16, 16)};
        V3 col{azar.entre(0.20f, 0.36f), azar.entre(0.48f, 0.68f), azar.entre(0.10f, 0.18f)};
        brizna(b, base, azar.entre(hMin, hMax), azar.entre(2.6f, 4.6f), azar.entre(0, TAU),
               azar.entre(0.15f, 0.65f), col);
    }
}

static void textoEnSuelo(Buf& b, const std::string& s, float x, float z, float px, V3 col) {
    // Legible mirando hacia la meta: columnas hacia +Z, parte superior hacia +X
    recorrerTexto(s, [&](int c, int f, int w) {
        float z0 = z + c * px, z1 = z + (c + w) * px;
        float x1 = x + (7 - f) * px, x0 = x1 - px;
        V3 n{0, 1, 0};
        tri(b, {x0, 0.3f, z0}, {x1, 0.3f, z0}, {x1, 0.3f, z1}, n, n, n, col);
        tri(b, {x0, 0.3f, z0}, {x1, 0.3f, z1}, {x0, 0.3f, z1}, n, n, n, col);
    });
}

static void maceta(Buf& b, float x, float z, float r, float h) {
    V3 barro{0.74f, 0.36f, 0.20f};
    cilindro(b, {x, 0, z}, {x, h, z}, r * 0.68f, r, barro, 22, false);
    cilindro(b, {x, h - 2, z}, {x, h + 18, z}, r * 1.1f, r * 1.1f, barro * 1.12f, 22);
    cilindro(b, {x, h + 18, z}, {x, h + 20, z}, r * 0.9f, r * 0.9f, {0.22f, 0.14f, 0.08f}, 22);
    for (int i = 0; i < 16; ++i) {
        float a = TAU * i / 16 + azar.entre(-0.2f, 0.2f), d = azar.entre(0.3f, 1.0f) * r;
        V3 punta{x + std::cos(a) * d, h + azar.entre(45, 130), z + std::sin(a) * d};
        cilindro(b, {x, h + 18, z}, punta, 3.5f, 2.0f, {0.22f, 0.45f, 0.14f}, 6, false);
        elipsoide(b, trasl(punta) * rotY(-a) * rotZ(azar.entre(-0.4f, 0.4f)), {34, 4, 20},
                  {0.20f, azar.entre(0.48f, 0.64f), 0.16f}, 6, 10);
        if (i % 4 == 0) {
            esfera(b, punta + V3{0, 12, 0}, 12, {0.95f, 0.35f, 0.55f});
            esfera(b, punta + V3{0, 22, 0}, 5, {1.0f, 0.85f, 0.2f});
        }
    }
}

static void construirEscenario(Buf& b) {
    // Rampas de hojas y piedras
    for (const Rampa& r : RAMPAS) hoja(b, r);
    uint32_t semilla = 91;
    for (const Piedra& p : PIEDRAS) {
        float g = azar.entre(0.46f, 0.60f);
        roca(b, {p.x, 0, p.z}, p.r, p.alto, {g, g * 0.97f, g * 0.92f}, semilla++ * 7919u);
    }

    // Matas de pasto dentro del patio
    mata(b, 95, 82, 16, 45, 90);    mata(b, 332, 32, 12, 35, 75);
    mata(b, 480, 670, 14, 40, 80);  mata(b, 762, 668, 16, 45, 95);
    mata(b, 816, 62, 12, 40, 85);   mata(b, 108, 652, 14, 40, 85);
    mata(b, 642, 34, 9, 30, 60);    mata(b, 215, 478, 7, 20, 38);
    mata(b, 704, 172, 7, 20, 36);   mata(b, 392, 604, 8, 24, 44);
    mata(b, 878, 196, 9, 30, 55);   mata(b, 878, 516, 9, 30, 55);
    mata(b, 118, 442, 6, 16, 30);
    for (int i = 0; i < 260; ++i) {  // brotes diminutos
        V3 base{azar.entre(8, 845), 0, azar.entre(8, 692)};
        brizna(b, base, azar.entre(4, 11), azar.entre(0.7f, 1.5f), azar.entre(0, TAU), azar.entre(0.2f, 0.7f),
               {0.32f, 0.52f, 0.14f});
    }
    // Pasto alto fuera del bordillo
    for (int i = 0; i < 130; ++i) {
        float x = azar.entre(-290, 1190), z = azar.entre(-290, 990);
        if (x > -120 && x < 1010 && z > -90 && z < 790) continue;
        mata(b, x, z, 9, 45, 120);
    }

    // Bordillo de ladrillos
    auto ladrillo = [&](float x, float z, float yaw) {
        V3 c{azar.entre(0.62f, 0.76f), azar.entre(0.27f, 0.36f), azar.entre(0.16f, 0.22f)};
        caja(b, trasl(x, 10 + azar.entre(-1.5f, 1.5f), z) * rotY(yaw + azar.entre(-0.03f, 0.03f)), {30, 10, 11}, c);
    };
    for (float x = -4; x < 930; x += 63) { ladrillo(x, -27, 0); ladrillo(x, 727, 0); }
    for (float z = 5; z < 720; z += 63) { ladrillo(-35, z, PI / 2); ladrillo(935, z, PI / 2); }

    // Marcas de metros
    for (int m = 1; m <= 8; ++m) {
        std::string t = std::to_string(m) + " M";
        textoEnSuelo(b, t, m * 100.f - 22, 22, 2.6f, {0.96f, 0.93f, 0.80f});
        textoEnSuelo(b, t, m * 100.f - 22, 632, 2.6f, {0.96f, 0.93f, 0.80f});
    }
    textoEnSuelo(b, "META", 863, 323, 2.3f, {1.f, 1.f, 1.f});

    // Arco de meta hecho con cerillas gigantes
    for (float z : {268.f, 432.f}) {
        caja(b, trasl(866, 50, z), {4.5f, 50, 4.5f}, {0.90f, 0.76f, 0.50f});
        elipsoide(b, trasl(866, 106, z), {7.5f, 10, 7.5f}, {0.85f, 0.14f, 0.10f});
    }
    for (int i = 0; i < 10; ++i)
        for (int j = 0; j < 2; ++j) {
            V3 c = (i + j) % 2 ? V3{0.08f, 0.08f, 0.08f} : V3{0.97f, 0.97f, 0.97f};
            caja(b, trasl(866, 80 + j * 13.f, 278 + i * 16.f), {1.5f, 6.5f, 8.f}, c);
        }

    // Moneda, chapa, botón, ramitas y migas
    cilindro(b, {362, 0, 148}, {362, 4, 148}, 25, 25, {0.92f, 0.72f, 0.22f}, 28);
    toro(b, trasl(362, 4, 148) * rotX(PI / 2), 20, 1.4f, {1.0f, 0.84f, 0.36f}, 28, 6);
    textoEnSuelo(b, "1", 352, 141, 2.6f, {0.55f, 0.40f, 0.08f});
    cilindro(b, {602, 0, 636}, {602, 9, 636}, 19, 18, {0.20f, 0.45f, 0.85f}, 24);
    for (int i = 0; i < 24; ++i) {
        float a = TAU * i / 24;
        cilindro(b, {602 + std::cos(a) * 19, 0, 636 + std::sin(a) * 19},
                 {602 + std::cos(a) * 18, 9, 636 + std::sin(a) * 18}, 1.6f, 1.6f, {0.75f, 0.78f, 0.82f}, 5);
    }
    cilindro(b, {196, 0, 232}, {196, 4, 232}, 14, 14, {0.55f, 0.25f, 0.65f}, 20);
    for (int i = 0; i < 4; ++i)
        cilindro(b, {196 + (i % 2) * 7.f - 3.5f, 3.9f, 232 + (i / 2) * 7.f - 3.5f},
                 {196 + (i % 2) * 7.f - 3.5f, 4.2f, 232 + (i / 2) * 7.f - 3.5f}, 2, 2, {0.12f, 0.06f, 0.16f}, 8);
    const float ramitas[][4] = {{430, 80, 525, 112}, {650, 470, 700, 530}, {120, 180, 165, 150}, {760, 345, 830, 318}};
    for (const auto& t : ramitas)
        cilindro(b, {t[0], 2.5f, t[1]}, {t[2], 2.0f, t[3]}, 2.8f, 1.6f, {0.40f, 0.27f, 0.13f}, 7);
    for (int i = 0; i < 70; ++i) {
        float g = azar.entre(0.45f, 0.72f);
        roca(b, {azar.entre(10, 845), 0, azar.entre(10, 690)}, azar.entre(1.5f, 4.5f), azar.entre(1.2f, 3.0f),
             {g, g * 0.90f, g * 0.74f}, 5000u + i);
    }

    // Objetos gigantes alrededor: macetas, pelota, manguera y cerca
    maceta(b, 240, -185, 78, 135);
    maceta(b, 750, 880, 72, 115);
    maceta(b, 1085, 130, 90, 150);
    maceta(b, -210, 60, 66, 105);
    elipsoide(b, trasl(-190, 85, 650), {85, 85, 85}, {0.88f, 0.16f, 0.14f}, 18, 28);
    toro(b, trasl(-190, 85, 650) * rotX(PI / 2), 84, 6, {0.96f, 0.95f, 0.90f}, 40, 8);
    toro(b, trasl(-190, 85, 650) * rotY(0.7f), 84, 6, {0.96f, 0.95f, 0.90f}, 40, 8);
    V3 previo{-140, 14, 800};
    for (int i = 1; i <= 60; ++i) {
        float x = -140 + i * 19.5f;
        V3 actual{x, 14, 800 + std::sin(x * 0.011f) * 42};
        cilindro(b, previo, actual, 13, 13, {0.14f, 0.55f, 0.30f}, 9, false);
        esfera(b, actual, 13, {0.14f, 0.55f, 0.30f}, 6, 9);
        previo = actual;
    }
    auto tabla = [&](float x, float z, float yaw) {
        float g = azar.entre(0.85f, 1.12f);
        V3 c{0.62f * g, 0.44f * g, 0.25f * g};
        float h = azar.entre(105, 118);
        caja(b, trasl(x, h, z) * rotY(yaw), {26, h, 6}, c);
    };
    for (float x = -320; x <= 1220; x += 56) { tabla(x, -330, 0); tabla(x, 1030, 0); }
    for (float z = -300; z <= 1000; z += 56) { tabla(-340, z, PI / 2); tabla(1240, z, PI / 2); }
}

// ----- Moto de juguete -----
static void construirRueda(Buf& b) {
    toro(b, identidad(), 4.2f, 1.9f, {0.07f, 0.07f, 0.08f}, 20, 10);
    cilindro(b, {0, 0, -1.5f}, {0, 0, 1.5f}, 1.8f, 1.8f, {1.0f, 0.82f, 0.10f}, 12);
    for (int i = 0; i < 3; ++i)
        caja(b, rotZ(i * PI / 3), {3.5f, 0.45f, 0.7f}, {0.85f, 0.87f, 0.90f});
}

static void construirChasis(Buf& b) {
    V3 rojo{0.92f, 0.12f, 0.09f}, plata{0.78f, 0.80f, 0.84f}, negro{0.11f, 0.10f, 0.11f};
    V3 amarillo{1.0f, 0.80f, 0.08f}, piel{0.96f, 0.74f, 0.58f}, camisa{0.12f, 0.40f, 0.90f};
    V3 vaquero{0.16f, 0.22f, 0.42f}, casco{1.0f, 0.55f, 0.03f};
    for (float z : {-2.6f, 2.6f}) {
        cilindro(b, {-9.5f, 6.1f, z}, {-1, 9.5f, z * 0.6f}, 0.9f, 0.9f, rojo, 8);
        cilindro(b, {9.5f, 6.1f, z}, {6, 16, z * 0.6f}, 0.8f, 0.8f, plata, 8);
    }
    caja(b, trasl(0, 7.8f, 0), {3.4f, 2.4f, 2.4f}, {0.30f, 0.32f, 0.35f});
    for (int i = 0; i < 3; ++i) caja(b, trasl(0, 6.4f + i * 1.4f, 0), {3.9f, 0.3f, 2.9f}, plata);
    elipsoide(b, trasl(1.5f, 12, 0), {6.8f, 3.9f, 3.9f}, rojo);
    elipsoide(b, trasl(1.5f, 14.6f, 0), {3.8f, 1.4f, 1.0f}, amarillo, 6, 10);
    elipsoide(b, trasl(-5.2f, 11.6f, 0), {6.2f, 1.8f, 3.0f}, negro);
    elipsoide(b, trasl(-10.2f, 12.2f, 0), {4.6f, 2.2f, 2.8f}, rojo);
    esfera(b, {-14.6f, 12.4f, 0}, 1.1f, {1.0f, 0.2f, 0.15f});
    for (int i = 0; i <= 7; ++i) {  // guardabarros delantero
        float a = 0.55f + i * 0.23f;
        caja(b, trasl(9.5f + std::cos(a) * 7.4f, 6.1f + std::sin(a) * 7.4f, 0) * rotZ(a + PI / 2),
             {1.1f, 0.45f, 2.6f}, amarillo);
    }
    esfera(b, {8.6f, 14.2f, 0}, 2.3f, {1.0f, 0.95f, 0.62f});
    cilindro(b, {6, 16.5f, -5.6f}, {6, 16.5f, 5.6f}, 0.65f, 0.65f, plata, 8);
    for (float z : {-5.2f, 5.2f}) esfera(b, {6, 16.5f, z}, 1.1f, negro);
    cilindro(b, {-1, 6.4f, -3.9f}, {-14.5f, 8.6f, -4.1f}, 1.0f, 1.6f, plata, 10);
    cilindro(b, {-0.5f, 6, -4.6f}, {-0.5f, 6, 4.6f}, 0.6f, 0.6f, negro, 6);
    // Piloto diminuto
    esfera(b, {-4.2f, 13.6f, 0}, 2.7f, vaquero);
    cilindro(b, {-4, 13.8f, 0}, {-0.6f, 19.6f, 0}, 2.5f, 2.8f, camisa, 10);
    esfera(b, {-0.6f, 19.6f, 0}, 2.8f, camisa);
    esfera(b, {0.9f, 23.0f, 0}, 2.9f, piel);
    elipsoide(b, trasl(0.3f, 24.3f, 0), {3.7f, 3.0f, 3.6f}, casco);
    caja(b, trasl(3.7f, 23.7f, 0), {0.5f, 0.85f, 2.4f}, {0.10f, 0.16f, 0.30f});
    caja(b, trasl(0.3f, 26.9f, 0), {3.0f, 0.35f, 0.6f}, {0.98f, 0.98f, 0.98f});
    for (float s : {-1.f, 1.f}) {
        cilindro(b, {-0.4f, 19.2f, s * 2.9f}, {2.6f, 16.8f, s * 4.2f}, 1.1f, 1.0f, camisa, 8);
        cilindro(b, {2.6f, 16.8f, s * 4.2f}, {6, 16.6f, s * 4.4f}, 0.9f, 0.8f, piel, 8);
        cilindro(b, {-4.2f, 13.4f, s * 2.0f}, {0.8f, 12.2f, s * 4.0f}, 1.4f, 1.2f, vaquero, 8);
        cilindro(b, {0.8f, 12.2f, s * 4.0f}, {-0.6f, 7.2f, s * 4.2f}, 1.2f, 1.0f, vaquero, 8);
        elipsoide(b, trasl(0.1f, 6.8f, s * 4.2f), {2.3f, 1.2f, 1.3f}, negro, 6, 8);
    }
    caja(b, trasl(-4.0f, 20.4f, 0) * rotZ(0.25f), {2.8f, 0.4f, 1.0f}, rojo);  // bufanda
}

static void construirLlave(Buf& b) {  // llave de cuerda del juguete
    V3 oro{0.95f, 0.78f, 0.28f};
    cilindro(b, {0, 0, 0}, {0, 0, 4.2f}, 0.8f, 0.8f, oro, 8);
    for (float x : {-2.5f, 2.5f}) toro(b, trasl(x, 0, 5.4f) * rotX(PI / 2), 1.9f, 0.65f, oro, 14, 6);
}

// ----- Serpiente -----
static void construirCabeza(Buf& b) {
    V3 verde{0.24f, 0.47f, 0.17f}, oscuro{0.10f, 0.19f, 0.07f}, vientre{0.85f, 0.76f, 0.42f};
    V3 negro{0.03f, 0.03f, 0.02f};
    elipsoide(b, trasl(0, 0, 0), {21, 12.5f, 17}, verde, 14, 20);
    elipsoide(b, trasl(13, -1.5f, 0), {15, 8.5f, 11.5f}, verde, 12, 18);
    elipsoide(b, trasl(6, -6.5f, 0), {19, 6, 13}, vientre, 10, 16);
    elipsoide(b, trasl(-3, 10, 0), {15, 3.6f, 5}, oscuro, 8, 12);
    for (float s : {-1.f, 1.f}) {
        esfera(b, {10, 6.5f, s * 12.5f}, 5.2f, {1.0f, 0.82f, 0.08f}, 10, 14);
        elipsoide(b, trasl(11.4f, 6.8f, s * 16.8f), {1.2f, 4.0f, 1.4f}, negro, 8, 8);
        esfera(b, {12.6f, 8.6f, s * 17.4f}, 0.8f, {1, 1, 1}, 4, 6);
        elipsoide(b, trasl(9, 11.6f, s * 11.6f) * rotX(s * 0.35f), {8, 2.2f, 4.5f}, oscuro, 6, 10);
        esfera(b, {27, 1.2f, s * 3.8f}, 1.4f, negro, 6, 8);
        cilindro(b, {20.5f, -7, s * 6}, {22, -16, s * 6}, 1.9f, 0.1f, {0.98f, 0.97f, 0.90f}, 8);
    }
}

static void construirLengua(Buf& b) {
    V3 roja{0.86f, 0.08f, 0.16f};
    cilindro(b, {0, 0, 0}, {13, 0, 0}, 1.1f, 0.9f, roja, 7);
    for (float s : {-1.f, 1.f}) cilindro(b, {13, 0, 0}, {20, 0.6f, s * 4}, 0.9f, 0.15f, roja, 6);
}

static void construirEstrella(Buf& b) {
    V3 col{1.0f, 0.90f, 0.18f};
    for (int i = 0; i < 10; ++i) {
        float a0 = TAU * i / 10, a1 = TAU * (i + 1) / 10;
        float r0 = i % 2 ? 2.6f : 6.2f, r1 = i % 2 ? 6.2f : 2.6f;
        V3 p0{std::cos(a0) * r0, std::sin(a0) * r0, 0}, p1{std::cos(a1) * r1, std::sin(a1) * r1, 0};
        for (float z : {-1.2f, 1.2f}) triPlano(b, {0, 0, z}, p0, p1, {0, 0, 0}, col);
    }
}

// ----- Hormigas (más grandes que la moto) -----
static void construirHormiga(Buf& b, float fase) {
    V3 cuerpo{0.20f, 0.09f, 0.05f}, pata{0.13f, 0.06f, 0.04f};
    elipsoide(b, trasl(-14, 11, 0) * rotZ(0.18f), {11, 8, 8}, cuerpo);
    esfera(b, {-2.5f, 9.5f, 0}, 2.4f, pata);
    elipsoide(b, trasl(3.5f, 10.5f, 0), {6.8f, 4.6f, 4.6f}, cuerpo);
    elipsoide(b, trasl(14, 12, 0), {6.4f, 5.8f, 6.4f}, cuerpo);
    for (float s : {-1.f, 1.f}) {
        esfera(b, {17.5f, 14, s * 4.6f}, 1.8f, {0.02f, 0.02f, 0.02f});
        cilindro(b, {17, 16, s * 2.5f}, {21, 23, s * 6}, 0.6f, 0.5f, pata, 5);
        cilindro(b, {21, 23, s * 6}, {29, 18, s * 9}, 0.5f, 0.4f, pata, 5);
        cilindro(b, {18.5f, 9, s * 3}, {24, 8, s * 0.8f}, 1.0f, 0.2f, pata, 5);
        for (int i = 0; i < 3; ++i) {
            float paso = ((i + (s > 0 ? 1 : 0)) % 2 ? 1.f : -1.f) * fase * 4.f;
            V3 cadera{6.5f - i * 3.f, 9, s * 3.f};
            V3 rodilla{13.f - i * 11.f + paso * 0.5f, 16, s * 12.f};
            V3 pie{17.f - i * 15.f + paso, 0.5f, s * 17.f};
            cilindro(b, cadera, rodilla, 1.3f, 1.0f, pata, 6);
            cilindro(b, rodilla, pie, 1.0f, 0.55f, pata, 6);
        }
    }
}

// ----------------------------------------------------------------------------
//  7. ESTADO DEL JUEGO
// ----------------------------------------------------------------------------
struct Moto {
    V3 p{cfg::INICIO_X, 0.f, cfg::INICIO_Z};
    V3 v{};
    float yaw = 0.f, turbo = 100.f, dodgeT = 0.f, reboteT = 0.f, subida = 0.f;
    float roll = 0.f, pitch = 0.f, rueda = 0.f, llave = 0.f;
    bool suelo = true, dodgeUsado = false, turboActivo = false, agotado = false, derrape = false;
};

enum class EstadoSerp { Oculta, Emergiendo, Persiguiendo, Aturdida };

struct Serpiente {
    EstadoSerp estado = EstadoSerp::Oculta;
    V3 cab{}, madriguera{};
    V3 seg[cfg::SEGMENTOS]{};
    std::deque<V3> rastro;
    float yaw = 0.f, yawVisual = 0.f, t = 0.f;
    int pasosAturdida = 0;
};

struct Particula {
    V3 p, v, c;
    float vida, vidaMax, tam, grav, alfa;
};
struct Marca {
    V3 a, b;
    float vida;
};

enum class Pantalla { Inicio, Jugando, Victoria, Derrota };

struct Entrada {
    bool acel = false, freno = false, izq = false, der = false;
    bool derrape = false, turbo = false, salto = false, atras = false;
};

struct Juego {
    Pantalla pantalla = Pantalla::Inicio;
    Moto moto;
    Serpiente serp;
    std::vector<Particula> particulas;
    std::deque<Marca> marcas;
    float tiempo = 0.f, reloj = 0.f, sacudida = 0.f, mensajeT = 0.f;
    std::string mensaje;
    int tackles = 0;
    bool pausa = false;
};

struct Camara {
    V3 ojo{-45, 60, 350}, obj{95, 8, 350}, arriba{0, 1, 0};
    float yaw = 0.f, altura = 0.f, fov = 1.05f;
    int modo = 0;  // 0 persecución, 1 panorámica, 2 cenital
};

static Juego J;
static Camara cam;
static Entrada entrada;

static void emitir(V3 p, V3 v, V3 c, float vida, float tam, float grav = 0.f, float alfa = 0.8f) {
    if (J.particulas.size() < 700) J.particulas.push_back({p, v, c, vida, vida, tam, grav, alfa});
}

static void polvo(V3 p, int n, float fuerza) {
    for (int i = 0; i < n; ++i) {
        V3 v{azar.entre(-1, 1) * fuerza, azar.entre(0.1f, 0.8f) * fuerza, azar.entre(-1, 1) * fuerza};
        emitir(p + V3{azar.entre(-4, 4), 2, azar.entre(-4, 4)}, v, {0.72f, 0.62f, 0.45f},
               azar.entre(0.3f, 0.7f), azar.entre(2, 5), 60.f, 0.6f);
    }
}

static void anunciar(const std::string& texto, float segundos) {
    J.mensaje = texto;
    J.mensajeT = segundos;
}

static void cambiarPantalla(Pantalla p) {
    J.pantalla = p;
    // Mientras se juega, el navegador pide confirmación antes de cerrar la pestaña (Ctrl+W)
    EM_ASM({ Module['jugando'] = !!$0; }, p == Pantalla::Jugando ? 1 : 0);
}

static void reiniciar() {
    J.moto = Moto{};
    J.serp = Serpiente{};
    J.particulas.clear();
    J.marcas.clear();
    J.tiempo = 0.f;
    J.sacudida = 0.f;
    J.tackles = 0;
    J.pausa = false;
    entrada.salto = false;
    cam.yaw = 0.f;
    cam.altura = 0.f;
    audio.callar();
    cambiarPantalla(Pantalla::Jugando);
    anunciar("¡CRUZA EL PATIO!", 1.4f);
}

// ----------------------------------------------------------------------------
//  8. FÍSICA DE LA MOTO
// ----------------------------------------------------------------------------
static void actualizarMoto(Entrada& e) {
    const float dt = cfg::DT;
    Moto& m = J.moto;
    m.reboteT = std::max(0.f, m.reboteT - dt);
    m.dodgeT = std::max(0.f, m.dodgeT - dt);
    const bool libre = m.reboteT <= 0.f;  // tras un tackle no hay empuje un instante
    m.derrape = e.derrape && m.suelo;

    // Turbo autorrecargable
    m.turboActivo = libre && e.turbo && m.turbo > 0.f && (!m.agotado || m.turbo >= 10.f);
    if (m.turboActivo) {
        m.agotado = false;
        m.turbo -= cfg::TURBO_GASTO * dt;
        if (m.turbo <= 0.f) {
            m.turbo = 0.f;
            m.agotado = true;
        }
    } else {
        m.turbo = std::min(100.f, m.turbo + cfg::TURBO_RECARGA * (m.derrape ? 2.f : 1.f) * dt);
    }

    // Salto y Flip / Dodge
    if (e.salto) {
        e.salto = false;
        if (m.suelo) {
            m.suelo = false;
            m.dodgeUsado = false;
            m.v.y = cfg::SALTO;
            audio.tocar(S_SALTO);
            polvo(m.p, 10, 40.f);
        } else if (!m.dodgeUsado) {
            m.dodgeUsado = true;
            m.dodgeT = cfg::DODGE_DUR;
            V3 f = dirYaw(m.yaw);
            float rapidez = clampf(dot(m.v, f) + 130.f, cfg::DODGE_VEL, 370.f);
            m.v = f * rapidez;
            m.v.y = 75.f;
            audio.tocar(S_FLIP);
            for (int i = 0; i < 18; ++i)
                emitir(m.p + V3{0, 12, 0},
                       f * -azar.entre(30, 110) + V3{azar.entre(-45, 45), azar.entre(-30, 45), azar.entre(-45, 45)},
                       {0.75f, 0.92f, 1.0f}, 0.35f, 2.6f);
        }
    }

    const float giro = (e.der ? 1.f : 0.f) - (e.izq ? 1.f : 0.f);
    V3 f = dirYaw(m.yaw);

    if (m.suelo) {
        float vfPrevia = dot(m.v, f);
        float factor = clampf(std::sqrt(m.v.x * m.v.x + m.v.z * m.v.z) / 55.f, 0.f, 1.f);
        if (m.derrape) factor = std::max(factor, 0.5f);
        float sentido = vfPrevia < -8.f ? -1.f : 1.f;
        m.yaw += giro * (m.derrape ? cfg::GIRO_DERRAPE : cfg::GIRO) * factor * sentido * dt;

        f = dirYaw(m.yaw);
        V3 lado{-f.z, 0, f.x};
        float vf = dot(m.v, f), vl = dot(m.v, lado);
        if (m.turboActivo) {
            if (vf < cfg::VEL_TURBO) vf = std::min(cfg::VEL_TURBO, vf + cfg::ACEL_TURBO * dt);
        } else if (libre && e.acel) {
            if (vf < cfg::VEL_BASE) vf = std::min(cfg::VEL_BASE, vf + cfg::ACEL * dt);
        } else if (libre && e.freno) {
            if (vf > 0.f) vf = std::max(0.f, vf - cfg::FRENADA * dt);
            else vf = std::max(-cfg::VEL_REVERSA, vf - cfg::ACEL * 0.6f * dt);
        } else {
            float fr = cfg::RODADURA * dt * (m.derrape ? 0.5f : 1.f);
            vf = vf > 0.f ? std::max(0.f, vf - fr) : std::min(0.f, vf + fr);
        }
        // El exceso de velocidad (turbo, flip) se pierde poco a poco: inercia
        if (!m.turboActivo && vf > cfg::VEL_BASE) vf = std::max(cfg::VEL_BASE, vf - 150.f * dt);
        vl *= std::exp(-(m.derrape ? cfg::AGARRE_DERRAPE : cfg::AGARRE) * dt);
        m.v.x = f.x * vf + lado.x * vl;
        m.v.z = f.z * vf + lado.z * vl;
        m.v.y = 0.f;
        float rapidez = std::sqrt(m.v.x * m.v.x + m.v.z * m.v.z);
        float limite = (m.turboActivo ? cfg::VEL_TURBO : cfg::VEL_BASE) * 1.12f;
        if (rapidez > limite) {
            float k = std::max(limite, rapidez - 220.f * dt) / rapidez;
            m.v.x *= k;
            m.v.z *= k;
        }
    } else {
        m.yaw += giro * 2.8f * dt;  // orientar la moto en el aire
        f = dirYaw(m.yaw);
        m.v.y -= cfg::GRAVEDAD * (m.dodgeT > 0.f ? 0.35f : 1.f) * dt;
        if (m.turboActivo) {
            // sustentación vertical y algo de empuje
            if (m.v.y < 140.f) m.v.y = std::min(140.f, m.v.y + cfg::SUSTENTACION * dt);
            V3 vh{m.v.x, 0, m.v.z};
            float antes = len(vh);
            vh += f * (cfg::ACEL_TURBO * 0.6f * dt);
            float limite = std::max(antes, cfg::VEL_TURBO);
            if (len(vh) > limite) vh = norm(vh) * limite;
            m.v.x = vh.x;
            m.v.z = vh.z;
        }
    }

    m.p.x += m.v.x * dt;
    m.p.z += m.v.z * dt;

    // Límites del patio
    if (m.p.x < 10.f) { m.p.x = 10.f; if (m.v.x < 0) m.v.x *= -0.35f; }
    if (m.p.x > cfg::PATIO_X - 10.f) { m.p.x = cfg::PATIO_X - 10.f; if (m.v.x > 0) m.v.x *= -0.35f; }
    if (m.p.z < 10.f) { m.p.z = 10.f; if (m.v.z < 0) m.v.z *= -0.35f; }
    if (m.p.z > cfg::PATIO_Z - 10.f) { m.p.z = cfg::PATIO_Z - 10.f; if (m.v.z > 0) m.v.z *= -0.35f; }

    // Choque con piedras (se pueden saltar)
    for (const Piedra& s : PIEDRAS) {
        float dx = m.p.x - s.x, dz = m.p.z - s.z;
        float d = std::sqrt(dx * dx + dz * dz), minimo = s.r + 6.f;
        if (d < minimo && d > 0.01f && m.p.y < s.alto - 5.f) {
            float nx = dx / d, nz = dz / d;
            m.p.x = s.x + nx * minimo;
            m.p.z = s.z + nz * minimo;
            float vn = m.v.x * nx + m.v.z * nz;
            if (vn < 0.f) {
                m.v.x -= 1.4f * vn * nx;
                m.v.z -= 1.4f * vn * nz;
                if (vn < -60.f) {
                    J.sacudida = std::max(J.sacudida, 4.f);
                    audio.tocar(S_GOLPE);
                    polvo(m.p, 8, 45.f);
                }
            }
        }
    }

    // Suelo, rampas y aterrizaje
    float gh = alturaSuelo(m.p.x, m.p.z, m.p.y);
    if (m.suelo) {
        if (gh >= m.p.y - 2.5f) {
            m.subida = mixf(m.subida, (gh - m.p.y) / dt, 0.25f);
            m.p.y = gh;
        } else {  // sale despedida desde el final de la rampa
            m.suelo = false;
            m.dodgeUsado = false;
            m.v.y = clampf(m.subida * 2.2f, 0.f, 230.f);
            m.subida = 0.f;
        }
    } else {
        m.p.y += m.v.y * dt;
        if (m.p.y > 135.f) { m.p.y = 135.f; m.v.y = std::min(m.v.y, 0.f); }
        if (m.p.y <= gh && m.v.y <= 0.f) {
            if (m.v.y < -150.f) {
                audio.tocar(S_ATERRIZA);
                polvo({m.p.x, gh, m.p.z}, 12, 50.f);
                J.sacudida = std::max(J.sacudida, 1.6f);
            }
            m.p.y = gh;
            m.v.y = 0.f;
            m.suelo = true;
            m.dodgeUsado = false;
            m.subida = 0.f;
        }
    }

    // Animación
    float vf = dot(m.v, dirYaw(m.yaw));
    float rollObj = giro * clampf(std::fabs(vf) / cfg::VEL_BASE, 0.f, 1.3f) * (m.derrape ? 0.55f : 0.30f);
    m.roll = mixf(m.roll, rollObj, 10.f * dt);
    float pitchObj;
    if (!m.suelo) pitchObj = clampf(m.v.y * 0.0015f, -0.35f, 0.35f);
    else pitchObj = std::atan2(m.subida, std::max(40.f, std::fabs(vf))) + (m.turboActivo ? 0.15f : 0.f);
    m.pitch = mixf(m.pitch, pitchObj, 12.f * dt);
    m.rueda += vf * dt / 6.1f;
    m.llave += (std::fabs(vf) * 0.05f + 1.5f) * dt;

    // Efectos
    if (m.turboActivo) {
        V3 cola = m.p + f * -15.f + V3{f.z * 4.1f, 8.6f, -f.x * 4.1f};
        for (int i = 0; i < 2; ++i) {
            V3 v = f * -azar.entre(60, 130) + V3{azar.entre(-14, 14), azar.entre(-8, 18), azar.entre(-14, 14)};
            V3 c = azar.uno() < 0.5f ? V3{1.0f, 0.55f, 0.05f} : V3{1.0f, 0.88f, 0.25f};
            emitir(cola, v, c, azar.entre(0.10f, 0.28f), azar.entre(2.0f, 4.2f), 0.f, 0.95f);
        }
    }
    float rapidez = std::sqrt(m.v.x * m.v.x + m.v.z * m.v.z);
    if (m.suelo && m.derrape && rapidez > 45.f) {
        V3 atras = m.p + f * -9.5f;
        if (azar.uno() < 0.35f)
            emitir(atras + V3{0, 2, 0}, {azar.entre(-18, 18), azar.entre(8, 30), azar.entre(-18, 18)},
                   {0.88f, 0.86f, 0.82f}, 0.55f, azar.entre(3, 6), 0.f, 0.45f);
        if (J.marcas.empty() || len(J.marcas.back().b - atras) > 4.f) {
            V3 desde = J.marcas.empty() || len(J.marcas.back().b - atras) > 18.f ? atras - f * 4.f : J.marcas.back().b;
            J.marcas.push_back({desde, atras, 5.f});
            if (J.marcas.size() > 260) J.marcas.pop_front();
        }
    } else if (m.suelo && rapidez > 60.f && azar.uno() < 0.10f) {
        polvo(m.p + f * -9.f, 1, 18.f);
    }
}

// ----------------------------------------------------------------------------
//  9. SERPIENTE: IA, CUERPO ARTICULADO Y TACKLE
// ----------------------------------------------------------------------------
static float radioSeg(int i) {
    return mixf(16.f, 5.f, std::pow(static_cast<float>(i) / (cfg::SEGMENTOS - 1), 1.3f));
}

// Los 20 segmentos se colocan sobre el rastro que dejó la cabeza
static void colocarSegmentos() {
    Serpiente& s = J.serp;
    if (s.rastro.empty() || len(s.cab - s.rastro.front()) >= 2.f) s.rastro.push_front(s.cab);
    float objetivo = cfg::SEPARACION, recorrido = 0.f;
    int i = 0;
    V3 previo = s.cab;
    size_t k = 0;
    for (; k < s.rastro.size() && i < cfg::SEGMENTOS; ++k) {
        V3 q = s.rastro[k];
        float d = len(q - previo);
        while (d > 1e-4f && recorrido + d >= objetivo && i < cfg::SEGMENTOS) {
            V3 p = mix(previo, q, (objetivo - recorrido) / d);
            s.seg[i] = {p.x, p.y - (cfg::RADIO_CABEZA - radioSeg(i)), p.z};
            ++i;
            objetivo += cfg::SEPARACION;
        }
        recorrido += d;
        previo = q;
    }
    for (; i < cfg::SEGMENTOS; ++i) s.seg[i] = {previo.x, previo.y - (cfg::RADIO_CABEZA - radioSeg(i)), previo.z};
    if (s.rastro.size() > k + 12) s.rastro.resize(k + 12);
}

static void aparecerSerpiente() {
    Serpiente& s = J.serp;
    const Moto& m = J.moto;
    float hz = m.p.z > 350.f ? 80.f : 620.f;  // sale por el lado contrario al jugador
    float hx = clampf(m.p.x + 250.f, 320.f, 650.f);
    s.madriguera = {hx, 0, hz};
    s.yaw = s.yawVisual = std::atan2(m.p.z - hz, m.p.x - hx);
    s.cab = {hx, -cfg::RADIO_CABEZA * 2.f, hz};
    s.rastro.clear();
    for (int i = 0; i < 140; ++i) s.rastro.push_back({hx, s.cab.y - i * 3.f, hz});
    colocarSegmentos();
    s.estado = EstadoSerp::Emergiendo;
    s.t = 0.f;
    J.sacudida = 11.f;
    audio.tocar(S_SERPIENTE);
    anunciar("¡UNA SERPIENTE GIGANTE!", 2.0f);
}

static void actualizarSerpiente() {
    const float dt = cfg::DT;
    Serpiente& s = J.serp;
    const Moto& m = J.moto;
    s.t += dt;

    if (s.estado == EstadoSerp::Emergiendo) {
        J.sacudida = std::max(J.sacudida, 2.6f);
        if (azar.uno() < 0.45f) polvo(s.madriguera, 2, 90.f);
        if (s.t > 0.35f) {
            float k = suave((s.t - 0.35f) / 0.85f);
            float deseado = std::atan2(m.p.z - s.cab.z, m.p.x - s.cab.x);
            s.yaw += clampf(envolver(deseado - s.yaw), -2.f * dt, 2.f * dt);
            s.yawVisual = s.yaw;
            s.cab.y = mixf(-cfg::RADIO_CABEZA * 2.f, cfg::RADIO_CABEZA, k) + 34.f * std::sin(PI * k);
            V3 f = dirYaw(s.yaw);
            s.cab.x += f.x * 60.f * dt * k;
            s.cab.z += f.z * 60.f * dt * k;
            colocarSegmentos();
        }
        if (s.t >= 1.2f) s.estado = EstadoSerp::Persiguiendo;
    } else if (s.estado == EstadoSerp::Persiguiendo) {
        float dx = m.p.x - s.cab.x, dz = m.p.z - s.cab.z;
        float dist = std::sqrt(dx * dx + dz * dz);
        V3 obj = m.p;
        if (dist > 60.f) {  // anticipa la trayectoria
            float adelanto = clampf(dist / cfg::SERP_VEL * 0.55f, 0.f, 0.75f);
            obj.x += m.v.x * adelanto;
            obj.z += m.v.z * adelanto;
        }
        obj.x = clampf(obj.x, 14.f, cfg::PATIO_X - 14.f);
        obj.z = clampf(obj.z, 14.f, cfg::PATIO_Z - 14.f);
        float deseado = std::atan2(obj.z - s.cab.z, obj.x - s.cab.x);
        float maxGiro = (dist < 90.f ? 4.4f : 2.7f) * dt;
        s.yaw += clampf(envolver(deseado - s.yaw), -maxGiro, maxGiro);
        float amp = 0.40f * clampf((dist - 45.f) / 120.f, 0.f, 1.f);
        float onda = std::sin(s.t * 7.5f) * amp;
        float vel = cfg::SERP_VEL / (1.f - amp * amp * 0.25f);  // compensa el zigzag
        V3 f = dirYaw(s.yaw + onda);
        s.yawVisual = s.yaw + onda * 0.7f;
        s.cab.x = clampf(s.cab.x + f.x * vel * dt, 12.f, cfg::PATIO_X - 12.f);
        s.cab.z = clampf(s.cab.z + f.z * vel * dt, 12.f, cfg::PATIO_Z - 12.f);
        s.cab.y = mixf(s.cab.y, cfg::RADIO_CABEZA + domoPiedra(s.cab.x, s.cab.z) * 0.75f, 8.f * dt);
        colocarSegmentos();
        if (azar.uno() < 0.18f) polvo({s.cab.x, 0, s.cab.z}, 1, 20.f);
    } else if (s.estado == EstadoSerp::Aturdida) {
        s.cab.y = mixf(s.cab.y, cfg::RADIO_CABEZA + domoPiedra(s.cab.x, s.cab.z) * 0.75f, 5.f * dt);
        if (--s.pasosAturdida <= 0) {
            s.pasosAturdida = 0;
            s.estado = EstadoSerp::Persiguiendo;
            audio.tocar(S_DESPIERTA);
        }
    }
}

static void hacerTackle(V3 centro) {
    Serpiente& s = J.serp;
    Moto& m = J.moto;
    s.estado = EstadoSerp::Aturdida;
    s.pasosAturdida = static_cast<int>(std::lround(cfg::ATURDIDA_SEG / cfg::DT));  // 2.0 s exactos

    V3 n = norm(V3{m.p.x - centro.x, 0, m.p.z - centro.z});
    if (len(n) < 0.5f) n = dirYaw(m.yaw) * -1.f;
    m.v = n * 160.f;  // rebote hacia atrás
    m.v.y = 130.f;
    m.p += n * 6.f;
    m.suelo = false;
    m.dodgeT = 0.f;
    m.dodgeUsado = false;
    m.reboteT = 0.32f;
    m.turbo = 100.f;  // recarga instantánea
    m.agotado = false;
    m.turboActivo = false;

    ++J.tackles;
    J.sacudida = 10.f;
    for (int i = 0; i < 50; ++i) {
        V3 v{azar.entre(-150, 150), azar.entre(-20, 170), azar.entre(-150, 150)};
        V3 c = azar.uno() < 0.5f ? V3{1.0f, 0.95f, 0.35f} : V3{0.55f, 0.85f, 1.0f};
        emitir(centro + V3{0, 8, 0}, v, c, azar.entre(0.25f, 0.7f), azar.entre(2.5f, 5.5f), 220.f, 1.f);
    }
    audio.tocar(S_TACKLE);
    anunciar("¡TACKLE!  TURBO 100%", 1.3f);
}

static void colisionesSerpiente() {
    Serpiente& s = J.serp;
    Moto& m = J.moto;
    const V3 centroMoto = m.p + V3{0, 10, 0};
    const bool atacando = m.dodgeT > 0.f || m.turboActivo;

    int golpe = -2;  // -2 nada, -1 cabeza, 0..19 segmento
    if (len(centroMoto - s.cab) < cfg::RADIO_CABEZA + cfg::RADIO_MOTO) {
        golpe = -1;
    } else {
        for (int i = 0; i < cfg::SEGMENTOS; ++i) {
            if (s.seg[i].y > -radioSeg(i) * 0.5f && len(centroMoto - s.seg[i]) < radioSeg(i) + cfg::RADIO_MOTO) {
                golpe = i;
                break;
            }
        }
    }
    if (golpe == -2) return;

    const V3 c = golpe < 0 ? s.cab : s.seg[golpe];
    const float r = golpe < 0 ? cfg::RADIO_CABEZA : radioSeg(golpe);
    if (c.y < -r * 0.5f) return;  // todavía bajo tierra

    if (atacando && s.estado != EstadoSerp::Aturdida) {
        hacerTackle(c);
        return;
    }
    V3 dif = centroMoto - c;
    if (golpe == -1 && !atacando && s.estado == EstadoSerp::Persiguiendo) {
        if (len(dif) < r + cfg::RADIO_MOTO * 0.65f) {  // mordisco
            cambiarPantalla(Pantalla::Derrota);
            J.sacudida = 14.f;
            audio.callar();
            audio.tocar(S_DERROTA);
            polvo(m.p, 40, 100.f);
        }
        return;
    }
    // El cuerpo (y la cabeza aturdida) es sólido
    if (dif.y > r * 0.65f) {
        if (m.v.y <= 0.f) {  // rebota sobre el lomo
            m.v.y = 130.f;
            m.suelo = false;
            m.dodgeUsado = false;
            audio.tocar(S_ATERRIZA);
        }
        return;
    }
    V3 n{dif.x, 0, dif.z};
    n = len(n) < 0.01f ? dirYaw(m.yaw) * -1.f : norm(n);
    float necesario = std::sqrt(std::max(0.f, (r + cfg::RADIO_MOTO) * (r + cfg::RADIO_MOTO) - dif.y * dif.y));
    m.p.x = c.x + n.x * necesario;
    m.p.z = c.z + n.z * necesario;
    float vn = m.v.x * n.x + m.v.z * n.z;
    if (vn < 0.f) {
        m.v.x -= 1.35f * vn * n.x;
        m.v.z -= 1.35f * vn * n.z;
        if (vn < -55.f) {
            J.sacudida = std::max(J.sacudida, 4.f);
            audio.tocar(S_GOLPE);
        }
    }
}

// Un paso fijo de simulación
static void pasoJuego(Entrada& e) {
    const float dt = cfg::DT;
    if (J.pausa) {
        e.salto = false;
        return;
    }
    J.reloj += dt;
    J.sacudida *= std::exp(-5.f * dt);
    J.mensajeT = std::max(0.f, J.mensajeT - dt);
    for (size_t i = 0; i < J.particulas.size();) {
        Particula& p = J.particulas[i];
        p.vida -= dt;
        if (p.vida <= 0.f) {
            J.particulas[i] = J.particulas.back();
            J.particulas.pop_back();
            continue;
        }
        p.v.y -= p.grav * dt;
        p.p += p.v * dt;
        p.v = p.v * (1.f - 1.6f * dt);
        ++i;
    }
    for (Marca& mk : J.marcas) mk.vida -= dt;
    while (!J.marcas.empty() && J.marcas.front().vida <= 0.f) J.marcas.pop_front();

    if (J.pantalla != Pantalla::Jugando) {
        e.salto = false;
        return;
    }
    J.tiempo += dt;
    actualizarMoto(e);
    if (J.serp.estado == EstadoSerp::Oculta && J.moto.p.x > cfg::APARICION_X) aparecerSerpiente();
    if (J.serp.estado != EstadoSerp::Oculta) {
        actualizarSerpiente();
        colisionesSerpiente();
    }
    if (J.pantalla == Pantalla::Jugando && J.moto.p.x >= cfg::META_X) {
        cambiarPantalla(Pantalla::Victoria);
        audio.callar();
        audio.tocar(S_VICTORIA);
        for (int i = 0; i < 160; ++i) {
            V3 c{azar.entre(0.2f, 1.f), azar.entre(0.2f, 1.f), azar.entre(0.2f, 1.f)};
            emitir(J.moto.p + V3{0, 20, 0}, {azar.entre(-120, 120), azar.entre(60, 260), azar.entre(-120, 120)}, c,
                   azar.entre(1.0f, 2.4f), azar.entre(2.5f, 5.f), 170.f, 1.f);
        }
    }
}

// ----------------------------------------------------------------------------
//  10. SHADERS Y MALLAS
// ----------------------------------------------------------------------------
static const char* VS_ESCENA = R"(#version 300 es
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNor;
layout(location=2) in vec3 aCol;
layout(location=3) in float aExtra;
uniform mat4 uModelo, uVP, uLuzVP;
uniform float uTiempo;
uniform int uModo;
out vec3 vMundo, vNor, vCol;
out vec4 vLuz;
out float vExtra;
void main() {
    vec4 w = uModelo * vec4(aPos, 1.0);
    if (uModo == 0 && aExtra > 0.0) {
        float f = uTiempo * 1.7 + w.x * 0.041 + w.z * 0.057;
        w.x += sin(f) * aExtra;
        w.z += cos(f * 0.8) * aExtra * 0.6;
    }
    vMundo = w.xyz;
    vNor = mat3(uModelo) * aNor;
    vCol = aCol;
    vExtra = aExtra;
    vLuz = uLuzVP * w;
    gl_Position = uVP * w;
}
)";

static const char* FS_ESCENA = R"(#version 300 es
precision highp float;
precision highp sampler2DShadow;
in vec3 vMundo, vNor, vCol;
in vec4 vLuz;
in float vExtra;
uniform sampler2DShadow uSombra;
uniform vec3 uCam, uSol;
uniform vec4 uTinte;
uniform vec2 uNiebla;
uniform float uTiempo, uBrillo;
uniform int uModo;          // 0 objetos, 1 suelo, 2 sin luz (partículas y marcas)
out vec4 oColor;

float azar(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
float ruido(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(azar(i), azar(i + vec2(1, 0)), f.x),
               mix(azar(i + vec2(0, 1)), azar(i + vec2(1, 1)), f.x), f.y);
}

float sombra() {
    vec3 p = vLuz.xyz / vLuz.w * 0.5 + 0.5;
    if (p.x < 0.0 || p.x > 1.0 || p.y < 0.0 || p.y > 1.0 || p.z > 1.0) return 1.0;
    float t = 1.0 / 2048.0, s = 0.0;
    for (int x = -1; x <= 1; x++)
        for (int y = -1; y <= 1; y++)
            s += texture(uSombra, vec3(p.xy + vec2(x, y) * t, p.z - 0.0007));
    return s / 9.0;
}

vec3 colorSuelo(vec2 p) {
    float g = ruido(p * 0.35) * 0.45 + ruido(p * 0.09) * 0.35 + ruido(p * 0.022) * 0.2;
    bool dentro = p.x > -34.0 && p.x < 934.0 && p.y > -26.0 && p.y < 726.0;
    if (!dentro) {
        vec3 t = mix(vec3(0.30, 0.21, 0.12), vec3(0.27, 0.42, 0.15), smoothstep(0.35, 0.65, ruido(p * 0.015)));
        return t * (0.7 + 0.6 * g);
    }
    vec3 col = mix(vec3(0.64, 0.55, 0.43), vec3(0.72, 0.64, 0.52), azar(floor(p / 100.0)));
    col *= 0.78 + 0.44 * g;
    col *= 1.0 - 0.14 * step(0.77, ruido(p * 0.9));
    col += 0.09 * step(0.84, ruido(p * 0.55 + 7.0));
    vec2 d = abs(p - 100.0 * floor(p / 100.0 + 0.5));          // juntas cada metro
    float junta = 1.0 - smoothstep(1.3, 2.8, min(d.x, d.y));
    vec3 musgo = mix(vec3(0.33, 0.27, 0.19), vec3(0.28, 0.39, 0.14), smoothstep(0.45, 0.7, ruido(p * 0.05)));
    col = mix(col, musgo, junta * 0.85);
    if (abs(p.x - 180.0) < 1.8 && fract(p.y / 24.0) < 0.55) col = mix(col, vec3(0.85, 0.18, 0.10), 0.7);
    if (abs(length(p - vec2(50.0, 350.0)) - 27.0) < 1.8) col = mix(col, vec3(0.97), 0.7);
    if (p.x >= 855.0 && p.x < 900.0) {                          // zona segura
        float r = step(0.5, fract((p.x + p.y) / 30.0));
        vec3 v = mix(vec3(0.16, 0.60, 0.24), vec3(0.46, 0.88, 0.40), r);
        col = mix(col, v, 0.76 + 0.14 * sin(uTiempo * 3.0));
        if (p.x < 858.0) col = vec3(0.96);
    }
    return col;
}

void main() {
    float dist = length(vMundo - uCam);
    if (uModo == 0 && dist < 46.0 && azar(gl_FragCoord.xy) > (dist - 26.0) / 20.0) discard;
    if (uModo == 2) { oColor = vec4(vCol, vExtra); return; }
    vec3 n = normalize(vNor);
    vec3 v = normalize(uCam - vMundo);
    if (uModo == 0 && dot(n, v) < -0.12) n = -n;                // superficies finas
    vec3 base = uModo == 1 ? colorSuelo(vMundo.xz) : vCol;
    float sol = max(dot(n, uSol), 0.0) * sombra();
    vec3 ambiente = mix(vec3(0.36, 0.30, 0.25), vec3(0.50, 0.57, 0.70), n.y * 0.5 + 0.5);
    vec3 c = base * (ambiente + vec3(1.08, 0.97, 0.80) * sol * 0.80);
    if (uModo == 0) c += vec3(0.16) * pow(max(dot(n, normalize(uSol + v)), 0.0), 36.0) * sol;
    c = mix(c, uTinte.rgb, uTinte.a);
    c += base * uBrillo;
    c = mix(c, vec3(0.78, 0.86, 0.93), smoothstep(uNiebla.x, uNiebla.y, dist));
    oColor = vec4(c, 1.0);
}
)";

static const char* FS_SOMBRA = R"(#version 300 es
precision mediump float;
void main() {}
)";

static const char* VS_HUD = R"(#version 300 es
layout(location=0) in vec2 aPos;
layout(location=1) in vec4 aCol;
out vec4 vCol;
void main() {
    vCol = aCol;
    gl_Position = vec4(aPos.x / 450.0 - 1.0, 1.0 - aPos.y / 350.0, 0.0, 1.0);
}
)";

static const char* FS_HUD = R"(#version 300 es
precision mediump float;
in vec4 vCol;
out vec4 oColor;
void main() { oColor = vCol; }
)";

static GLuint compilar(GLenum tipo, const char* fuente) {
    GLuint s = glCreateShader(tipo);
    glShaderSource(s, 1, &fuente, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        std::printf("Error de shader: %s\n", log);
    }
    return s;
}

static GLuint enlazar(const char* vs, const char* fs) {
    GLuint p = glCreateProgram();
    glAttachShader(p, compilar(GL_VERTEX_SHADER, vs));
    glAttachShader(p, compilar(GL_FRAGMENT_SHADER, fs));
    glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetProgramInfoLog(p, sizeof(log), nullptr, log);
        std::printf("Error al enlazar: %s\n", log);
    }
    return p;
}

struct Malla {
    GLuint vao = 0, vbo = 0;
    GLsizei n = 0;

    void crear() {
        glGenVertexArrays(1, &vao);
        glGenBuffers(1, &vbo);
        glBindVertexArray(vao);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        const int tamanos[4] = {3, 3, 3, 1};
        size_t desp = 0;
        for (int i = 0; i < 4; ++i) {
            glEnableVertexAttribArray(i);
            glVertexAttribPointer(i, tamanos[i], GL_FLOAT, GL_FALSE, sizeof(Vert), reinterpret_cast<void*>(desp));
            desp += tamanos[i] * sizeof(float);
        }
        glBindVertexArray(0);
    }
    void subir(const Buf& b, GLenum uso = GL_STATIC_DRAW) {
        if (!vao) crear();
        n = static_cast<GLsizei>(b.size());
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBufferData(GL_ARRAY_BUFFER, b.size() * sizeof(Vert), b.data(), uso);
    }
    void dibujar() const {
        if (!n) return;
        glBindVertexArray(vao);
        glDrawArrays(GL_TRIANGLES, 0, n);
    }
};

struct Uniformes {
    GLuint prog = 0;
    GLint modelo, vp, luzVP, tiempo, modo, sombra, cam, sol, tinte, niebla, brillo;
    void buscar(GLuint p) {
        prog = p;
        modelo = glGetUniformLocation(p, "uModelo");
        vp = glGetUniformLocation(p, "uVP");
        luzVP = glGetUniformLocation(p, "uLuzVP");
        tiempo = glGetUniformLocation(p, "uTiempo");
        modo = glGetUniformLocation(p, "uModo");
        sombra = glGetUniformLocation(p, "uSombra");
        cam = glGetUniformLocation(p, "uCam");
        sol = glGetUniformLocation(p, "uSol");
        tinte = glGetUniformLocation(p, "uTinte");
        niebla = glGetUniformLocation(p, "uNiebla");
        brillo = glGetUniformLocation(p, "uBrillo");
    }
};

static SDL_Window* ventana = nullptr;
static Uniformes uEscena, uSombraProg;
static GLuint progHud = 0, vaoHud = 0, vboHud = 0, fboSombra = 0, texSombra = 0;
static Malla mSuelo, mEscenario, mRueda, mChasis, mLlave, mCabeza, mLengua, mEstrella, mHormiga[2];
static Malla mCuerpo, mEfectos, mMadriguera;

static void iniciarGraficos() {
    uEscena.buscar(enlazar(VS_ESCENA, FS_ESCENA));
    uSombraProg.buscar(enlazar(VS_ESCENA, FS_SOMBRA));
    progHud = enlazar(VS_HUD, FS_HUD);

    glGenVertexArrays(1, &vaoHud);
    glGenBuffers(1, &vboHud);
    glBindVertexArray(vaoHud);
    glBindBuffer(GL_ARRAY_BUFFER, vboHud);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 6 * sizeof(float), nullptr);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, 6 * sizeof(float), reinterpret_cast<void*>(2 * sizeof(float)));
    glBindVertexArray(0);

    glGenTextures(1, &texSombra);
    glBindTexture(GL_TEXTURE_2D, texSombra);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, cfg::TAM_SOMBRA, cfg::TAM_SOMBRA, 0, GL_DEPTH_COMPONENT,
                 GL_UNSIGNED_INT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glGenFramebuffers(1, &fboSombra);
    glBindFramebuffer(GL_FRAMEBUFFER, fboSombra);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, texSombra, 0);
    const GLenum ninguno = GL_NONE;
    glDrawBuffers(1, &ninguno);
    glReadBuffer(GL_NONE);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    Buf b;
    V3 n{0, 1, 0}, blanco{1, 1, 1};
    tri(b, {-1800, 0, -1800}, {2700, 0, -1800}, {2700, 0, 2500}, n, n, n, blanco);
    tri(b, {-1800, 0, -1800}, {2700, 0, 2500}, {-1800, 0, 2500}, n, n, n, blanco);
    mSuelo.subir(b);
    b.clear(); construirEscenario(b); mEscenario.subir(b);
    b.clear(); construirRueda(b); mRueda.subir(b);
    b.clear(); construirChasis(b); mChasis.subir(b);
    b.clear(); construirLlave(b); mLlave.subir(b);
    b.clear(); construirCabeza(b); mCabeza.subir(b);
    b.clear(); construirLengua(b); mLengua.subir(b);
    b.clear(); construirEstrella(b); mEstrella.subir(b);
    b.clear(); construirHormiga(b, 1.f); mHormiga[0].subir(b);
    b.clear(); construirHormiga(b, -1.f); mHormiga[1].subir(b);
    b.clear();
    cilindro(b, {0, 0, 0}, {0, 0.8f, 0}, 25, 25, {0.07f, 0.05f, 0.03f}, 24);
    for (int i = 0; i < 16; ++i) {
        float a = TAU * i / 16;
        roca(b, {std::cos(a) * 27, 0, std::sin(a) * 27}, azar.entre(6, 10), azar.entre(4, 9),
             {0.40f, 0.28f, 0.16f}, 300u + i);
    }
    mMadriguera.subir(b);
}

// ----------------------------------------------------------------------------
//  11. RENDER 3D
// ----------------------------------------------------------------------------
struct Orden {
    const Malla* malla;
    M4 modelo;
    V3 tinte;
    float cantidadTinte;
    float brillo;
};

static V3 catmull(V3 p0, V3 p1, V3 p2, V3 p3, float t) {
    float t2 = t * t, t3 = t2 * t;
    return (p1 * 2.f + (p2 - p0) * t + (p0 * 2.f - p1 * 5.f + p2 * 4.f - p3) * t2 +
            (p1 * 3.f - p0 - p2 * 3.f + p3) * t3) * 0.5f;
}

// Tubo continuo que pasa por la cabeza y los 20 segmentos
static void construirCuerpo(Buf& b) {
    const Serpiente& s = J.serp;
    const int N = cfg::SEGMENTOS, SUB = 5, LADOS = 16;
    V3 pts[cfg::SEGMENTOS + 2];
    float rad[cfg::SEGMENTOS + 2];
    V3 f = dirYaw(s.yawVisual);
    pts[0] = s.cab - f * 7.f + V3{0, -2, 0};
    rad[0] = 14.5f;
    for (int i = 0; i < N; ++i) {
        pts[i + 1] = s.seg[i];
        rad[i + 1] = radioSeg(i);
    }
    V3 finalDir = norm(s.seg[N - 1] - s.seg[N - 2]);
    pts[N + 1] = s.seg[N - 1] + finalDir * 18.f;
    rad[N + 1] = 0.5f;

    std::vector<V3> centros;
    std::vector<float> radios;
    for (int k = 0; k <= N; ++k) {
        for (int j = 0; j < SUB; ++j) {
            float t = static_cast<float>(j) / SUB;
            centros.push_back(catmull(pts[std::max(0, k - 1)], pts[k], pts[k + 1], pts[std::min(N + 1, k + 2)], t));
            radios.push_back(mixf(rad[k], rad[k + 1], t) * (1.f + 0.07f * std::sin(PI * t)));
        }
    }
    centros.push_back(pts[N + 1]);
    radios.push_back(0.5f);

    V3 lado{-f.z, 0, f.x};
    std::vector<V3> anillo, normales, antAnillo, antNormales;
    const int total = static_cast<int>(centros.size());
    for (int m = 0; m < total; ++m) {
        V3 tang = norm(centros[std::min(total - 1, m + 1)] - centros[std::max(0, m - 1)]);
        V3 proy = lado - tang * dot(lado, tang);
        if (len(proy) > 0.05f) lado = norm(proy);
        V3 arriba = norm(cross(tang, lado));
        anillo.clear();
        normales.clear();
        for (int l = 0; l <= LADOS; ++l) {
            float a = TAU * l / LADOS;
            V3 nn = lado * std::cos(a) + arriba * std::sin(a);
            normales.push_back(nn);
            anillo.push_back(centros[m] + nn * radios[m]);
        }
        if (m > 0) {
            int seg = (m - 1) / SUB, paso = (m - 1) % SUB;
            for (int l = 0; l < LADOS; ++l) {
                float alto = std::sin(TAU * (l + 0.5f) / LADOS);
                V3 col{0.24f, 0.47f, 0.17f};
                if (alto < -0.5f) col = paso == 0 ? V3{0.62f, 0.54f, 0.28f} : V3{0.85f, 0.76f, 0.42f};
                else if (paso == 0) col = {0.13f, 0.26f, 0.09f};  // anillo de cada articulación
                else if (alto > 0.7f && paso >= 2 && paso <= 3) col = {0.09f, 0.16f, 0.06f};
                else if (alto > 0.2f && alto < 0.7f && paso == 2) col = {0.82f, 0.72f, 0.18f};
                else if (seg % 2) col = col * 1.14f;
                tri(b, antAnillo[l], anillo[l], anillo[l + 1], antNormales[l], normales[l], normales[l + 1], col);
                tri(b, antAnillo[l], anillo[l + 1], antAnillo[l + 1], antNormales[l], normales[l + 1],
                    antNormales[l + 1], col);
            }
        }
        antAnillo = anillo;
        antNormales = normales;
    }
}

static void actualizarCamara(float dt, bool mirarAtras) {
    const Moto& m = J.moto;
    cam.arriba = {0, 1, 0};
    float fovObj = 1.02f;

    if (J.pantalla == Pantalla::Inicio) {
        float a = J.reloj * 0.12f + 2.6f;
        cam.ojo = {450 + std::cos(a) * 600, 340, 350 + std::sin(a) * 560};
        cam.obj = {450, 0, 350};
        cam.fov = 0.85f;
        return;
    }
    if (J.pantalla != Pantalla::Jugando) {
        float a = J.reloj * 0.45f;
        cam.ojo = m.p + V3{std::cos(a) * 120, 72, std::sin(a) * 120};
        cam.obj = m.p + V3{0, 14, 0};
        cam.fov = 1.0f;
        return;
    }

    float yawObj = m.yaw + (mirarAtras ? PI : 0.f);
    float k = 1.f - std::exp(-(mirarAtras ? 14.f : 4.8f) * dt);
    cam.yaw += envolver(yawObj - cam.yaw) * k;
    cam.altura = mixf(cam.altura, m.p.y, 1.f - std::exp(-6.f * dt));
    if (m.turboActivo) fovObj = 1.16f;
    cam.fov = mixf(cam.fov, fovObj, 1.f - std::exp(-5.f * dt));

    if (cam.modo == 0) {
        V3 d = dirYaw(cam.yaw);
        V3 base{m.p.x, cam.altura, m.p.z};
        cam.ojo = base - d * 98.f + V3{0, 58, 0};
        cam.obj = base + d * 48.f + V3{0, 10, 0};
    } else if (cam.modo == 1) {
        cam.ojo = {m.p.x - 230, 300, m.p.z * 0.7f + 105};
        cam.obj = {m.p.x + 60, 0, m.p.z * 0.85f + 52};
        cam.fov = 0.90f;
    } else {
        cam.ojo = {450, 920, 350.5f};
        cam.obj = {450, 0, 350};
        cam.arriba = {0, 0, -1};
        cam.fov = 0.80f;
    }
}

static void dibujarCielo();

static M4 ultimaVista, ultimaVP;

static void dibujarMundo() {
    const Moto& m = J.moto;
    const Serpiente& s = J.serp;
    const float t = J.reloj;

    V3 sacudida{azar.entre(-1, 1), azar.entre(-1, 1), azar.entre(-1, 1)};
    float amp = J.pausa ? 0.f : J.sacudida * (cam.modo == 2 ? 1.8f : 0.55f);
    V3 ojo = cam.ojo + sacudida * amp;
    V3 obj = cam.obj + sacudida * (amp * 0.45f);
    M4 vista = mirar(ojo, obj, cam.arriba);
    M4 proy = perspectiva(cam.fov, static_cast<float>(cfg::ANCHO) / cfg::ALTO, 6.f, 4500.f);
    M4 vp = proy * vista;
    ultimaVista = vista;
    ultimaVP = vp;

    const V3 sol = norm(V3{-0.45f, 1.0f, 0.38f});
    const V3 centro{450, 0, 350};
    M4 luzVP = ortografica(-690, 690, -640, 640, 300, 2100) * mirar(centro + sol * 1100.f, centro, {0, 0, -1});

    // ----- Lista de objetos -----
    std::vector<Orden> ordenes;
    auto poner = [&](const Malla& malla, const M4& modelo, V3 tinte = {0, 0, 0}, float cant = 0.f, float brillo = 0.f) {
        ordenes.push_back({&malla, modelo, tinte, cant, brillo});
    };
    poner(mEscenario, identidad());

    // Moto (con flip de 360° durante el dodge)
    float flip = 0.f;
    if (m.dodgeT > 0.f) flip = -TAU * suave(1.f - m.dodgeT / cfg::DODGE_DUR);
    bool tumbada = J.pantalla == Pantalla::Derrota;
    M4 baseMoto = trasl(m.p) * rotY(-m.yaw) * rotX(tumbada ? 1.35f : m.roll) * trasl(0, 13, 0) *
                  rotZ(m.pitch + flip) * trasl(0, -13, 0);
    poner(mChasis, baseMoto);
    poner(mRueda, baseMoto * trasl(9.5f, 6.1f, 0) * rotZ(-m.rueda));
    poner(mRueda, baseMoto * trasl(-9.5f, 6.1f, 0) * rotZ(-m.rueda));
    poner(mLlave, baseMoto * trasl(-5.0f, 9.0f, 2.8f) * rotZ(m.llave * 3.f));

    // Hormigas paseando
    static const float H[][5] = {  // cx, cz, radioX, radioZ, velocidad
        {150, 258, 34, 22, 0.75f}, {470, 98, 92, 36, -0.42f}, {768, 585, 48, 58, 0.55f},
        {-95, 205, 30, 75, 0.40f}, {350, 655, 72, 20, -0.60f}};
    for (int i = 0; i < 5; ++i) {
        float a = t * H[i][4] + i * 1.7f;
        V3 p{H[i][0] + std::cos(a) * H[i][2], 0, H[i][1] + std::sin(a) * H[i][3]};
        float sentido = H[i][4] > 0 ? 1.f : -1.f;
        float yaw = std::atan2(std::cos(a) * H[i][3] * sentido, -std::sin(a) * H[i][2] * sentido);
        poner(mHormiga[static_cast<int>(t * 9 + i) % 2], trasl(p) * rotY(-yaw) * escala({1.15f, 1.15f, 1.15f}));
    }

    // Serpiente
    if (s.estado != EstadoSerp::Oculta) {
        bool aturdida = s.estado == EstadoSerp::Aturdida;
        V3 tinte{0.50f, 0.62f, 1.0f};
        float cant = aturdida ? 0.50f + 0.18f * std::sin(t * 14.f) : 0.f;
        Buf b;
        b.reserve(12000);
        construirCuerpo(b);
        mCuerpo.subir(b, GL_DYNAMIC_DRAW);
        poner(mCuerpo, identidad(), tinte, cant);
        float cabeceo = aturdida ? std::sin(t * 7.f) * 0.22f : std::sin(t * 6.f) * 0.05f;
        M4 cabeza = trasl(s.cab) * rotY(-s.yawVisual) * rotX(cabeceo);
        poner(mCabeza, cabeza, tinte, cant);
        float largo = aturdida ? 0.55f : std::max(0.f, std::sin(t * 9.f));
        if (largo > 0.02f)
            poner(mLengua, cabeza * trasl(26, -5.5f, 0) * rotZ(aturdida ? -0.7f : 0.f) * escala({largo, 1, 1}));
        poner(mMadriguera, trasl(s.madriguera));
        if (aturdida) {  // indicador: estrellas girando
            for (int i = 0; i < 5; ++i) {
                float a = t * 4.f + TAU * i / 5;
                V3 p = s.cab + V3{std::cos(a) * 25, 27 + std::sin(a * 2) * 3, std::sin(a) * 25};
                poner(mEstrella, trasl(p) * rotY(t * 5 + i), {0, 0, 0}, 0.f, 0.55f);
            }
        }
    }

    // ----- Pasada de sombras -----
    glBindFramebuffer(GL_FRAMEBUFFER, fboSombra);
    glViewport(0, 0, cfg::TAM_SOMBRA, cfg::TAM_SOMBRA);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(1.5f, 4.f);
    glUseProgram(uSombraProg.prog);
    glUniformMatrix4fv(uSombraProg.vp, 1, GL_FALSE, luzVP.m);
    glUniform1f(uSombraProg.tiempo, t);
    glUniform1i(uSombraProg.modo, 0);
    for (const Orden& o : ordenes) {
        glUniformMatrix4fv(uSombraProg.modelo, 1, GL_FALSE, o.modelo.m);
        o.malla->dibujar();
    }
    glDisable(GL_POLYGON_OFFSET_FILL);

    // ----- Pasada principal -----
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    int anchoReal = cfg::ANCHO, altoReal = cfg::ALTO;
    SDL_GL_GetDrawableSize(ventana, &anchoReal, &altoReal);
    glViewport(0, 0, anchoReal, altoReal);
    glClearColor(0.78f, 0.86f, 0.93f, 1.f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    dibujarCielo();

    glEnable(GL_DEPTH_TEST);
    glUseProgram(uEscena.prog);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texSombra);
    glUniform1i(uEscena.sombra, 0);
    glUniformMatrix4fv(uEscena.vp, 1, GL_FALSE, vp.m);
    glUniformMatrix4fv(uEscena.luzVP, 1, GL_FALSE, luzVP.m);
    glUniform3f(uEscena.cam, ojo.x, ojo.y, ojo.z);
    glUniform3f(uEscena.sol, sol.x, sol.y, sol.z);
    glUniform1f(uEscena.tiempo, t);
    bool lejos = cam.modo != 0 || J.pantalla == Pantalla::Inicio;
    glUniform2f(uEscena.niebla, lejos ? 1300.f : 620.f, lejos ? 3000.f : 2000.f);

    M4 id = identidad();
    glUniform1i(uEscena.modo, 1);
    glUniformMatrix4fv(uEscena.modelo, 1, GL_FALSE, id.m);
    glUniform4f(uEscena.tinte, 0, 0, 0, 0);
    glUniform1f(uEscena.brillo, 0);
    mSuelo.dibujar();

    glUniform1i(uEscena.modo, 0);
    for (const Orden& o : ordenes) {
        glUniformMatrix4fv(uEscena.modelo, 1, GL_FALSE, o.modelo.m);
        glUniform4f(uEscena.tinte, o.tinte.x, o.tinte.y, o.tinte.z, o.cantidadTinte);
        glUniform1f(uEscena.brillo, o.brillo);
        o.malla->dibujar();
    }

    // ----- Efectos translúcidos: derrapes, sombra de salto y partículas -----
    Buf fx;
    V3 arriba{0, 1, 0};
    auto vert = [&](V3 p, V3 c, float a) { fx.push_back({p, arriba, c, a}); };
    for (const Marca& mk : J.marcas) {
        V3 d = norm(mk.b - mk.a), l{-d.z * 1.9f, 0, d.x * 1.9f};
        V3 a = mk.a, b = mk.b;
        a.y += 0.45f;
        b.y += 0.45f;
        V3 c{0.10f, 0.08f, 0.06f};
        float al = 0.55f * clampf(mk.vida / 2.f, 0.f, 1.f);
        vert(a - l, c, al); vert(a + l, c, al); vert(b + l, c, al);
        vert(a - l, c, al); vert(b + l, c, al); vert(b - l, c, al);
    }
    {  // sombra circular que indica la altura de la moto
        float suelo = alturaSuelo(m.p.x, m.p.z, m.p.y);
        float altura = std::max(0.f, m.p.y - suelo);
        float radio = 15.f * (1.f - clampf(altura / 220.f, 0.f, 0.55f));
        float al = 0.45f * (1.f - clampf(altura / 200.f, 0.f, 0.6f));
        V3 c{0.02f, 0.02f, 0.02f}, o{m.p.x, suelo + 0.6f, m.p.z};
        for (int i = 0; i < 20; ++i) {
            float a0 = TAU * i / 20, a1 = TAU * (i + 1) / 20;
            vert(o, c, al);
            vert(o + V3{std::cos(a0) * radio, 0, std::sin(a0) * radio}, c, 0.f);
            vert(o + V3{std::cos(a1) * radio, 0, std::sin(a1) * radio}, c, 0.f);
        }
    }
    V3 der{vista.m[0], vista.m[4], vista.m[8]}, sup{vista.m[1], vista.m[5], vista.m[9]};
    for (const Particula& p : J.particulas) {
        float k = p.vida / p.vidaMax;
        float tam = p.tam * (0.55f + 0.45f * k), al = p.alfa * clampf(k * 1.8f, 0.f, 1.f);
        V3 a = p.p - der * tam, b = p.p + sup * tam, c = p.p + der * tam, d = p.p - sup * tam;
        vert(a, p.c, al); vert(b, p.c, al); vert(c, p.c, al);
        vert(a, p.c, al); vert(c, p.c, al); vert(d, p.c, al);
    }
    mEfectos.subir(fx, GL_DYNAMIC_DRAW);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
    glDepthMask(GL_FALSE);
    glUniform1i(uEscena.modo, 2);
    glUniformMatrix4fv(uEscena.modelo, 1, GL_FALSE, id.m);
    mEfectos.dibujar();
    glDepthMask(GL_TRUE);
}

// ----------------------------------------------------------------------------
//  12. INTERFAZ (HUD) Y PANTALLAS
// ----------------------------------------------------------------------------
struct Color {
    float r, g, b, a;
};

struct Lienzo {
    std::vector<float> v;

    void vert(float x, float y, Color c) { v.insert(v.end(), {x, y, c.r, c.g, c.b, c.a}); }
    void tri(float x0, float y0, float x1, float y1, float x2, float y2, Color c) {
        vert(x0, y0, c); vert(x1, y1, c); vert(x2, y2, c);
    }
    void rect(float x, float y, float w, float h, Color c) {
        tri(x, y, x + w, y, x + w, y + h, c);
        tri(x, y, x + w, y + h, x, y + h, c);
    }
    void marco(float x, float y, float w, float h, float g, Color c) {
        rect(x, y, w, g, c);
        rect(x, y + h - g, w, g, c);
        rect(x, y + g, g, h - 2 * g, c);
        rect(x + w - g, y + g, g, h - 2 * g, c);
    }
    static float ancho(const std::string& s, float px) { return (decodificar(s).size() * 6.f - 1.f) * px; }
    // alineación: 0 izquierda, 1 centro, 2 derecha
    void texto(float x, float y, float px, const std::string& s, Color c, int alineacion = 0) {
        if (alineacion == 1) x -= ancho(s, px) * 0.5f;
        if (alineacion == 2) x -= ancho(s, px);
        Color sombra{0, 0, 0, 0.65f * c.a};
        float d = std::max(1.f, px * 0.6f);
        recorrerTexto(s, [&](int cx, int cy, int w) { rect(x + cx * px + d, y + cy * px + d, w * px, px, sombra); });
        recorrerTexto(s, [&](int cx, int cy, int w) { rect(x + cx * px, y + cy * px, w * px, px, c); });
    }
    void enviar() {
        if (v.empty()) return;
        glDisable(GL_DEPTH_TEST);
        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
        glUseProgram(progHud);
        glBindVertexArray(vaoHud);
        glBindBuffer(GL_ARRAY_BUFFER, vboHud);
        glBufferData(GL_ARRAY_BUFFER, v.size() * sizeof(float), v.data(), GL_STREAM_DRAW);
        glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(v.size() / 6));
        glBindVertexArray(0);
        v.clear();
    }
};
static Lienzo hud;

static void dibujarCielo() {
    Color alto{0.34f, 0.57f, 0.93f, 1.f}, bajo{0.78f, 0.86f, 0.93f, 1.f};
    hud.vert(0, 0, alto); hud.vert(900, 0, alto); hud.vert(900, 260, bajo);
    hud.vert(0, 0, alto); hud.vert(900, 260, bajo); hud.vert(0, 260, bajo);
    hud.enviar();
}

static std::string decimal(float v) {
    char b[32];
    std::snprintf(b, sizeof(b), "%.1f", v);
    return b;
}

static bool proyectar(V3 p, float& sx, float& sy) {
    const float* m = ultimaVP.m;
    float x = m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12];
    float y = m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13];
    float w = m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15];
    if (w <= 1.f) return false;
    sx = (x / w * 0.5f + 0.5f) * 900.f;
    sy = (0.5f - y / w * 0.5f) * 700.f;
    return true;
}

static void hudProgreso() {
    const Color panel{0.04f, 0.07f, 0.05f, 0.68f}, blanco{1, 1, 1, 1};
    float metros = clampf(J.moto.p.x / 100.f, 0.f, 9.f);
    hud.rect(10, 10, 700, 72, panel);
    hud.texto(24, 20, 2.5f, "RECORRIDO: " + decimal(metros) + " m", blanco);
    hud.texto(696, 22, 2.f, "META: 9.0 m", {0.55f, 1.f, 0.55f, 1}, 2);
    const float x0 = 24, w = 672, y = 45;
    hud.rect(x0, y, w, 14, {0, 0, 0, 0.6f});
    hud.rect(x0 + w * 8.55f / 9.f, y, w * 0.45f / 9.f, 14, {0.2f, 0.7f, 0.3f, 0.9f});
    hud.rect(x0, y + 2, w * metros / 9.f, 10, {1.0f, 0.76f, 0.12f, 1.f});
    for (int i = 0; i <= 9; ++i) {
        float x = x0 + w * i / 9.f;
        hud.rect(x - 1, y, 2, 14, {1, 1, 1, 0.55f});
        hud.texto(x, y + 20, 1.5f, std::to_string(i), {0.85f, 0.85f, 0.85f, 1}, 1);
    }
    hud.rect(x0 + w * 1.8f / 9.f - 1.5f, y - 4, 3, 22, {0.95f, 0.25f, 0.18f, 1});
    if (J.serp.estado != EstadoSerp::Oculta) {
        float x = x0 + w * clampf(J.serp.cab.x / 900.f, 0.f, 1.f);
        hud.tri(x - 8, y - 9, x + 8, y - 9, x, y + 7, {0.95f, 0.15f, 0.12f, 1});
    }
    float px = x0 + w * metros / 9.f;
    hud.tri(px - 7, y + 24, px + 7, y + 24, px, y + 8, blanco);
}

static void hudMinimapa() {
    const float x0 = 728, y0 = 10, k = 0.18f;
    hud.rect(x0 - 3, y0 - 3, 168, 132, {0.04f, 0.07f, 0.05f, 0.75f});
    hud.rect(x0, y0, 900 * k, 700 * k, {0.48f, 0.42f, 0.32f, 0.92f});
    hud.rect(x0 + 855 * k, y0, 45 * k, 700 * k, {0.25f, 0.8f, 0.35f, 0.95f});
    for (const Rampa& r : RAMPAS) {
        V3 f = dirYaw(r.ang);
        float ax = x0 + r.x * k, ay = y0 + r.z * k;
        float bx = ax + f.x * r.largo * k, by = ay + f.z * r.largo * k;
        float nx = -f.z * r.ancho * k * 0.4f, ny = f.x * r.ancho * k * 0.4f;
        hud.tri(ax, ay, (ax + bx) / 2 + nx, (ay + by) / 2 + ny, bx, by, {r.color.x, r.color.y, r.color.z, 1});
        hud.tri(ax, ay, bx, by, (ax + bx) / 2 - nx, (ay + by) / 2 - ny, {r.color.x, r.color.y, r.color.z, 1});
    }
    for (const Piedra& p : PIEDRAS)
        hud.rect(x0 + (p.x - p.r * 0.7f) * k, y0 + (p.z - p.r * 0.7f) * k, p.r * 1.4f * k, p.r * 1.4f * k,
                 {0.72f, 0.72f, 0.70f, 1});
    const Serpiente& s = J.serp;
    if (s.estado != EstadoSerp::Oculta) {
        Color c = s.estado == EstadoSerp::Aturdida ? Color{0.45f, 0.65f, 1.f, 1} : Color{0.10f, 0.45f, 0.08f, 1};
        for (int i = cfg::SEGMENTOS - 1; i >= 0; --i) {
            if (s.seg[i].y < 0) continue;
            float r = radioSeg(i) * k + 0.6f;
            hud.rect(x0 + s.seg[i].x * k - r, y0 + s.seg[i].z * k - r, 2 * r, 2 * r, c);
        }
        float cx = x0 + s.cab.x * k, cy = y0 + s.cab.z * k;
        hud.rect(cx - 4.5f, cy - 4.5f, 9, 9, {0.95f, 0.15f, 0.12f, 1});
    }
    float mx = x0 + J.moto.p.x * k, my = y0 + J.moto.p.z * k;
    V3 f = dirYaw(J.moto.yaw);
    hud.tri(mx + f.x * 9, my + f.z * 9, mx - f.x * 5 - f.z * 5, my - f.z * 5 + f.x * 5, mx - f.x * 5 + f.z * 5,
            my - f.z * 5 - f.x * 5, {1, 1, 1, 1});
}

static void hudTurbo() {
    const Moto& m = J.moto;
    hud.rect(556, 636, 334, 54, {0.04f, 0.07f, 0.05f, 0.68f});
    hud.texto(568, 646, 2.f, "TURBO " + std::to_string(static_cast<int>(m.turbo)) + "%", {1, 1, 1, 1});
    if (m.derrape && !m.turboActivo) hud.texto(878, 647, 1.8f, "DERRAPE: RECARGA x2", {0.45f, 0.95f, 1.f, 1}, 2);
    hud.rect(568, 668, 310, 14, {0, 0, 0, 0.65f});
    Color c = m.turboActivo ? Color{1.f, 0.55f, 0.08f, 1}
                            : (m.agotado ? Color{0.90f, 0.22f, 0.18f, 1} : Color{0.20f, 0.80f, 1.f, 1});
    hud.rect(570, 670, 306 * m.turbo / 100.f, 10, c);
    for (int i = 1; i < 10; ++i) hud.rect(570 + 30.6f * i, 670, 1.5f, 10, {0, 0, 0, 0.45f});
}

static void hudControles() {
    static const char* lineas[] = {
        "WASD / FLECHAS: CONDUCIR",  "SHIFT IZQ / K: TURBO",        "CTRL IZQ / J: DERRAPE",
        "ESPACIO: SALTO (x2: FLIP)", "C: CÁMARA   V: MIRAR ATRÁS",  "R: REINICIAR   P: PAUSA",
        "M: SONIDO   F: PANTALLA COMPLETA",
    };
    hud.rect(10, 582, 304, 108, {0.04f, 0.07f, 0.05f, 0.60f});
    for (int i = 0; i < 7; ++i) hud.texto(19, 591 + i * 14.f, 1.5f, lineas[i], {0.94f, 0.94f, 0.90f, 1});
}

static void hudSerpiente() {
    const Serpiente& s = J.serp;
    if (s.estado == EstadoSerp::Oculta || J.pantalla != Pantalla::Jugando) return;
    float sx, sy;
    bool visible = proyectar(s.cab + V3{0, 34, 0}, sx, sy) && sx > 40 && sx < 860 && sy > 95 && sy < 600;

    if (s.estado == EstadoSerp::Aturdida) {
        std::string resta = decimal(s.pasosAturdida * cfg::DT) + " s";
        hud.texto(450, 98, 3.f, "SERPIENTE ATURDIDA " + resta, {0.55f, 0.82f, 1.f, 1}, 1);
        hud.rect(300, 126, 300, 8, {0, 0, 0, 0.55f});
        hud.rect(300, 126, 300 * s.pasosAturdida * cfg::DT / cfg::ATURDIDA_SEG, 8, {0.55f, 0.82f, 1.f, 1});
        if (visible) hud.texto(sx, sy - 24, 2.2f, "ATURDIDA " + resta, {1.f, 0.95f, 0.35f, 1}, 1);
    }
    if (!visible) {  // flecha hacia la serpiente fuera de pantalla
        V3 v = punto(ultimaVista, s.cab);
        float dx = v.x, dy = -v.y;
        if (v.z > 0.f) dy = std::fabs(v.y) + v.z;  // está detrás
        float l = std::sqrt(dx * dx + dy * dy);
        if (l < 0.001f) { dx = 0; dy = 1; l = 1; }
        dx /= l;
        dy /= l;
        float ax = 450 + dx * 330, ay = 360 + dy * 190;
        Color c = s.estado == EstadoSerp::Aturdida ? Color{0.55f, 0.82f, 1.f, 0.95f} : Color{1.f, 0.22f, 0.14f, 0.95f};
        hud.tri(ax + dx * 24, ay + dy * 24, ax - dy * 16, ay + dx * 16, ax + dy * 16, ay - dx * 16, c);
        V3 d = s.cab - J.moto.p;
        d.y = 0;
        hud.texto(ax - dx * 26, ay - dy * 26 - 6, 1.8f, "SERPIENTE " + decimal(len(d) / 100.f) + " m", c, 1);
    }
}

static void hudPantallas() {
    const Color blanco{1, 1, 1, 1}, amarillo{1.f, 0.84f, 0.18f, 1}, celeste{0.60f, 0.90f, 1.f, 1};
    float parpadeo = 0.6f + 0.4f * std::sin(J.reloj * 5.f);

    if (J.pantalla == Pantalla::Inicio) {
        hud.rect(95, 72, 710, 556, {0.03f, 0.07f, 0.05f, 0.80f});
        hud.marco(95, 72, 710, 556, 4, amarillo);
        hud.texto(450, 106, 9.f, "MINI MOTO", amarillo, 1);
        hud.texto(450, 188, 4.5f, "EL PATIO GIGANTE 3D", blanco, 1);
        hud.texto(450, 252, 2.f, "ERES MÁS PEQUEÑO QUE UNA HORMIGA.", celeste, 1);
        hud.texto(450, 278, 2.f, "CRUZA 9 METROS DE PATIO HASTA LA ZONA VERDE.", celeste, 1);
        hud.texto(450, 304, 2.f, "¡CUIDADO CON LA SERPIENTE GIGANTE!", {1.f, 0.45f, 0.35f, 1}, 1);
        static const char* filas[] = {
            "CONDUCIR ......... WASD O FLECHAS",
            "TURBO ............ SHIFT IZQ O K",
            "DERRAPE .......... CTRL IZQ O J",
            "SALTO / FLIP ..... ESPACIO (DOS VECES)",
            "CÁMARA ........... C   (ATRÁS: V)",
        };
        for (int i = 0; i < 5; ++i) hud.texto(222, 348 + i * 24.f, 2.f, filas[i], blanco);
        hud.texto(450, 484, 2.f, "TACKLE: CHÓCALA CON TURBO O FLIP", amarillo, 1);
        hud.texto(450, 508, 2.f, "QUEDA ATURDIDA 2 s Y RECARGAS EL TURBO", amarillo, 1);
        hud.texto(450, 540, 1.6f, "CON CTRL + W EL NAVEGADOR PUEDE CERRAR LA PESTAÑA: USA J", {0.8f, 0.8f, 0.8f, 1}, 1);
        hud.texto(450, 574, 3.f, "PULSA ENTER O ESPACIO", {1, 1, 1, parpadeo}, 1);
    } else if (J.pantalla == Pantalla::Victoria) {
        hud.rect(150, 160, 600, 250, {0.03f, 0.10f, 0.04f, 0.78f});
        hud.marco(150, 160, 600, 250, 4, {0.45f, 1.f, 0.45f, 1});
        hud.texto(450, 190, 9.f, "¡VICTORIA!", {0.50f, 1.f, 0.50f, 1}, 1);
        hud.texto(450, 280, 2.5f, "CRUZASTE EL PATIO EN " + decimal(J.tiempo) + " s", blanco, 1);
        hud.texto(450, 314, 2.5f, "TACKLES: " + std::to_string(J.tackles), amarillo, 1);
        hud.texto(450, 362, 3.f, "R: JUGAR DE NUEVO", {1, 1, 1, parpadeo}, 1);
    } else if (J.pantalla == Pantalla::Derrota) {
        hud.rect(150, 160, 600, 250, {0.14f, 0.02f, 0.02f, 0.80f});
        hud.marco(150, 160, 600, 250, 4, {1.f, 0.30f, 0.22f, 1});
        hud.texto(450, 190, 9.f, "GAME OVER", {1.f, 0.32f, 0.24f, 1}, 1);
        hud.texto(450, 280, 2.5f, "LA SERPIENTE TE ATRAPÓ", blanco, 1);
        hud.texto(450, 314, 2.5f, "LLEGASTE A " + decimal(clampf(J.moto.p.x / 100.f, 0.f, 9.f)) + " m DE 9.0 m",
                  amarillo, 1);
        hud.texto(450, 362, 3.f, "R: REINTENTAR", {1, 1, 1, parpadeo}, 1);
    } else if (J.pausa) {
        hud.rect(0, 0, 900, 700, {0, 0, 0, 0.45f});
        hud.texto(450, 300, 8.f, "PAUSA", blanco, 1);
        hud.texto(450, 380, 2.5f, "PULSA P PARA CONTINUAR", amarillo, 1);
    }
}

static void dibujarHud() {
    if (J.pantalla != Pantalla::Inicio) {
        hudProgreso();
        hudMinimapa();
        hudTurbo();
        hudControles();
        hudSerpiente();
        if (J.mensajeT > 0.f && J.pantalla == Pantalla::Jugando && J.serp.estado != EstadoSerp::Aturdida)
            hud.texto(450, 100, 4.f, J.mensaje, {1.f, 0.90f, 0.20f, clampf(J.mensajeT * 2.f, 0.f, 1.f)}, 1);
        else if (J.mensajeT > 0.f && J.pantalla == Pantalla::Jugando)
            hud.texto(450, 146, 3.f, J.mensaje, {1.f, 0.90f, 0.20f, clampf(J.mensajeT * 2.f, 0.f, 1.f)}, 1);
        if (audio.mudo) hud.texto(728, 146, 1.8f, "SONIDO APAGADO", {1, 0.7f, 0.6f, 1});
    }
    hudPantallas();
    hud.enviar();
}

static void dibujar(float dtCuadro) {
    actualizarCamara(dtCuadro, entrada.atras);
    dibujarMundo();
    dibujarHud();
}

// ----------------------------------------------------------------------------
//  13. ENTRADA, AUDIO CONTINUO Y BUCLE PRINCIPAL
// ----------------------------------------------------------------------------
static void leerEventos() {
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_KEYDOWN && !ev.key.repeat) {
            switch (ev.key.keysym.scancode) {
                case SDL_SCANCODE_R: reiniciar(); break;
                case SDL_SCANCODE_SPACE:
                    if (J.pantalla == Pantalla::Inicio) reiniciar();
                    else if (J.pantalla == Pantalla::Jugando && !J.pausa) entrada.salto = true;
                    break;
                case SDL_SCANCODE_RETURN:
                case SDL_SCANCODE_KP_ENTER:
                    if (J.pantalla != Pantalla::Jugando) reiniciar();
                    break;
                case SDL_SCANCODE_C: cam.modo = (cam.modo + 1) % 3; break;
                case SDL_SCANCODE_M: audio.mudo = !audio.mudo; break;
                case SDL_SCANCODE_P:
                    if (J.pantalla == Pantalla::Jugando) J.pausa = !J.pausa;
                    break;
                default: break;
            }
        } else if (ev.type == SDL_MOUSEBUTTONDOWN && J.pantalla == Pantalla::Inicio) {
            reiniciar();
        } else if (ev.type == SDL_WINDOWEVENT && ev.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
            if (J.pantalla == Pantalla::Jugando) J.pausa = true;
        }
    }
    const Uint8* k = SDL_GetKeyboardState(nullptr);
    entrada.acel = k[SDL_SCANCODE_W] || k[SDL_SCANCODE_UP];
    entrada.freno = k[SDL_SCANCODE_S] || k[SDL_SCANCODE_DOWN];
    entrada.izq = k[SDL_SCANCODE_A] || k[SDL_SCANCODE_LEFT];
    entrada.der = k[SDL_SCANCODE_D] || k[SDL_SCANCODE_RIGHT];
    entrada.derrape = k[SDL_SCANCODE_LCTRL] || k[SDL_SCANCODE_J];
    entrada.turbo = k[SDL_SCANCODE_LSHIFT] || k[SDL_SCANCODE_K];
    entrada.atras = k[SDL_SCANCODE_V];
}

static void actualizarSonidoContinuo() {
    if (!audio.disp) return;
    const Moto& m = J.moto;
    bool activo = J.pantalla == Pantalla::Jugando && !J.pausa;
    float rapidez = std::sqrt(m.v.x * m.v.x + m.v.z * m.v.z);
    float siseo = 0.f;
    if (activo && J.serp.estado == EstadoSerp::Persiguiendo) {
        V3 d = J.serp.cab - m.p;
        siseo = 0.16f * clampf(1.f - len(d) / 320.f, 0.f, 1.f) * (0.65f + 0.35f * std::sin(J.reloj * 11.f));
    }
    SDL_LockAudioDevice(audio.disp);
    audio.motorHzObj = 52.f + rapidez * 0.58f + (m.suelo ? 0.f : 35.f) + (m.turboActivo ? 30.f : 0.f);
    audio.motorVolObj = activo ? 0.045f + 0.05f * clampf(rapidez / cfg::VEL_BASE, 0.f, 1.f) : 0.f;
    audio.turboVolObj = activo && m.turboActivo ? 0.38f : 0.f;
    audio.siseoVolObj = siseo;
    SDL_UnlockAudioDevice(audio.disp);
}

static void bucle() {
    static double previo = emscripten_get_now();
    static float acumulado = 0.f;
    double ahora = emscripten_get_now();
    float dt = clampf(static_cast<float>((ahora - previo) / 1000.0), 0.f, 0.1f);
    previo = ahora;

    leerEventos();
    acumulado += dt;
    while (acumulado >= cfg::DT) {
        pasoJuego(entrada);
        acumulado -= cfg::DT;
    }
    actualizarSonidoContinuo();
    dibujar(dt);
    SDL_GL_SwapWindow(ventana);
}

// ----------------------------------------------------------------------------
//  14. PÁGINA WEB E INICIO
// ----------------------------------------------------------------------------
EM_JS(void, prepararPagina, (), {
    document.title = "Mini Moto: El Patio Gigante 3D";
    var estilo = document.createElement("style");
    estilo.textContent =
        "html,body{margin:0!important;padding:0!important;height:100%;overflow:hidden;background:#0f1611!important}" +
        "body *{visibility:hidden}" +
        "canvas.emscripten{visibility:visible!important;position:fixed!important;left:50%!important;top:50%!important;" +
        "transform:translate(-50%,-50%)!important;width:min(100vw,128.571vh)!important;" +
        "height:min(100vh,77.778vw)!important;margin:0!important;border:0!important;outline:none}" +
        "canvas.emscripten:fullscreen{left:0!important;top:0!important;transform:none!important;" +
        "width:100vw!important;height:100vh!important;object-fit:contain;background:#000}";
    document.head.appendChild(estilo);
    var lienzo = Module["canvas"];
    lienzo.setAttribute("tabindex", "0");
    lienzo.focus();
    lienzo.addEventListener("mousedown", function() { window.focus(); lienzo.focus(); });
    var propias = ["Space", "ArrowUp", "ArrowDown", "ArrowLeft", "ArrowRight"];
    var conCtrl = ["KeyW", "KeyA", "KeyS", "KeyD", "KeyJ", "KeyK", "KeyR", "KeyP", "KeyF", "KeyC", "KeyV", "KeyM"];
    window.addEventListener("keydown", function(ev) {
        if (propias.indexOf(ev.code) >= 0 || (ev.ctrlKey && conCtrl.indexOf(ev.code) >= 0)) ev.preventDefault();
        if (ev.code === "KeyF" && !ev.repeat) {
            if (document.fullscreenElement) {
                document.exitFullscreen();
            } else if (lienzo.requestFullscreen) {
                lienzo.requestFullscreen().then(function() {
                    if (navigator.keyboard && navigator.keyboard.lock) navigator.keyboard.lock();
                }).catch(function() {});
            }
        }
    }, true);
    window.addEventListener("beforeunload", function(ev) {
        if (Module["jugando"]) { ev.preventDefault(); ev.returnValue = ""; }
    });
});

int main(int, char**) {
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) != 0) {
        std::printf("SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 0);
    SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 1);
    SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, 4);
    ventana = SDL_CreateWindow("Mini Moto", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, cfg::ANCHO, cfg::ALTO,
                               SDL_WINDOW_OPENGL);
    if (!ventana || !SDL_GL_CreateContext(ventana)) {
        std::printf("No se pudo crear WebGL2: %s\n", SDL_GetError());
        EM_ASM({ alert("Este juego necesita un navegador con WebGL2."); });
        return 1;
    }
    prepararPagina();
    iniciarGraficos();
    audio.iniciar();
    emscripten_set_main_loop(bucle, 0, 1);
    return 0;
}