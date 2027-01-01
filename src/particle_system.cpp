// ============================================================================
// ParticleSystem — CPU-симуляция частиц, лент и текстового FSM (Этапы 3–4).
// ============================================================================

#include "particle_system.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <limits>
#include <random>

using DirectX::XMFLOAT2;
using DirectX::XMFLOAT3;
using DirectX::XMFLOAT4;

namespace {

constexpr float kPi = 3.14159265358979323846f;
// Все частицы живут в одном облаке и проходят полный цикл: в облаке,
// в тексте и при вылете за экран.
constexpr UINT kParticleCount = 1600;

const XMFLOAT3 kParticlePalette[] = {
    {0.055f, 0.260f, 1.00f}, // azure
    {0.065f, 0.400f, 1.00f}, // blue
    {0.080f, 0.580f, 1.00f}, // sky blue
    {0.100f, 0.750f, 1.00f}, // ice blue
    {0.200f, 0.320f, 1.00f}, // periwinkle
    {0.340f, 0.240f, 1.00f}, // lavender blue
    {0.500f, 0.780f, 1.00f}, // pale highlight
};
constexpr int kPaletteWeights[] = {22, 24, 22, 14, 10, 5, 3};

// Десять тёмных оттенков для случайной темы фоновых лент (линейный RGB).
const XMFLOAT3 kRibbonPalette[] = {
    {0.10f, 0.22f, 0.55f}, // полночный синий
    {0.30f, 0.14f, 0.56f}, // королевский фиолетовый
    {0.04f, 0.38f, 0.28f}, // тёмный изумруд
    {0.04f, 0.34f, 0.44f}, // глубокая бирюза
    {0.46f, 0.08f, 0.18f}, // бордо
    {0.48f, 0.25f, 0.06f}, // тёмный янтарь
    {0.42f, 0.15f, 0.30f}, // сливовый
    {0.12f, 0.32f, 0.52f}, // стальной синий
    {0.34f, 0.30f, 0.10f}, // тёмное оливковое золото
    {0.30f, 0.10f, 0.38f}, // баклажановый
};
constexpr int kRibbonPaletteSize = static_cast<int>(sizeof(kRibbonPalette) / sizeof(kRibbonPalette[0]));
static_assert(kRibbonPaletteSize == 10, "Ribbon palette must contain ten colors");

// Тайминги FSM из плана (секунды).
// IDLE подобран так, чтобы полный цикл занимал около 30 с:
// 8.0 + IDLE(11.0–11.5) + 3.0 + 5.0 + 2.8 = 29.8–30.3 с.
constexpr float kIdleMinDuration = 11.0f;
constexpr float kIdleMaxDuration = 11.5f;
constexpr float kEnteringDuration = 8.0f; // в 2.67 раза медленнее прежних 3.0 с
constexpr float kFormingDuration = 3.0f;
constexpr float kShowingDuration = 5.0f;
constexpr float kFlyOutDuration = 2.8f;
constexpr float kRibbonFadeInDuration = 1.0f; // проявление лент в начале ENTERING

// Ленты — самый приглушённый слой. В IDLE kRibbonBrightness = 0.125, вдвое
// ниже значения 0.25 из v1.1; при сборке текста они дополнительно темнеют
// и сжимаются к центру вдвое.
constexpr float kRibbonBrightness = 0.125f;
constexpr float kRibbonDepthBrightness = 0.5f;
constexpr float kRibbonDepthScale = 0.5f;

// Размер области макета текста в единицах нормализованной высоты экрана.
// При aspect 16:9 холст 1600x800 занимает ~84% ширины и ~75% высоты экрана;
// часы/дата при этом находятся в центральной части и не растягиваются.
constexpr float kLayoutHeightNorm = 1.50f;
constexpr float kCenterJitterX = 0.08f;
constexpr float kCenterJitterY = 0.06f;

float RandRange(std::mt19937& rng, float low, float high) {
    std::uniform_real_distribution<float> dist(low, high);
    return dist(rng);
}

float Rand01(std::mt19937& rng) {
    return RandRange(rng, 0.0f, 1.0f);
}

float SmoothStep(float edge0, float edge1, float value) {
    float t = (value - edge0) / (edge1 - edge0);
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float EaseInOutCubic(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    if (t < 0.5f) {
        return 4.0f * t * t * t;
    }
    const float u = -2.0f * t + 2.0f;
    return 1.0f - (u * u * u) * 0.5f;
}

float Lerp(float a, float b, float t) {
    return a + (b - a) * t;
}

} // namespace

bool ParticleSystem::Initialize(const std::wstring& customText, float aspectRatio,
                                bool ribbonsEnabled) {
    motes_.clear();
    ribbons_.clear();
    freeInstances_.clear();
    ribbonVertices_.clear();
    ribbonIndices_.clear();
    instances_.clear();
    textSlots_.clear();
    time_ = 0.0f;
    stateTime_ = 0.0f;
    phase_ = Phase::Entering;
    customText_ = customText;
    externalStatus_.clear();
    forceQuickNextCycle_ = false;
    ribbonsEnabled_ = ribbonsEnabled;
    ribbonThemeIndex_ = -1;
    ribbonThemeBagPos_ = 10;
    lastError_.clear();
    aspect_ = std::clamp(aspectRatio, 0.1f, 10.0f);

    if (!textRasterizer_.Initialize()) {
        lastError_ = textRasterizer_.LastError();
        return false;
    }

    std::random_device rd;
    rng_.seed((static_cast<std::uint32_t>(rd()) << 1) ^
              static_cast<std::uint32_t>(rd()) ^ 0x9E3779B9u);
    idleDuration_ = RandRange(rng_, kIdleMinDuration, kIdleMaxDuration);

    // --- Частицы: пыль, боке и яркие искры (палитра не меняется) -----------
    motes_.reserve(kParticleCount);
    for (UINT i = 0; i < kParticleCount; ++i) {
        const float kind = Rand01(rng_);

        float halfSize = 0.0f;
        float alphaMin = 0.0f;
        float alphaMax = 0.0f;
        float tintMin = 0.0f;
        float tintMax = 0.0f;

        if (kind < 0.62f) {
            halfSize = RandRange(rng_, 0.0016f, 0.0048f);
            alphaMin = 0.50f;
            alphaMax = 0.95f;
            tintMin = 1.00f;
            tintMax = 1.90f;
        } else if (kind < 0.90f) {
            halfSize = RandRange(rng_, 0.0048f, 0.0120f);
            alphaMin = 0.22f;
            alphaMax = 0.60f;
            tintMin = 0.70f;
            tintMax = 1.30f;
        } else {
            halfSize = RandRange(rng_, 0.0120f, 0.0380f);
            alphaMin = 0.045f;
            alphaMax = 0.160f;
            tintMin = 0.55f;
            tintMax = 1.00f;
        }

        int weight = static_cast<int>(Rand01(rng_) * 99.0f);
        int colorIndex = 0;
        for (int c = 0; c < 7; ++c) {
            if (weight < kPaletteWeights[c]) {
                colorIndex = c;
                break;
            }
            weight -= kPaletteWeights[c];
            colorIndex = c;
        }
        const float tintScale = RandRange(rng_, tintMin, tintMax);
        const XMFLOAT3 tint = kParticlePalette[colorIndex];

        Mote m = {};
        // Равномерное распределение по всей площади экрана, без стягивания
        // плотности к центру. Запас по краям оставлен под орбитальный дрейф.
        m.anchor.x = RandRange(rng_, -0.87f, 0.87f);
        m.anchor.y = RandRange(rng_, -0.82f, 0.82f);
        m.radius.x = RandRange(rng_, 0.025f, 0.150f);
        m.radius.y = RandRange(rng_, 0.025f, 0.140f);
        m.phaseX = RandRange(rng_, 0.0f, 2.0f * kPi);
        m.phaseY = RandRange(rng_, 0.0f, 2.0f * kPi);
        m.omegaX = RandRange(rng_, 0.10f, 0.32f) * (Rand01(rng_) < 0.5f ? -1.0f : 1.0f);
        m.omegaY = RandRange(rng_, 0.08f, 0.28f) * (Rand01(rng_) < 0.5f ? -1.0f : 1.0f);
        m.halfSize = halfSize;
        m.twinklePhase = RandRange(rng_, 0.0f, 2.0f * kPi);
        m.twinkleSpeed = RandRange(rng_, 0.25f, 1.30f);
        m.twinkleDepth = RandRange(rng_, 0.15f, 0.45f);
        m.color = {tint.x * tintScale, tint.y * tintScale, tint.z * tintScale,
                   RandRange(rng_, alphaMin, alphaMax)};
        motes_.push_back(m);
    }

    // Первый цикл тоже начинается с ENTERING и уже имеет свою тему лент.
    if (ribbonsEnabled_) {
        RebuildRibbons();
    }
    PrepareEnteringStarts();
    BuildEntering(0.0f);
    BuildRibbonMesh(0.0f, 0.0f);
    return true;
}

void ParticleSystem::RebuildRibbons() {
    static constexpr float kRows[5] = {-0.56f, -0.28f, 0.0f, 0.28f, 0.56f};
    // Ширина — примерно в 1.7 раза больше прежней максимальной (без
    // сужения к торцам); мягкое затухание выполняется в шейдере.
    static constexpr float kHalfWidths[5] = {0.066f, 0.054f, 0.046f, 0.038f, 0.032f};

    // Случайная перестановка всех десяти цветов: каждый следующий цикл
    // отличается от предыдущего, а за десять циклов видны все оттенки.
    if (ribbonThemeBagPos_ >= kRibbonPaletteSize) {
        for (int i = 0; i < kRibbonPaletteSize; ++i) {
            ribbonThemeBag_[i] = i;
        }
        std::shuffle(ribbonThemeBag_, ribbonThemeBag_ + kRibbonPaletteSize, rng_);
        if (ribbonThemeBag_[0] == ribbonThemeIndex_) {
            const int swapTheme = ribbonThemeBag_[0];
            ribbonThemeBag_[0] = ribbonThemeBag_[1];
            ribbonThemeBag_[1] = swapTheme;
        }
        ribbonThemeBagPos_ = 0;
    }
    const int nextTheme = ribbonThemeBag_[ribbonThemeBagPos_++];
    ribbonThemeIndex_ = nextTheme;
    const XMFLOAT3 theme = kRibbonPalette[nextTheme];

    std::array<int, 5> rowOrder = {0, 1, 2, 3, 4};
    std::shuffle(rowOrder.begin(), rowOrder.end(), rng_);
    ribbons_.clear();
    ribbons_.reserve(5);
    for (int i = 0; i < 5; ++i) {
        const float centerY = kRows[rowOrder[i]] + RandRange(rng_, -0.13f, 0.13f);
        const float tilt = RandRange(rng_, -0.34f, 0.34f);
        const float y0 = std::clamp(centerY - tilt, -0.94f, 0.94f);
        const float y3 = std::clamp(centerY + tilt, -0.94f, 0.94f);
        const float x0 = RandRange(rng_, -1.06f, -0.96f);
        const float x3 = RandRange(rng_, 0.96f, 1.06f);
        const float x1 = RandRange(rng_, -0.62f, -0.14f);
        const float x2 = RandRange(rng_, 0.14f, 0.62f);
        const float chord1 = y0 + (y3 - y0) * ((x1 - x0) / (x3 - x0));
        const float chord2 = y0 + (y3 - y0) * ((x2 - x0) / (x3 - x0));

        // Контрольные точки уходят в противоположные стороны от хорды:
        // получаем выразительную S-образную волну с большой амплитудой.
        const float side = (Rand01(rng_) < 0.5f) ? 1.0f : -1.0f;
        const float amplitude1 = RandRange(rng_, 0.72f, 1.22f);
        const float amplitude2 = RandRange(rng_, 0.58f, 1.06f);

        Ribbon r = {};
        r.p0 = {x0, y0};
        r.p1 = {x1, std::clamp(chord1 + side * amplitude1, -1.38f, 1.38f)};
        r.p2 = {x2, std::clamp(chord2 - side * amplitude2, -1.38f, 1.38f)};
        r.p3 = {x3, y3};
        r.halfWidth = kHalfWidths[i] * RandRange(rng_, 0.90f, 1.10f);
        // Медленная крупномасштабная деформация: период 14–24 с, амплитуда
        // в единицах половины высоты. Бегущего вдоль кривой движения нет.
        r.swayPhase = RandRange(rng_, 0.0f, 2.0f * kPi);
        r.swaySpeed = RandRange(rng_, 0.26f, 0.46f) * (Rand01(rng_) < 0.5f ? -1.0f : 1.0f);
        r.swayAmpX = RandRange(rng_, 0.05f, 0.12f);
        r.swayAmpY = RandRange(rng_, 0.14f, 0.30f);
        r.alpha = RandRange(rng_, 0.045f, 0.064f);
        const float shade = RandRange(rng_, 0.80f, 1.08f);
        r.color = {theme.x * shade, theme.y * shade, theme.z * shade, 1.0f};
        ribbons_.push_back(r);
    }
}

XMFLOAT2 ParticleSystem::MotePosition(const Mote& mote) const {
    return {
        mote.anchor.x + mote.radius.x *
            (std::sin(mote.phaseX) + 0.25f * std::sin(2.0f * mote.phaseY + 0.7f)),
        mote.anchor.y + mote.radius.y *
            (std::sin(mote.phaseY) + 0.22f * std::cos(1.6f * mote.phaseX)),
    };
}

float ParticleSystem::MoteTwinkle(const Mote& mote) const {
    return 1.0f - mote.twinkleDepth *
        (0.5f + 0.5f * std::sin(mote.twinklePhase));
}

void ParticleSystem::PrepareEnteringStarts() {
    // У каждой частицы независимое случайное направление старта. Оно не
    // связано с её домашней позицией, поэтому нет общего центра или пучка
    // сходящихся траекторий.
    for (Mote& mote : motes_) {
        const float angle = RandRange(rng_, 0.0f, 2.0f * kPi);
        const float dx = std::cos(angle);
        const float dy = std::sin(angle);
        const float tx = (std::abs(dx) > 1.0e-4f)
            ? 1.0f / std::abs(dx) : std::numeric_limits<float>::max();
        const float ty = (std::abs(dy) > 1.0e-4f)
            ? 1.0f / std::abs(dy) : std::numeric_limits<float>::max();
        const float boundary = std::min(tx, ty);
        const float margin = RandRange(rng_, 0.06f, 0.34f);
        mote.entryStart = {dx * (boundary + margin), dy * (boundary + margin)};
        mote.entryDelay = RandRange(rng_, 0.0f, 0.32f);
        mote.entryEase = RandRange(rng_, 2.0f, 4.0f);
    }
}

void ParticleSystem::BuildEntering(float progress) {
    const float p = std::clamp(progress, 0.0f, 1.0f);
    instances_.resize(motes_.size());
    for (size_t i = 0; i < motes_.size(); ++i) {
        const Mote& mote = motes_[i];
        const XMFLOAT2 home = MotePosition(mote);
        const float alpha = std::clamp(mote.color.w * MoteTwinkle(mote), 0.0f, 1.0f);
        const float localP = std::clamp(
            (p - mote.entryDelay) / std::max(0.001f, 1.0f - mote.entryDelay),
            0.0f, 1.0f);
        const float e = 1.0f - std::pow(1.0f - localP, mote.entryEase);

        ParticleInstance instance = {};
        instance.center = {
            Lerp(mote.entryStart.x, home.x, e),
            Lerp(mote.entryStart.y, home.y, e),
        };
        instance.halfWidth = mote.halfSize;
        instance.halfLength = mote.halfSize;
        instance.color = {mote.color.x, mote.color.y, mote.color.z, alpha};
        instance.direction = {1.0f, 0.0f};
        instances_[i] = instance;
    }
}

void ParticleSystem::AdvanceFreeFlight(float deltaSeconds) {
    for (Mote& m : motes_) {
        m.phaseX += m.omegaX * deltaSeconds;
        m.phaseY += m.omegaY * deltaSeconds;
        m.twinklePhase += m.twinkleSpeed * deltaSeconds;
    }
}

void ParticleSystem::BuildFreeFlightInstances(float fade) {
    freeInstances_.clear();
    freeInstances_.reserve(motes_.size());
    fade = std::clamp(fade, 0.0f, 1.0f);

    // --- Облако частиц ------------------------------------------------------
    for (const Mote& m : motes_) {
        const XMFLOAT2 position = MotePosition(m);
        const float alpha =
            std::clamp(m.color.w * MoteTwinkle(m) * fade, 0.0f, 1.0f);

        ParticleInstance instance = {};
        instance.center = position;
        instance.halfWidth = m.halfSize;
        instance.halfLength = m.halfSize;
        instance.color = {m.color.x, m.color.y, m.color.z, alpha};
        instance.direction = {1.0f, 0.0f};
        freeInstances_.push_back(instance);
    }
}

void ParticleSystem::BuildRibbonMesh(float fade, float recede) {
    ribbonVertices_.clear();
    ribbonIndices_.clear();
    if (!ribbonsEnabled_) {
        return;
    }
    fade = std::clamp(fade, 0.0f, 1.0f);
    recede = std::clamp(recede, 0.0f, 1.0f);
    if (fade <= 1.0e-5f || ribbons_.empty()) {
        return;
    }

    const float depthScale = Lerp(1.0f, kRibbonDepthScale, recede);
    const float brightnessGain =
        kRibbonBrightness * Lerp(1.0f, kRibbonDepthBrightness, recede);
    const float aspect = std::max(aspect_, 0.05f);
    ribbonVertices_.reserve(ribbons_.size() * (kRibbonSegments + 1) * 2);
    ribbonIndices_.reserve(ribbons_.size() * kRibbonSegments * 6);

    for (const Ribbon& r : ribbons_) {
        // Крупная низкочастотная деформация: две медленные гармоники
        // смещают управляющие точки p1/p2 в разные стороны. Вдоль полосы
        // ничего не «бежит» — форма просто плавно изгибается.
        const float waveA = std::sin(time_ * r.swaySpeed + r.swayPhase);
        const float waveB = std::sin(time_ * r.swaySpeed * 0.61f +
                                     r.swayPhase * 1.7f + 1.9f);
        const XMFLOAT2 p0 = r.p0;
        const XMFLOAT2 p1 = {r.p1.x + waveB * r.swayAmpX,
                             r.p1.y + waveA * r.swayAmpY};
        const XMFLOAT2 p2 = {r.p2.x + waveA * r.swayAmpX * 0.55f,
                             r.p2.y - waveA * r.swayAmpY * 0.75f +
                                 waveB * r.swayAmpY * 0.35f};
        const XMFLOAT2 p3 = r.p3;
        const float halfWidth = r.halfWidth * depthScale;
        const float alpha = std::clamp(r.alpha * fade * brightnessGain, 0.0f, 1.0f);
        const std::uint32_t baseVertex =
            static_cast<std::uint32_t>(ribbonVertices_.size());

        for (UINT i = 0; i <= kRibbonSegments; ++i) {
            const float s = static_cast<float>(i) / static_cast<float>(kRibbonSegments);
            const float u = 1.0f - s;
            const float b0 = u * u * u;
            const float b1 = 3.0f * u * u * s;
            const float b2 = 3.0f * u * s * s;
            const float b3 = s * s * s;
            const float bx = b0 * p0.x + b1 * p1.x + b2 * p2.x + b3 * p3.x;
            const float by = b0 * p0.y + b1 * p1.y + b2 * p2.y + b3 * p3.y;

            const float c0 = 3.0f * u * u;
            const float c1 = 6.0f * u * s;
            const float c2 = 3.0f * s * s;
            const float dx = c0 * (p1.x - p0.x) + c1 * (p2.x - p1.x) +
                             c2 * (p3.x - p2.x);
            const float dy = c0 * (p1.y - p0.y) + c1 * (p2.y - p1.y) +
                             c2 * (p3.y - p2.y);
            const float isoX = dx * aspect;
            const float isoY = dy;
            const float isoLength = std::sqrt(isoX * isoX + isoY * isoY);
            float nx = 1.0f;
            float ny = 0.0f;
            if (isoLength > 1.0e-6f) {
                nx = -isoY / isoLength;
                ny = isoX / isoLength;
            }
            // Нормаль хранится в экранных координатах так, что умножение на
            // halfWidth (в единицах половины высоты) сразу даёт смещение.
            const XMFLOAT2 normal = {nx / aspect, ny};
            const XMFLOAT2 center = {bx * depthScale, by * depthScale};

            RibbonVertex left = {};
            left.center = center;
            left.normal = normal;
            left.uv = {s, -1.0f};
            left.halfWidth = halfWidth;
            left.color = {r.color.x, r.color.y, r.color.z, alpha};
            RibbonVertex right = left;
            right.uv = {s, 1.0f};
            ribbonVertices_.push_back(left);
            ribbonVertices_.push_back(right);
        }

        for (UINT i = 0; i < kRibbonSegments; ++i) {
            const std::uint32_t left = baseVertex + i * 2;
            const std::uint32_t right = left + 1;
            const std::uint32_t nextLeft = left + 2;
            const std::uint32_t nextRight = left + 3;
            ribbonIndices_.insert(ribbonIndices_.end(),
                                  {left, right, nextLeft, right, nextRight, nextLeft});
        }
    }
}

bool ParticleSystem::BeginTextCycle() {
    // Свежие системные время и дата — один раз перед каждой новой сборкой текста.
    SYSTEMTIME st = {};
    GetLocalTime(&st);
    wchar_t timeText[16] = {};
    wchar_t dateText[32] = {};
    swprintf_s(timeText, L"%02u:%02u", static_cast<unsigned>(st.wHour),
               static_cast<unsigned>(st.wMinute));
    swprintf_s(dateText, L"%02u.%02u.%04u", static_cast<unsigned>(st.wDay),
               static_cast<unsigned>(st.wMonth), static_cast<unsigned>(st.wYear));

    std::wstring primary;
    std::wstring secondary;
    if (!externalStatus_.empty()) {
        // Статус dsh показывается крупно, во всю доступную область.
        primary = externalStatus_;
        secondary.clear();
    } else if (customText_.empty()) {
        primary = timeText;
        secondary = dateText;
    } else {
        primary = customText_;
        secondary = std::wstring(timeText) + L"   " + dateText;
    }

    if (!textRasterizer_.Render(primary, secondary)) {
        lastError_ = textRasterizer_.LastError();
        return false;
    }

    BuildFreeFlightInstances(1.0f);
    const UINT count = static_cast<UINT>(freeInstances_.size());
    if (count != kParticleCount) {
        lastError_ = L"ParticleSystem: облако частиц имеет неожиданный размер.";
        return false;
    }
    std::vector<XMFLOAT2> points;
    textRasterizer_.SamplePoints(count, rng_, points);
    if (points.size() != count || count == 0) {
        lastError_ = L"DirectWrite: в маске текста не найдено достаточно точек для частиц.";
        return false;
    }

    // Новое случайное смещение центра текста на каждую итерацию — в пределах центра.
    const float centerX = RandRange(rng_, -kCenterJitterX, kCenterJitterX);
    const float centerY = RandRange(rng_, -kCenterJitterY, kCenterJitterY);
    const float canvasAspect = static_cast<float>(textRasterizer_.Width()) /
                               static_cast<float>(textRasterizer_.Height());

    textSlots_.resize(count);
    for (UINT i = 0; i < count; ++i) {
        TextSlot& slot = textSlots_[i];
        slot.start = freeInstances_[i];

        const float u = points[i].x;
        const float v = points[i].y;
        // Маска -> экранные координаты [-1,1]x[-1,1] с сохранением пропорций букв.
        slot.target.x = centerX + ((u - 0.5f) * canvasAspect * kLayoutHeightNorm) / aspect_;
        slot.target.y = centerY + (0.5f - v) * kLayoutHeightNorm;

        const float dx = slot.target.x - slot.start.center.x;
        const float dy = slot.target.y - slot.start.center.y;
        const float length = std::sqrt(dx * dx + dy * dy);
        float normalX = 1.0f;
        float normalY = 0.0f;
        if (length > 1.0e-5f) {
            normalX = -dy / length;
            normalY = dx / length;
        }
        const float side = (i % 2 == 0) ? 1.0f : -1.0f;
        const float bend = side * std::min(0.45f, length * RandRange(rng_, 0.18f, 0.55f));
        slot.control = {0.5f * (slot.start.center.x + slot.target.x) + normalX * bend,
                        0.5f * (slot.start.center.y + slot.target.y) + normalY * bend};

        // Цвет (rgb) не меняется — берём оттенок исходной частицы.
        // Яркость для текста поднимаем у ярких частиц, чтобы буквы читались.
        const bool bright = slot.start.color.w > 0.16f;
        slot.targetAlpha = bright
            ? std::clamp(slot.start.color.w * 1.15f, 0.55f, 1.0f)
            : RandRange(rng_, 0.40f, 0.75f);
        // Нижняя строка (дата) мельче — её точки делаем чуть крупнее и ярче.
        const bool secondaryLine = v > 0.595f;
        slot.targetHalfSize = secondaryLine
            ? RandRange(rng_, 0.0056f, 0.0086f)
            : RandRange(rng_, 0.0046f, 0.0078f);
        if (secondaryLine) {
            slot.targetAlpha = std::min(1.0f, slot.targetAlpha * 1.08f + 0.03f);
        }
        slot.exitEndHalfSize = RandRange(rng_, 0.0025f, 0.0180f);
        slot.phase = RandRange(rng_, 0.0f, 2.0f * kPi);

        // Финальный вылет: у каждой частицы своё случайное направление.
        // Длина пути вычисляется до границы экрана по этому направлению плюс
        // случайный запас, поэтому все частицы гарантированно покидают экран,
        // но не складываются в общие радиальные линии.
        const float exitAngle = RandRange(rng_, 0.0f, 2.0f * kPi);
        slot.exitDirection = {std::cos(exitAngle), std::sin(exitAngle)};
        const float dirX = slot.exitDirection.x;
        const float dirY = slot.exitDirection.y;
        constexpr float kExitBoundary = 1.04f;
        float exitTime = std::numeric_limits<float>::max();
        if (dirX > 1.0e-4f) {
            exitTime = std::min(exitTime, (kExitBoundary - slot.target.x) / dirX);
        } else if (dirX < -1.0e-4f) {
            exitTime = std::min(exitTime, (-kExitBoundary - slot.target.x) / dirX);
        }
        if (dirY > 1.0e-4f) {
            exitTime = std::min(exitTime, (kExitBoundary - slot.target.y) / dirY);
        } else if (dirY < -1.0e-4f) {
            exitTime = std::min(exitTime, (-kExitBoundary - slot.target.y) / dirY);
        }
        if (!(exitTime > 0.0f) || !std::isfinite(exitTime)) {
            exitTime = 0.0f;
        }
        slot.exitDistance = exitTime + RandRange(rng_, 0.15f, 0.75f);
        slot.exitDelay = RandRange(rng_, 0.0f, 0.32f);
        slot.exitEase = RandRange(rng_, 1.5f, 2.8f);
    }

    phase_ = Phase::FormingText;
    stateTime_ = 0.0f;
    BuildForming(0.0f);
    return true;
}

void ParticleSystem::SetExternalStatus(const std::wstring& status) {
    if (status == externalStatus_) {
        return; // повторно отправленный тот же статус не сбрасывает таймер
    }
    externalStatus_ = status;
    if (phase_ == Phase::Idle) {
        // Не ждём конца 11–11.5-секундного IDLE: начинаем собирать статус
        // вскоре после его получения.
        idleDuration_ = (std::min)(idleDuration_, stateTime_ + 0.25f);
    } else {
        // Текущий текст доигрывает; после FLY_OUT и ENTERING начинаем новый
        // текст почти без паузы в IDLE.
        forceQuickNextCycle_ = true;
    }
}

void ParticleSystem::SetRibbonsEnabled(bool enabled) {
    if (ribbonsEnabled_ == enabled) {
        if (!enabled) {
            ribbonVertices_.clear();
            ribbonIndices_.clear();
        }
        return;
    }
    ribbonsEnabled_ = enabled;
    if (enabled) {
        RebuildRibbons();
    } else {
        ribbons_.clear();
        ribbonVertices_.clear();
        ribbonIndices_.clear();
    }
}

void ParticleSystem::BuildForming(float progress) {
    const float e = EaseInOutCubic(std::clamp(progress, 0.0f, 1.0f));
    instances_.resize(textSlots_.size());
    for (size_t i = 0; i < textSlots_.size(); ++i) {
        const TextSlot& slot = textSlots_[i];
        const float u = 1.0f - e;
        XMFLOAT2 position = {
            u * u * slot.start.center.x + 2.0f * u * e * slot.control.x + e * e * slot.target.x,
            u * u * slot.start.center.y + 2.0f * u * e * slot.control.y + e * e * slot.target.y,
        };

        ParticleInstance instance = slot.start; // rgb, direction, padding — как в полёте
        instance.center = position;
        instance.halfWidth = Lerp(slot.start.halfWidth, slot.targetHalfSize, e);
        instance.halfLength = Lerp(slot.start.halfLength, slot.targetHalfSize, e);
        instance.color.w = std::clamp(Lerp(slot.start.color.w, slot.targetAlpha, e), 0.0f, 1.0f);
        instances_[i] = instance;
    }
}

void ParticleSystem::BuildShowing(float elapsed) {
    instances_.resize(textSlots_.size());
    const float time = elapsed;
    for (size_t i = 0; i < textSlots_.size(); ++i) {
        const TextSlot& slot = textSlots_[i];
        const float twinkle = 0.88f + 0.12f * std::sin(time * 2.0f + slot.phase);
        // Едва заметное «дыхание» удерживает текст живым, не мешая чтению.
        const float bobX = std::cos(time * 0.9f + slot.phase * 1.7f) * 0.0006f;
        const float bobY = std::sin(time * 1.1f + slot.phase) * 0.0006f;

        ParticleInstance instance = {};
        instance.center = {slot.target.x + bobX, slot.target.y + bobY};
        instance.halfWidth = slot.targetHalfSize;
        instance.halfLength = slot.targetHalfSize;
        instance.color = {slot.start.color.x, slot.start.color.y, slot.start.color.z,
                          std::clamp(slot.targetAlpha * twinkle, 0.0f, 1.0f)};
        instance.direction = {1.0f, 0.0f};
        instances_[i] = instance;
    }
}

void ParticleSystem::BuildFlyOut(float progress) {
    const float p = std::clamp(progress, 0.0f, 1.0f);
    const float elapsed = kShowingDuration + p * kFlyOutDuration;
    instances_.resize(textSlots_.size());

    for (size_t i = 0; i < textSlots_.size(); ++i) {
        const TextSlot& slot = textSlots_[i];
        // В p=0 позиция и мерцание совпадают с последним кадром SHOWING_TEXT.
        const float twinkle = 0.88f + 0.12f * std::sin(elapsed * 2.0f + slot.phase);
        const float bobX = std::cos(elapsed * 0.9f + slot.phase * 1.7f) * 0.0006f;
        const float bobY = std::sin(elapsed * 1.1f + slot.phase) * 0.0006f;
        const float localP = std::clamp(
            (p - slot.exitDelay) / std::max(0.001f, 1.0f - slot.exitDelay),
            0.0f, 1.0f);
        const float travel = std::pow(localP, slot.exitEase);
        const float distance = slot.exitDistance * travel;

        ParticleInstance instance = {};
        instance.center = {
            slot.target.x + bobX + slot.exitDirection.x * distance,
            slot.target.y + bobY + slot.exitDirection.y * distance,
        };
        const float halfSize = Lerp(slot.targetHalfSize, slot.exitEndHalfSize,
                                    SmoothStep(0.0f, 1.0f, p));
        instance.halfWidth = halfSize;
        instance.halfLength = halfSize;
        instance.color = {slot.start.color.x, slot.start.color.y, slot.start.color.z,
                          std::clamp(slot.targetAlpha * twinkle, 0.0f, 1.0f)};
        instance.direction = {1.0f, 0.0f};
        instances_[i] = instance;
    }
}

bool ParticleSystem::Update(float deltaSeconds, float aspectRatio) {
    if (aspectRatio > 0.05f && aspectRatio < 20.0f) {
        aspect_ = aspectRatio;
    }
    if (!(deltaSeconds > 0.0f)) {
        deltaSeconds = 0.0f;
    }
    deltaSeconds = std::min(deltaSeconds, 0.1f); // защита от рывка после паузы

    if (deltaSeconds > 0.0f) {
        time_ += deltaSeconds;
        AdvanceFreeFlight(deltaSeconds);
    }

    switch (phase_) {
    case Phase::Entering:
        stateTime_ += deltaSeconds;
        if (stateTime_ >= kEnteringDuration) {
            phase_ = Phase::Idle;
            stateTime_ = 0.0f;
            if (forceQuickNextCycle_) {
                idleDuration_ = 0.25f;
                forceQuickNextCycle_ = false;
            } else {
                idleDuration_ = RandRange(rng_, kIdleMinDuration, kIdleMaxDuration);
            }
            BuildFreeFlightInstances(1.0f);
            instances_ = freeInstances_;
        } else {
            BuildEntering(stateTime_ / kEnteringDuration);
        }
        break;

    case Phase::Idle:
        stateTime_ += deltaSeconds;
        BuildFreeFlightInstances(1.0f);
        instances_ = freeInstances_;
        if (stateTime_ >= idleDuration_) {
            if (!BeginTextCycle()) {
                return false;
            }
        }
        break;

    case Phase::FormingText:
        stateTime_ += deltaSeconds;
        if (stateTime_ >= kFormingDuration) {
            phase_ = Phase::ShowingText;
            stateTime_ = 0.0f;
            BuildShowing(0.0f);
        } else {
            BuildForming(stateTime_ / kFormingDuration);
        }
        break;

    case Phase::ShowingText:
        stateTime_ += deltaSeconds;
        if (stateTime_ >= kShowingDuration) {
            phase_ = Phase::FlyOut;
            stateTime_ = 0.0f;
            BuildFlyOut(0.0f);
        } else {
            BuildShowing(stateTime_);
        }
        break;

    case Phase::FlyOut:
        stateTime_ += deltaSeconds;
        if (stateTime_ >= kFlyOutDuration) {
            // Все частицы уже за экраном. Назначаем им новые стартовые места
            // за границами и начинаем следующий цикл с ENTERING.
            phase_ = Phase::Entering;
            stateTime_ = 0.0f;
            // Новая тема и форма лент начинают проявляться сразу с ENTERING.
            if (ribbonsEnabled_) {
                RebuildRibbons();
            }
            PrepareEnteringStarts();
            BuildEntering(0.0f);
        } else {
            BuildFlyOut(stateTime_ / kFlyOutDuration);
        }
        break;
    }

    float ribbonFade = 0.0f;
    float ribbonRecede = 0.0f;
    if (phase_ == Phase::Entering) {
        ribbonFade = SmoothStep(0.0f, kRibbonFadeInDuration, stateTime_);
    } else if (phase_ == Phase::Idle) {
        ribbonFade = 1.0f;
    } else if (phase_ == Phase::FormingText) {
        ribbonFade = 1.0f;
        ribbonRecede = SmoothStep(0.0f, 1.0f, stateTime_ / kFormingDuration);
    } else if (phase_ == Phase::ShowingText) {
        ribbonFade = 1.0f;
        ribbonRecede = 1.0f;
    } else if (phase_ == Phase::FlyOut) {
        ribbonFade = 1.0f - SmoothStep(0.0f, 1.0f, stateTime_ / kFlyOutDuration);
        ribbonRecede = 1.0f;
    }
    BuildRibbonMesh(ribbonFade, ribbonRecede);

    return true;
}
