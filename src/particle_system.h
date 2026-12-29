#pragma once

// ============================================================================
// ParticleSystem — CPU-симуляция частиц, лент и текстовой анимации (Этапы 3–4).
//
// Модуль не зависит от DirectX 12: частицы хранятся в std::vector, двигаются
// по синусоидальным орбитам (обычные частицы) и кубическим кривым Безье
// (ленты). DX12Renderer загружает готовый массив ParticleInstance в GPU.
//
// Этап 4: конечный автомат
//   Idle (10–15 c) -> FormingText -> ShowingText (5 c) -> Scattering -> Idle.
// В фазе FormingText частицы летят к контуру букв, полученному DirectWrite.
// Каждая новая итерация получает свежие время/дату и новое случайное
// смещение центра текста. Ленты — отдельный фоновый слой: они остаются
// позади частиц и текста, а после каждого показа текста получают новую
// случайную форму и один из десяти тёмных цветов.
// ============================================================================

#include <DirectXMath.h>
#include <cstdint>
#include <random>
#include <string>
#include <vector>

#include "text_rasterizer.h"

// Один экземпляр частицы. Раскладка должна совпадать с particles.hlsl
// (INSTANCE_CENTER / INSTANCE_SIZE / INSTANCE_COLOR / INSTANCE_DIRECTION).
struct ParticleInstance {
    DirectX::XMFLOAT2 center;    // центр в экранных координатах [-1, 1] x [-1, 1]
    float halfWidth;             // полуширина (в единицах половины высоты экрана)
    float halfLength;            // половина длины вдоль direction
    DirectX::XMFLOAT4 color;     // rgb — линейный HDR-цвет, a — яркость/прозрачность
    DirectX::XMFLOAT2 direction; // касательная в экранных координатах (не нормируем)
    float pad0;
    float pad1;
};

static_assert(sizeof(ParticleInstance) == 48,
              "ParticleInstance layout must match the HLSL vertex input layout");

class ParticleSystem {
public:
    enum class Phase {
        Idle,          // свободный полёт
        FormingText,   // притяжение к точкам букв
        ShowingText,   // удержание текста
        Scattering     // разлёт частиц
    };

    // customText — необязательный текст из командной строки; если пуст,
    // показываются системные время и дата.
    bool Initialize(const std::wstring& customText, float aspectRatio);

    // Продвинуть FSM/симуляцию на deltaSeconds и пересобрать экземпляры GPU.
    bool Update(float deltaSeconds, float aspectRatio);

    // Внешний статус от dsh (Этап 5). Пустая строка — вернуться к времени/дате.
    // Новое значение подхватывается на ближайшей сборке текста; в IDLE
    // ближайшая сборка ускоряется, чтобы статус появился без долгого ожидания.
    void SetExternalStatus(const std::wstring& status);

    const ParticleInstance* Instances() const { return instances_.data(); }
    std::uint32_t InstanceCount() const {
        return static_cast<std::uint32_t>(instances_.size());
    }
    const ParticleInstance* RibbonInstances() const { return ribbonInstances_.data(); }
    std::uint32_t RibbonInstanceCount() const {
        return static_cast<std::uint32_t>(ribbonInstances_.size());
    }

    float ElapsedSeconds() const { return time_; }
    Phase CurrentPhase() const { return phase_; }
    float StateElapsedSeconds() const { return stateTime_; }
    const std::wstring& LastError() const { return lastError_; }

private:
    // Светящаяся частица, движущаяся по ограниченной синусоидальной орбите.
    struct Mote {
        DirectX::XMFLOAT2 anchor;
        DirectX::XMFLOAT2 radius;
        float phaseX = 0.0f;
        float phaseY = 0.0f;
        float omegaX = 0.0f;
        float omegaY = 0.0f;
        float halfSize = 0.0f;
        float twinklePhase = 0.0f;
        float twinkleSpeed = 0.0f;
        float twinkleDepth = 0.0f;
        DirectX::XMFLOAT4 color = {0.1f, 0.4f, 1.0f, 1.0f}; // rgb, a = baseAlpha
    };

    // Лента: поток мягких вытянутых частиц вдоль кубической кривой Безье.
    struct Ribbon {
        DirectX::XMFLOAT2 p0;
        DirectX::XMFLOAT2 p1;
        DirectX::XMFLOAT2 p2;
        DirectX::XMFLOAT2 p3;
        float halfWidth = 0.0f;
        float stretch = 1.0f;
        float speed = 0.0f;       // циклов кривой в секунду
        float phase = 0.0f;       // бегущий сдвиг вдоль кривой [0, 1)
        float wobbleAmp = 0.0f;
        float wobbleFreq = 0.0f;
        float wobbleSpeed = 0.0f;
        float alpha = 0.0f;
        DirectX::XMFLOAT4 color = {0.1f, 0.4f, 1.0f, 1.0f};
        int beads = 0;
    };

    // Постоянная «ниточка» частицы на время текстового цикла.
    struct TextSlot {
        ParticleInstance start = {};     // снимок свободного полёта на старте FORMING
        DirectX::XMFLOAT2 target = {};    // конечная точка буквы (эквивалент экрана)
        DirectX::XMFLOAT2 control = {};   // контрольная точка квадратичной Безье
        DirectX::XMFLOAT2 scatterVelocity = {}; // нормализованных единиц в секунду
        float targetHalfSize = 0.0f;     // радиус светящейся точки в букве
        float targetAlpha = 0.0f;
        float scatterEndHalfSize = 0.0f;
        float phase = 0.0f;               // индивидуальная фаза мерцания
    };

    static DirectX::XMFLOAT2 BezierPoint(const Ribbon& ribbon, float s);
    static DirectX::XMFLOAT2 BezierDerivative(const Ribbon& ribbon, float s);

    // Свободный полёт motes (без лент).
    void BuildFreeFlightInstances(float fade);
    // Фоновые ленты: всегда рисуются отдельным проходом до частиц.
    // recede = 0..1: плавный уход лент вглубь (яркость и размер ещё вдвое),
    // пока частицы собираются в текст и текст показан.
    void BuildRibbonInstances(float fade, float recede);
    // Новая случайная форма и цвет лент (не совпадает с предыдущим цветом).
    void RebuildRibbons();
    void AdvanceFreeFlight(float deltaSeconds);

    // Переходы FSM.
    bool BeginTextCycle(); // рендер времени/даты DirectWrite и выбор новых целей
    void BuildForming(float progress);
    void BuildShowing(float elapsed);
    void BuildScattering(float progress);

    std::vector<Mote> motes_;
    std::vector<Ribbon> ribbons_;
    std::vector<ParticleInstance> freeInstances_; // слоты свободного полёта
    std::vector<ParticleInstance> ribbonInstances_; // фоновый слой лент
    std::vector<ParticleInstance> instances_;     // итог для GPU
    std::vector<TextSlot> textSlots_;

    TextRasterizer textRasterizer_;
    std::mt19937 rng_;
    std::wstring customText_;
    std::wstring externalStatus_;
    std::wstring lastError_;
    bool forceQuickNextCycle_ = false;
    int ribbonThemeIndex_ = -1;
    int ribbonThemeBag_[10] = {};
    int ribbonThemeBagPos_ = 10;

    Phase phase_ = Phase::Idle;
    float stateTime_ = 0.0f;
    float idleDuration_ = 12.0f;
    float time_ = 0.0f;
    float aspect_ = 16.0f / 9.0f;
};
