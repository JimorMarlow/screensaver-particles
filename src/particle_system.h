#pragma once

// ============================================================================
// ParticleSystem — CPU-симуляция частиц, лент и текстовой анимации (Этапы 3–4).
//
// Модуль не зависит от DirectX 12: частицы хранятся в std::vector, двигаются
// по синусоидальным орбитам (обычные частицы) и кубическим кривым Безье
// (ленты). DX12Renderer загружает готовый массив ParticleInstance в GPU.
//
// Конечный автомат:
//   Entering -> Idle (11–11.5 c) -> FormingText -> ShowingText (5 c) -> FlyOut
//   -> сброс -> Entering.
// Все 1600 частиц участвуют во всех фазах. В Entering они летят из-за экрана
// к своим местам по случайным траекториям, в FlyOut — разлетаются по
// индивидуальным случайным направлениям за пределы экрана.
// В FormingText частицы летят к контуру букв, полученному DirectWrite.
// Каждая новая итерация получает свежие время/дату и новое случайное
// смещение центра текста. Ленты — отдельный фоновый слой непрерывных полос
// постоянной ширины: они остаются позади частиц и текста, медленно изгибаются,
// а после каждого показа текста получают новую случайную форму и один из
// десяти тёмных цветов.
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

// Вершина непрерывной полосы фоновой ленты. position вычисляется в VS как
// center + normal * halfWidth * uv.y; запись совпадает с RibbonInputLayout.
struct RibbonVertex {
    DirectX::XMFLOAT2 center;    // точка осевой линии в экранных координатах
    DirectX::XMFLOAT2 normal;    // единичная нормаль в экранных единицах (с учётом aspect)
    DirectX::XMFLOAT2 uv;        // x = параметр вдоль кривой [0,1], y = сторона [-1,1]
    float halfWidth;             // постоянная полуширина в единицах половины высоты
    float pad;
    DirectX::XMFLOAT4 color;     // rgb — HDR-цвет, a — общий множитель прозрачности
};

static_assert(sizeof(RibbonVertex) == 48,
              "RibbonVertex layout must match the HLSL ribbon input layout");

class ParticleSystem {
public:
    static constexpr UINT kRibbonCount = 5;
    static constexpr UINT kRibbonSegments = 96;
    static constexpr UINT kMaxRibbonVertices = kRibbonCount * (kRibbonSegments + 1) * 2;
    static constexpr UINT kMaxRibbonIndices = kRibbonCount * kRibbonSegments * 6;

    enum class Phase {
        Entering,      // вылет из-за экрана и торможение в начальное облако
        Idle,          // свободный полёт в облаке
        FormingText,   // притяжение к точкам букв
        ShowingText,   // удержание текста
        FlyOut         // радиальный разлёт из центра за пределы экрана
    };

    // customText — необязательный текст из командной строки; если пуст,
    // показываются системные время и дата. ribbonsEnabled=false отключает
    // построение фонового ribbon-слоя (частицы и текст работают как обычно).
    bool Initialize(const std::wstring& customText, float aspectRatio,
                    bool ribbonsEnabled = true);

    // Продвинуть FSM/симуляцию на deltaSeconds и пересобрать экземпляры GPU.
    bool Update(float deltaSeconds, float aspectRatio);

    // Внешний статус от dsh (Этап 5). Пустая строка — вернуться к времени/дате.
    // Новое значение подхватывается на ближайшей сборке текста; в IDLE
    // ближайшая сборка ускоряется, чтобы статус появился без долгого ожидания.
    void SetExternalStatus(const std::wstring& status);

    // Живое переключение фоновых лент без перезапуска цикла.
    void SetRibbonsEnabled(bool enabled);
    bool RibbonsEnabled() const { return ribbonsEnabled_; }

    const ParticleInstance* Instances() const { return instances_.data(); }
    std::uint32_t InstanceCount() const {
        return static_cast<std::uint32_t>(instances_.size());
    }
    const RibbonVertex* RibbonVertices() const { return ribbonVertices_.data(); }
    std::uint32_t RibbonVertexCount() const {
        return static_cast<std::uint32_t>(ribbonVertices_.size());
    }
    const std::uint32_t* RibbonIndices() const { return ribbonIndices_.data(); }
    std::uint32_t RibbonIndexCount() const {
        return static_cast<std::uint32_t>(ribbonIndices_.size());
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
        DirectX::XMFLOAT2 entryStart = {}; // старт вне экрана на текущий цикл
        float entryDelay = 0.0f;           // индивидуальная задержка старта [0,1)
        float entryEase = 3.0f;            // индивидуальная кривая торможения
    };

    // Лента: непрерывная полоса постоянной ширины вдоль кубической Безье.
    // p1/p2 — базовые положения контрольных точек; в BuildRibbonMesh они
    // медленно смещаются синусами, деформируя форму крупными масштабами.
    struct Ribbon {
        DirectX::XMFLOAT2 p0;
        DirectX::XMFLOAT2 p1;
        DirectX::XMFLOAT2 p2;
        DirectX::XMFLOAT2 p3;
        float halfWidth = 0.0f;
        float swayPhase = 0.0f;
        float swaySpeed = 0.0f;
        float swayAmpX = 0.0f;
        float swayAmpY = 0.0f;
        float alpha = 0.0f;
        DirectX::XMFLOAT4 color = {0.1f, 0.4f, 1.0f, 1.0f};
    };

    // Постоянная «ниточка» частицы на время текстового цикла.
    struct TextSlot {
        ParticleInstance start = {};     // снимок свободного полёта на старте FORMING
        DirectX::XMFLOAT2 target = {};    // конечная точка буквы (эквивалент экрана)
        DirectX::XMFLOAT2 control = {};   // контрольная точка квадратичной Безье
        DirectX::XMFLOAT2 exitDirection = {};   // случайное направление вылета
        float exitDistance = 0.0f;              // запас пути за пределы экрана
        float exitDelay = 0.0f;                 // индивидуальная задержка вылета [0,1)
        float exitEase = 2.0f;                  // индивидуальный разгон вылета
        float targetHalfSize = 0.0f;     // радиус светящейся точки в букве
        float targetAlpha = 0.0f;
        float exitEndHalfSize = 0.0f;
        float phase = 0.0f;               // индивидуальная фаза мерцания
    };

    DirectX::XMFLOAT2 MotePosition(const Mote& mote) const;
    float MoteTwinkle(const Mote& mote) const;

    // Свободный полёт motes в облаке (без лент).
    void BuildFreeFlightInstances(float fade);
    void BuildEntering(float progress);
    void BuildFlyOut(float progress);
    void PrepareEnteringStarts();
    // Фоновые ленты: всегда рисуются отдельным проходом до частиц.
    // recede = 0..1: плавный уход лент вглубь (яркость и размер ещё вдвое),
    // пока частицы собираются в текст и текст показан.
    void BuildRibbonMesh(float fade, float recede);
    // Новая случайная форма и цвет лент (не совпадает с предыдущим цветом).
    void RebuildRibbons();
    void AdvanceFreeFlight(float deltaSeconds);

    // Переходы FSM.
    bool BeginTextCycle(); // рендер времени/даты DirectWrite и выбор новых целей
    void BuildForming(float progress);
    void BuildShowing(float elapsed);

    std::vector<Mote> motes_;
    std::vector<Ribbon> ribbons_;
    std::vector<ParticleInstance> freeInstances_; // слоты свободного полёта
    std::vector<RibbonVertex> ribbonVertices_; // сетка фоновых лент
    std::vector<std::uint32_t> ribbonIndices_;
    std::vector<ParticleInstance> instances_;     // итог для GPU
    std::vector<TextSlot> textSlots_;

    TextRasterizer textRasterizer_;
    std::mt19937 rng_;
    std::wstring customText_;
    std::wstring externalStatus_;
    std::wstring lastError_;
    bool forceQuickNextCycle_ = false;
    bool ribbonsEnabled_ = true;
    int ribbonThemeIndex_ = -1;
    int ribbonThemeBag_[10] = {};
    int ribbonThemeBagPos_ = 10;

    Phase phase_ = Phase::Entering;
    float stateTime_ = 0.0f;
    float idleDuration_ = 12.0f;
    float time_ = 0.0f;
    float aspect_ = 16.0f / 9.0f;
};
