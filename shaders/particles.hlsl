// ============================================================================
// particles.hlsl — шейдеры частиц и bloom-постобработки (Этап 3).
//
// Один файл содержит все entry points; DX12Renderer компилирует каждый
// конвейер отдельно с нужной точкой входа (vs_5_0 / ps_5_0).
//
// Соглашение о матрицах: DirectXMath-матрицы загружаются в cbuffer как есть
// (без транспонирования); HLSL-матрицы по умолчанию column-major, а умножение
// выполняется в стиле row-vector: mul(vector, matrix).
// ============================================================================

cbuffer PerFrame : register(b0)
{
    float4x4 gView;         // view: экранная камера (identity для 2D-сцены)
    float4x4 gProjection;   // projection: ортографическая [-1,1] x [-1,1] -> clip
    float4 gTime;           // x = elapsed seconds, y = dt, z = aspect, w = particle count
    float4 gViewport;       // xy = размер цели, zw = 1/width, 1/height
    float4 gBloom;          // x = intensity, y = threshold, z = knee, w = blur radius
    float4 gPost;           // xy = 1/scene size, zw = 1/bloom size
    float4 gGlow;           // x = particle halo brightness [0,1]; core stays visible
};

Texture2D gSource : register(t0);
Texture2D gBloomTexture : register(t1);
SamplerState gLinearClamp : register(s0);

// ============================================================================
// Частицы: инстансные квады (6 вершин на экземпляр, без vertex buffer).
// ============================================================================

static const float2 kQuadCorners[6] =
{
    float2(-1.0f, -1.0f),
    float2( 1.0f, -1.0f),
    float2( 1.0f,  1.0f),
    float2(-1.0f, -1.0f),
    float2( 1.0f,  1.0f),
    float2(-1.0f,  1.0f)
};

struct ParticleVSOut
{
    float4 position : SV_Position;
    float2 local : TEXCOORD0;    // локальные координаты квада в [-1, 1]
    float4 color : COLOR0;       // rgb — HDR-цвет, a — прозрачность экземпляра
};

ParticleVSOut VSMain(
    uint vertexId : SV_VertexID,
    float2 instanceCenter : INSTANCE_CENTER,
    float2 instanceSize : INSTANCE_SIZE,      // x = полуширина, y = полудина
    float4 instanceColor : INSTANCE_COLOR,
    float2 instanceDirection : INSTANCE_DIRECTION)
{
    const float2 local = kQuadCorners[vertexId % 6];
    const float aspect = max(gTime.z, 0.001f);

    // direction задан в экранных координатах, где x и y растянуты по-разному
    // (окно не квадратное). Переводим его в изотропные единицы (доли высоты),
    // поворачиваем вокруг касательной и возвращаем смещение обратно в экран.
    const float2 isotropicDirection = float2(instanceDirection.x * aspect, instanceDirection.y);
    const float directionLength = length(isotropicDirection);
    const float2 tangent = (directionLength > 1.0e-5f)
        ? isotropicDirection / directionLength
        : float2(1.0f, 0.0f);
    const float2 perpendicular = float2(-tangent.y, tangent.x);

    const float2 offsetIsotropic =
        perpendicular * (local.x * instanceSize.x) +
        tangent * (local.y * instanceSize.y);
    const float2 screenOffset = float2(offsetIsotropic.x / aspect, offsetIsotropic.y);
    const float2 screenPosition = instanceCenter + screenOffset;

    const float4 viewPosition = mul(float4(screenPosition, 0.0f, 1.0f), gView);
    const float4 clipPosition = mul(viewPosition, gProjection);

    ParticleVSOut output;
    output.position = clipPosition;
    output.local = local;
    output.color = instanceColor;
    return output;
}

// Мягкий радиальный профиль: яркое ядро + плавное затухание к границе квада.
// Аддитивное смешивание (ONE / ONE) требует премультиплицированного цвета.
float4 PSMain(ParticleVSOut input) : SV_Target
{
    const float radiusSquared = dot(input.local, input.local);
    clip(1.0f - radiusSquared);

    const float edge = saturate(1.0f - radiusSquared);
    const float falloff = edge * edge;
    const float core = exp(-radiusSquared * 8.0f);
    // 0.55 * falloff is the broad halo; 0.45 * falloff * core is the central
    // core. gGlow.x scales only the halo (1 = original look, 0 = core only).
    const float halo = falloff * 0.55f * gGlow.x;
    const float corePart = falloff * 0.45f * core;
    const float strength = saturate((halo + corePart) * input.color.a);

    return float4(input.color.rgb * strength, strength);
}

// ============================================================================
// Фоновые ленты: непрерывная полоса (2 вершины на сечение, индексы — quads).
// Постоянная полуширина, мягкие края и затухание к торцам. Вывод
// премультиплицирован для отдельного ribbon-прохода (ONE / INV_SRC_ALPHA).
// ============================================================================

struct RibbonVSOut
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;       // x = параметр вдоль [0,1], y = сторона [-1,1]
    float4 color : COLOR0;
};

RibbonVSOut RibbonVSMain(
    float2 center : RIBBON_CENTER,
    float2 normal : RIBBON_NORMAL,
    float2 uv : RIBBON_UV,
    float halfWidth : RIBBON_WIDTH,
    float4 color : RIBBON_COLOR)
{
    // normal задана в экранных единицах с учётом aspect, поэтому halfWidth
    // остаётся одинаковой по всей длине полосы.
    const float2 screenPosition = center + normal * (halfWidth * uv.y);
    const float4 viewPosition = mul(float4(screenPosition, 0.0f, 1.0f), gView);

    RibbonVSOut output;
    output.position = mul(viewPosition, gProjection);
    output.uv = uv;
    output.color = color;
    return output;
}

float4 RibbonPSMain(RibbonVSOut input) : SV_Target
{
    // Центральная часть полосы залита равномерно, к краям — мягкий спад.
    const float edge = saturate((1.0f - abs(input.uv.y)) / 0.16f);
    const float edgeAlpha = edge * edge * (3.0f - 2.0f * edge);
    // Плавное затухание к обоим торцам вдоль параметра кривой.
    const float endAlpha =
        smoothstep(0.0f, 0.08f, input.uv.x) *
        (1.0f - smoothstep(0.89f, 1.0f, input.uv.x));
    const float strength = saturate(input.color.a * edgeAlpha * endAlpha);
    return float4(input.color.rgb * strength, strength);
}

// ============================================================================
// Полноэкранный треугольник для постобработки.
// ============================================================================

float4 FullscreenVS(uint vertexId : SV_VertexID) : SV_Position
{
    const float2 uv = float2((vertexId << 1) & 2, vertexId & 2);
    return float4(uv * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f), 0.0f, 1.0f);
}

// ============================================================================
// Bloom, шаг 1: уменьшение в 2 раза (4 отсчёта) + мягкий порог яркости.
// Цель — bloom-текстура половинного размера.
// ============================================================================

float4 BrightPassPS(float4 position : SV_Position) : SV_Target
{
    const float2 uv = position.xy * gPost.zw;
    const float2 halfTexel = gPost.xy * 0.5f;

    float3 color = gSource.Sample(gLinearClamp, uv + float2(-halfTexel.x, -halfTexel.y)).rgb;
    color += gSource.Sample(gLinearClamp, uv + float2( halfTexel.x, -halfTexel.y)).rgb;
    color += gSource.Sample(gLinearClamp, uv + float2(-halfTexel.x,  halfTexel.y)).rgb;
    color += gSource.Sample(gLinearClamp, uv + float2( halfTexel.x,  halfTexel.y)).rgb;
    color *= 0.25f;

    // Soft-knee threshold: всё, что ярче порога, попадает в свечение.
    const float brightness = max(color.r, max(color.g, color.b));
    const float knee = max(gBloom.z, 0.0001f);
    float soft = clamp(brightness - gBloom.y + knee, 0.0f, 2.0f * knee);
    soft = (soft * soft) / (4.0f * knee);
    const float contribution = max(soft, brightness - gBloom.y) / max(brightness, 0.0001f);

    return float4(color * contribution, 1.0f);
}

// ============================================================================
// Bloom, шаг 2: разделимое гауссово размытие (9 отсчётов на пиксель).
// ============================================================================

static const float kGaussianWeights[5] =
{
    0.2270270270f, 0.1945945946f, 0.1216216216f, 0.0540540541f, 0.0162162162f
};

float3 GaussianBlur(float2 uv, float2 stepDirection)
{
    float3 result = gSource.Sample(gLinearClamp, uv).rgb * kGaussianWeights[0];
    [unroll]
    for (int i = 1; i < 5; ++i)
    {
        const float2 offset = stepDirection * (float)i;
        result += gSource.Sample(gLinearClamp, uv + offset).rgb * kGaussianWeights[i];
        result += gSource.Sample(gLinearClamp, uv - offset).rgb * kGaussianWeights[i];
    }
    return result;
}

float4 BlurHorizontalPS(float4 position : SV_Position) : SV_Target
{
    const float2 uv = position.xy * gPost.zw;
    const float2 direction = float2(gPost.z, 0.0f) * gBloom.w;
    return float4(GaussianBlur(uv, direction), 1.0f);
}

float4 BlurVerticalPS(float4 position : SV_Position) : SV_Target
{
    const float2 uv = position.xy * gPost.zw;
    const float2 direction = float2(0.0f, gPost.w) * gBloom.w;
    return float4(GaussianBlur(uv, direction), 1.0f);
}

// ============================================================================
// Bloom, шаг 3: композиция на чисто чёрном фоне. Тонмаппинг и ручная
// гамма-коррекция: back buffer имеет формат UNORM.
// ============================================================================

float4 CompositePS(float4 position : SV_Position) : SV_Target
{
    const float2 uv = position.xy * gViewport.zw;
    const float3 particles = gSource.Sample(gLinearClamp, uv).rgb;
    const float3 bloom = gBloomTexture.Sample(gLinearClamp, uv).rgb;
    float3 color = particles + bloom * gBloom.x;

    // Мягкое сжатие ярких значений (HDR -> LDR) и гамма-коррекция.
    color = float3(1.0f, 1.0f, 1.0f) - exp(-color * 1.15f);
    color = pow(max(color, 0.0f), 1.0f / 2.2f);
    return float4(saturate(color), 1.0f);
}
