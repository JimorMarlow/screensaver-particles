// ============================================================================
// ParticleSystem — CPU-симуляция частиц, лент и текстового FSM (Этапы 3–4).
// ============================================================================

#include "particle_system.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <random>

using DirectX::XMFLOAT2;
using DirectX::XMFLOAT3;
using DirectX::XMFLOAT4;

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr int kMoteCount = 420;
// Дополнительные частицы проявляются только в FORMING/SHOWING/SCATTERING:
// 772 базовых слота + 828 = 1600 частиц на тексте.
constexpr UINT kExtraTextParticles = 828;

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

// Тайминги FSM из плана (секунды).
constexpr float kIdleMinDuration = 10.0f;
constexpr float kIdleMaxDuration = 15.0f;
constexpr float kFormingDuration = 3.0f;
constexpr float kShowingDuration = 5.0f;
constexpr float kScatteringDuration = 2.4f;
constexpr float kIdleFadeInDuration = 1.0f;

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

float Wrap01(float value) {
    value -= std::floor(value);
    return value;
}

float Length2D(const XMFLOAT2& value) {
    return std::sqrt(value.x * value.x + value.y * value.y);
}

} // namespace

bool ParticleSystem::Initialize(const std::wstring& customText, float aspectRatio) {
    motes_.clear();
    ribbons_.clear();
    freeInstances_.clear();
    instances_.clear();
    textSlots_.clear();
    time_ = 0.0f;
    stateTime_ = 0.0f;
    phase_ = Phase::Idle;
    customText_ = customText;
    externalStatus_.clear();
    forceQuickNextCycle_ = false;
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

    // --- Ленты: несколько длинных S-образных кривых Безье -------------------
    auto addRibbon = [this](XMFLOAT2 p0, XMFLOAT2 p1, XMFLOAT2 p2, XMFLOAT2 p3,
                            float halfWidth, float stretch, float speed, float phase,
                            float wobbleAmp, float wobbleFreq, float wobbleSpeed,
                            float alpha, XMFLOAT3 tint, int beads) {
        Ribbon r = {};
        r.p0 = p0;
        r.p1 = p1;
        r.p2 = p2;
        r.p3 = p3;
        r.halfWidth = halfWidth;
        r.stretch = stretch;
        r.speed = speed;
        r.phase = phase;
        r.wobbleAmp = wobbleAmp;
        r.wobbleFreq = wobbleFreq;
        r.wobbleSpeed = wobbleSpeed;
        r.alpha = alpha;
        r.color = {tint.x, tint.y, tint.z, 1.0f};
        r.beads = beads;
        ribbons_.push_back(r);
    };

    addRibbon({-0.98f, -0.36f}, {-0.42f, 0.62f}, {0.16f, -0.58f}, {0.98f, 0.18f},
              0.042f, 4.4f, 0.032f, 0.10f, 0.022f, 1.4f, 0.42f, 0.060f,
              {0.045f, 0.30f, 1.0f}, 84);
    addRibbon({-0.94f, 0.28f}, {-0.48f, 0.92f}, {0.35f, 0.92f}, {0.94f, 0.10f},
              0.031f, 4.1f, 0.038f, 0.45f, 0.020f, 1.2f, 0.36f, 0.050f,
              {0.060f, 0.46f, 1.0f}, 72);
    addRibbon({-0.95f, -0.58f}, {-0.40f, -0.96f}, {0.42f, -0.72f}, {0.94f, -0.12f},
              0.028f, 3.8f, 0.030f, 0.72f, 0.018f, 1.5f, 0.30f, 0.047f,
              {0.120f, 0.24f, 1.0f}, 72);
    addRibbon({-0.25f, -0.92f}, {0.15f, -0.25f}, {0.25f, 0.25f}, {0.88f, 0.88f},
              0.024f, 3.6f, 0.048f, 0.25f, 0.015f, 1.7f, 0.48f, 0.041f,
              {0.050f, 0.42f, 1.0f}, 64);
    addRibbon({-0.86f, -0.08f}, {-0.25f, 0.45f}, {0.32f, -0.35f}, {0.84f, 0.45f},
              0.019f, 4.2f, 0.052f, 0.60f, 0.014f, 1.6f, 0.50f, 0.038f,
              {0.220f, 0.34f, 1.0f}, 60);

    // --- Частицы: пыль, боке и яркие искры (палитра не меняется) -----------
    motes_.reserve(kMoteCount);
    for (int i = 0; i < kMoteCount; ++i) {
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
        m.anchor.x = (Rand01(rng_) + Rand01(rng_) - 1.0f) * 0.80f;
        m.anchor.y = (Rand01(rng_) + Rand01(rng_) - 1.0f) * 0.74f;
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

    BuildFreeFlightInstances(0.0f);
    instances_ = freeInstances_;
    return true;
}

XMFLOAT2 ParticleSystem::BezierPoint(const Ribbon& ribbon, float s) {
    const float u = 1.0f - s;
    const float b0 = u * u * u;
    const float b1 = 3.0f * u * u * s;
    const float b2 = 3.0f * u * s * s;
    const float b3 = s * s * s;
    return {b0 * ribbon.p0.x + b1 * ribbon.p1.x + b2 * ribbon.p2.x + b3 * ribbon.p3.x,
            b0 * ribbon.p0.y + b1 * ribbon.p1.y + b2 * ribbon.p2.y + b3 * ribbon.p3.y};
}

XMFLOAT2 ParticleSystem::BezierDerivative(const Ribbon& ribbon, float s) {
    const float u = 1.0f - s;
    const float c0 = 3.0f * u * u;
    const float c1 = 6.0f * u * s;
    const float c2 = 3.0f * s * s;
    return {c0 * (ribbon.p1.x - ribbon.p0.x) + c1 * (ribbon.p2.x - ribbon.p1.x) +
                c2 * (ribbon.p3.x - ribbon.p2.x),
            c0 * (ribbon.p1.y - ribbon.p0.y) + c1 * (ribbon.p2.y - ribbon.p1.y) +
                c2 * (ribbon.p3.y - ribbon.p2.y)};
}

void ParticleSystem::AdvanceFreeFlight(float deltaSeconds) {
    for (Mote& m : motes_) {
        m.phaseX += m.omegaX * deltaSeconds;
        m.phaseY += m.omegaY * deltaSeconds;
        m.twinklePhase += m.twinkleSpeed * deltaSeconds;
    }
    for (Ribbon& r : ribbons_) {
        r.phase = Wrap01(r.phase + r.speed * deltaSeconds);
    }
}

void ParticleSystem::BuildFreeFlightInstances(float fade) {
    freeInstances_.clear();
    freeInstances_.reserve(motes_.size() + 512);
    fade = std::clamp(fade, 0.0f, 1.0f);

    // --- Обычные частицы ----------------------------------------------------
    for (const Mote& m : motes_) {
        const float x = m.anchor.x +
                        m.radius.x * (std::sin(m.phaseX) +
                                      0.25f * std::sin(2.0f * m.phaseY + 0.7f));
        const float y = m.anchor.y +
                        m.radius.y * (std::sin(m.phaseY) +
                                      0.22f * std::cos(1.6f * m.phaseX));
        const float twinkle =
            1.0f - m.twinkleDepth * (0.5f + 0.5f * std::sin(m.twinklePhase));
        const float alpha = std::clamp(m.color.w * twinkle * fade, 0.0f, 1.0f);

        ParticleInstance instance = {};
        instance.center = {x, y};
        instance.halfWidth = m.halfSize;
        instance.halfLength = m.halfSize;
        instance.color = {m.color.x, m.color.y, m.color.z, alpha};
        instance.direction = {1.0f, 0.0f};
        freeInstances_.push_back(instance);
    }

    // --- Частицы-ленты (включая невидимые концы: для FSM это стабильные слоты) --
    for (const Ribbon& r : ribbons_) {
        if (r.beads <= 0) {
            continue;
        }
        for (int j = 0; j < r.beads; ++j) {
            const float s = Wrap01(r.phase + static_cast<float>(j) / static_cast<float>(r.beads));
            XMFLOAT2 point = BezierPoint(r, s);
            XMFLOAT2 deriv = BezierDerivative(r, s);
            float derivLength = Length2D(deriv);
            if (derivLength < 1.0e-6f) {
                deriv = {1.0f, 0.0f};
                derivLength = 1.0f;
            }
            const XMFLOAT2 tangent = {deriv.x / derivLength, deriv.y / derivLength};
            const XMFLOAT2 normal = {-tangent.y, tangent.x};

            const float waveAngle = 2.0f * kPi * r.wobbleFreq * s + time_ * r.wobbleSpeed;
            const float wave = std::sin(waveAngle) * r.wobbleAmp * std::sin(kPi * s);
            point.x += normal.x * wave;
            point.y += normal.y * wave;

            const float waveDeriv =
                std::cos(waveAngle) * r.wobbleAmp * std::sin(kPi * s) *
                    (2.0f * kPi * r.wobbleFreq) +
                std::sin(waveAngle) * r.wobbleAmp * kPi * std::cos(kPi * s);
            XMFLOAT2 bentTangent = {deriv.x + normal.x * waveDeriv,
                                     deriv.y + normal.y * waveDeriv};
            float bentLength = Length2D(bentTangent);
            if (bentLength < 1.0e-6f) {
                bentTangent = {1.0f, 0.0f};
                bentLength = 1.0f;
            }
            bentTangent.x /= bentLength;
            bentTangent.y /= bentLength;

            const float taper = std::pow(std::max(0.0f, std::sin(kPi * s)), 0.75f);
            const float widthScale = 0.35f + 0.65f * taper;
            const float halfWidth = r.halfWidth * widthScale;
            const float halfLength = halfWidth * r.stretch;

            const float envelope =
                SmoothStep(0.0f, 0.12f, s) * (1.0f - SmoothStep(0.80f, 0.99f, s));
            const float alpha = std::clamp(r.alpha * envelope * fade, 0.0f, 1.0f);

            ParticleInstance instance = {};
            instance.center = point;
            instance.halfWidth = halfWidth;
            instance.halfLength = halfLength;
            instance.color = {r.color.x, r.color.y, r.color.z, alpha};
            instance.direction = bentTangent;
            freeInstances_.push_back(instance); // даже при alpha == 0 — стабильный слот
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
    const UINT baseCount = static_cast<UINT>(freeInstances_.size());
    const UINT count = baseCount + kExtraTextParticles;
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
        if (i < baseCount) {
            slot.start = freeInstances_[i];
        } else {
            // Дополнительные частицы для читаемости текста: в IDLE их нет,
            // они проявляются из разлетающихся точек и садятся на контур букв.
            slot.start = {};
            const float incomingAngle = RandRange(rng_, 0.0f, 2.0f * kPi);
            const float originX = centerX + std::cos(incomingAngle) * RandRange(rng_, 0.25f, 0.95f);
            const float originY = centerY + std::sin(incomingAngle) * RandRange(rng_, 0.20f, 0.80f);
            slot.start.center = {originX, originY};
            slot.start.halfWidth = RandRange(rng_, 0.0015f, 0.0040f);
            slot.start.halfLength = slot.start.halfWidth;
            slot.start.direction = {1.0f, 0.0f};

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
            const float tintScale = RandRange(rng_, 0.75f, 1.60f);
            const XMFLOAT3 tint = kParticlePalette[colorIndex];
            slot.start.color = {tint.x * tintScale, tint.y * tintScale, tint.z * tintScale, 0.0f};
        }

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

        // Цвет (rgb) не меняется — берём оттенок исходной частицы/ленты.
        // Яркость для текста поднимаем у тонких частиц лент, чтобы буквы читались.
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
        slot.scatterEndHalfSize = RandRange(rng_, 0.0025f, 0.0180f);
        slot.phase = RandRange(rng_, 0.0f, 2.0f * kPi);

        // Направление разлёта: наружу от центра текста + случайный разброс.
        float radialX = slot.target.x - centerX;
        float radialY = slot.target.y - centerY;
        const float radialLength = std::sqrt(radialX * radialX + radialY * radialY);
        if (radialLength > 1.0e-4f) {
            radialX /= radialLength;
            radialY /= radialLength;
        } else {
            radialX = 0.0f;
            radialY = 0.0f;
        }
        const float angle = RandRange(rng_, 0.0f, 2.0f * kPi);
        float dirX = radialX * 0.8f + std::cos(angle) * 0.6f;
        float dirY = radialY * 0.8f + std::sin(angle) * 0.6f;
        const float dirLength = std::sqrt(dirX * dirX + dirY * dirY);
        if (dirLength > 1.0e-5f) {
            dirX /= dirLength;
            dirY /= dirLength;
        } else {
            dirX = 1.0f;
            dirY = 0.0f;
        }
        const float speed = RandRange(rng_, 0.30f, 0.85f);
        slot.scatterVelocity = {dirX * speed, dirY * speed};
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
        // Не ждём конца 10–15-секундного IDLE: начинаем собирать статус
        // вскоре после его получения.
        idleDuration_ = (std::min)(idleDuration_, stateTime_ + 0.25f);
    } else {
        // Текущий текст доигрывает; после SCATTERING сразу начинаем новый цикл.
        forceQuickNextCycle_ = true;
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

void ParticleSystem::BuildScattering(float progress) {
    const float p = std::clamp(progress, 0.0f, 1.0f);
    const float travel = p * (2.0f - p); // быстрый старт, плавное торможение
    const float fade = (1.0f - p) * (1.0f - p);
    instances_.resize(textSlots_.size());

    for (size_t i = 0; i < textSlots_.size(); ++i) {
        const TextSlot& slot = textSlots_[i];
        const float distance = travel * kScatteringDuration;

        ParticleInstance instance = {};
        instance.center = {slot.target.x + slot.scatterVelocity.x * distance,
                           slot.target.y + slot.scatterVelocity.y * distance};
        const float halfSize = Lerp(slot.targetHalfSize, slot.scatterEndHalfSize,
                                    SmoothStep(0.0f, 1.0f, p));
        instance.halfWidth = halfSize;
        instance.halfLength = halfSize;
        instance.color = {slot.start.color.x, slot.start.color.y, slot.start.color.z,
                          std::clamp(slot.targetAlpha * fade, 0.0f, 1.0f)};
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
    case Phase::Idle:
        stateTime_ += deltaSeconds;
        BuildFreeFlightInstances(SmoothStep(0.0f, kIdleFadeInDuration, stateTime_));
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
            phase_ = Phase::Scattering;
            stateTime_ = 0.0f;
            BuildScattering(0.0f);
        } else {
            BuildShowing(stateTime_);
        }
        break;

    case Phase::Scattering:
        stateTime_ += deltaSeconds;
        if (stateTime_ >= kScatteringDuration) {
            phase_ = Phase::Idle;
            stateTime_ = 0.0f;
            if (forceQuickNextCycle_) {
                idleDuration_ = 0.25f;
                forceQuickNextCycle_ = false;
            } else {
                idleDuration_ = RandRange(rng_, kIdleMinDuration, kIdleMaxDuration);
            }
            BuildFreeFlightInstances(0.0f);
            instances_ = freeInstances_;
        } else {
            BuildScattering(stateTime_ / kScatteringDuration);
        }
        break;
    }

    return true;
}
