// ============================================================================
// DX12Renderer — реализация (Этапы 2–3).
//
// Структура кадра:
//   1. частицы (инстансные мягкие квады) -> off-screen HDR-сцена;
//   2. bright-pass с мягким порогом -> bloom-цель половинного разрешения;
//   3. горизонтальное и вертикальное гауссово размытие (ping-pong);
//   4. composite: сцена + bloom + тёмно-синий градиент -> back buffer;
//   5. Present.
//
// На каждое окно (монитор) — свой swap chain и свои off-screen цели.
// Один device/queue/fence/root signature/набор PSO на процесс.
// ============================================================================

#include "dx12_renderer.h"

#include <d3dcompiler.h>
#include <DirectXMath.h>
#include <algorithm>
#include <cfloat>
#include <cstddef>
#include <cstring>
#include <string>

#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3dcompiler.lib")

using Microsoft::WRL::ComPtr;
using namespace DirectX;

namespace {

constexpr DXGI_FORMAT kSceneFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;

// Должен в точности совпадать с cbuffer PerFrame в shaders/particles.hlsl.
struct alignas(16) FrameConstants {
    XMFLOAT4X4 view;
    XMFLOAT4X4 projection;
    XMFLOAT4 time;
    XMFLOAT4 viewport;
    XMFLOAT4 bloom;
    XMFLOAT4 post;
    XMFLOAT4 glow;
};
static_assert(sizeof(FrameConstants) == 208, "FrameConstants layout must match HLSL cbuffer");
static_assert(sizeof(FrameConstants) <= 256, "cbuffer stride too small");

std::wstring Utf8ToWide(const std::string& text) {
    if (text.empty()) {
        return {};
    }
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (size <= 0) {
        return {};
    }
    std::wstring result(static_cast<size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size);
    return result;
}

// Исходник HLSL вшит в PE-ресурс RCDATA 101 (src/screensaver.rc), поэтому
// установленный отдельно .scr не зависит от папки shaders рядом с ним.
bool LoadEmbeddedShaderSource(std::string& source) {
    HRSRC resource = FindResourceW(nullptr, MAKEINTRESOURCEW(101), RT_RCDATA);
    if (!resource) {
        return false;
    }
    const DWORD byteCount = SizeofResource(nullptr, resource);
    if (byteCount == 0) {
        return false;
    }
    HGLOBAL loaded = LoadResource(nullptr, resource);
    if (!loaded) {
        return false;
    }
    const void* data = LockResource(loaded);
    if (!data) {
        return false;
    }
    source.assign(static_cast<const char*>(data), static_cast<size_t>(byteCount));
    return true;
}

bool CompileShaderSource(const std::string& source, const char* entryPoint, const char* profile,
                         ID3DBlob** outBlob, std::wstring& errorText) {
    UINT flags = D3DCOMPILE_ENABLE_STRICTNESS;
#if defined(_DEBUG)
    flags |= D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION;
#endif
    ComPtr<ID3DBlob> errors;
    const HRESULT hr = D3DCompile(source.data(), source.size(), "shaders/particles.hlsl",
                                  nullptr, nullptr, entryPoint, profile, flags, 0, outBlob, &errors);
    if (FAILED(hr)) {
        errorText = L"Ошибка компиляции встроенного шейдера '" + Utf8ToWide(entryPoint) + L"'.";
        if (errors) {
            errorText += L"\n";
            errorText += Utf8ToWide(std::string(static_cast<const char*>(errors->GetBufferPointer()),
                                                 errors->GetBufferSize()));
        } else {
            errorText += L"\nHRESULT " + std::to_wstring(static_cast<long>(hr));
        }
        return false;
    }
    return true;
}

D3D12_RESOURCE_DESC MakeBufferDesc(UINT64 byteSize) {
    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Alignment = 0;
    desc.Width = byteSize;
    desc.Height = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = DXGI_FORMAT_UNKNOWN;
    desc.SampleDesc.Count = 1;
    desc.SampleDesc.Quality = 0;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    desc.Flags = D3D12_RESOURCE_FLAG_NONE;
    return desc;
}

void AddTransition(ID3D12GraphicsCommandList* commandList, ID3D12Resource* resource,
                   D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
    barrier.Transition.pResource = resource;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = before;
    barrier.Transition.StateAfter = after;
    commandList->ResourceBarrier(1, &barrier);
}

} // namespace

DX12Renderer::~DX12Renderer() {
    Shutdown();
}

bool DX12Renderer::Fail(HRESULT hr, const wchar_t* operation) {
    lastError_ = std::wstring(operation) + L" завершилась с ошибкой (HRESULT " +
                 std::to_wstring(static_cast<long>(hr)) + L").";
    OutputDebugStringW((L"[DX12Renderer] " + lastError_ + L"\n").c_str());
    return false;
}

void DX12Renderer::Shutdown() {
    // Сначала GPU должен закончить все команды, затем освобождаем ресурсы.
    if (queue_ && fence_ && fenceEvent_) {
        WaitForGpu();
    }

    commandList_.Reset();
    for (FrameContext& frame : frames_) {
        frame.allocator.Reset();
        frame.fenceValue = 0;
    }

    if (mappedFrameConstants_ && frameConstantsUpload_) {
        frameConstantsUpload_->Unmap(0, nullptr);
        mappedFrameConstants_ = nullptr;
    }
    frameConstantsUpload_.Reset();

    for (UINT i = 0; i < kFrameCount; ++i) {
        if (mappedParticleInstances_[i] && particleInstanceUpload_[i]) {
            particleInstanceUpload_[i]->Unmap(0, nullptr);
            mappedParticleInstances_[i] = nullptr;
        }
        particleInstanceUpload_[i].Reset();

        if (mappedRibbonVertices_[i] && ribbonVertexUpload_[i]) {
            ribbonVertexUpload_[i]->Unmap(0, nullptr);
            mappedRibbonVertices_[i] = nullptr;
        }
        ribbonVertexUpload_[i].Reset();

        if (mappedRibbonIndices_[i] && ribbonIndexUpload_[i]) {
            ribbonIndexUpload_[i]->Unmap(0, nullptr);
            mappedRibbonIndices_[i] = nullptr;
        }
        ribbonIndexUpload_[i].Reset();
    }

    particlePipeline_.Reset();
    ribbonPipeline_.Reset();
    brightPassPipeline_.Reset();
    blurHorizontalPipeline_.Reset();
    blurVerticalPipeline_.Reset();
    compositePipeline_.Reset();
    rootSignature_.Reset();

    targets_.clear(); // backBuffers + off-screen текстуры + swapChain каждой цели

    if (fenceEvent_) {
        CloseHandle(fenceEvent_);
        fenceEvent_ = nullptr;
    }
    fence_.Reset();
    cbvSrvUavHeap_.Reset();
    rtvHeap_.Reset();
    queue_.Reset();
    device_.Reset();
    factory_.Reset();

    rtvDescriptorSize_ = 0;
    cbvSrvUavDescriptorSize_ = 0;
    nextFenceValue_ = 1;
    frameIndex_ = 0;
    lastError_.clear();
}

bool DX12Renderer::Initialize() {
    Shutdown(); // на случай повторной инициализации

#if defined(_DEBUG)
    {
        ComPtr<ID3D12Debug> debugController;
        if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debugController)))) {
            debugController->EnableDebugLayer();
        }
    }
#endif

    HRESULT hr = CreateDXGIFactory2(0, IID_PPV_ARGS(&factory_));
    if (FAILED(hr)) {
        return Fail(hr, L"CreateDXGIFactory2");
    }

    hr = D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device_));
    if (FAILED(hr)) {
        return Fail(hr, L"D3D12CreateDevice");
    }

    // --- Очередь команд -----------------------------------------------------
    D3D12_COMMAND_QUEUE_DESC queueDesc = {};
    queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    queueDesc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
    queueDesc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
    queueDesc.NodeMask = 0;
    hr = device_->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&queue_));
    if (FAILED(hr)) {
        return Fail(hr, L"CreateCommandQueue");
    }

    // --- Descriptor heaps ---------------------------------------------------
    // RTV heap: по kRtvPerTarget дескрипторов на каждый swap chain.
    D3D12_DESCRIPTOR_HEAP_DESC rtvDesc = {};
    rtvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvDesc.NumDescriptors = kRtvDescriptorCount;
    rtvDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    rtvDesc.NodeMask = 0;
    hr = device_->CreateDescriptorHeap(&rtvDesc, IID_PPV_ARGS(&rtvHeap_));
    if (FAILED(hr)) {
        return Fail(hr, L"CreateDescriptorHeap(RTV)");
    }
    rtvDescriptorSize_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

    // CBV/SRV/UAV heap: SRV сцены/bloom-целей + задел под UAV (Этапы 3+).
    D3D12_DESCRIPTOR_HEAP_DESC cbvDesc = {};
    cbvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    cbvDesc.NumDescriptors = kCbvSrvUavDescriptorCount;
    cbvDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    cbvDesc.NodeMask = 0;
    hr = device_->CreateDescriptorHeap(&cbvDesc, IID_PPV_ARGS(&cbvSrvUavHeap_));
    if (FAILED(hr)) {
        return Fail(hr, L"CreateDescriptorHeap(CBV/SRV/UAV)");
    }
    cbvSrvUavDescriptorSize_ =
        device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

    // --- Аллокаторы и командный лист (по одному аллокатору на кадр) --------
    for (UINT i = 0; i < kFrameCount; ++i) {
        frames_[i].fenceValue = 0;
        hr = device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                             IID_PPV_ARGS(&frames_[i].allocator));
        if (FAILED(hr)) {
            return Fail(hr, L"CreateCommandAllocator");
        }
    }

    hr = device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                    frames_[0].allocator.Get(), nullptr,
                                    IID_PPV_ARGS(&commandList_));
    if (FAILED(hr)) {
        return Fail(hr, L"CreateCommandList");
    }
    hr = commandList_->Close(); // лист создаётся открытым — закрываем до первого Reset
    if (FAILED(hr)) {
        return Fail(hr, L"ID3D12GraphicsCommandList::Close");
    }

    // --- Fence для синхронизации CPU/GPU ------------------------------------
    hr = device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_));
    if (FAILED(hr)) {
        return Fail(hr, L"CreateFence");
    }
    fenceEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!fenceEvent_) {
        lastError_ = L"Не удалось создать событие для fence.";
        return false;
    }

    // --- Шейдеры, корневая подпись, конвейеры, upload-ресурсы ---------------
    if (!CreateRootSignature() || !CreatePipelineStates() || !CreateUploadBuffers()) {
        return false;
    }

    targets_.reserve(kMaxSwapChains);
    nextFenceValue_ = 1;
    frameIndex_ = 0;
    return true;
}

bool DX12Renderer::CreateRootSignature() {
    D3D12_DESCRIPTOR_RANGE srvRange = {};
    srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    srvRange.NumDescriptors = 2; // t0 + t1: composite читает сцену и итоговый bloom
    srvRange.BaseShaderRegister = 0;
    srvRange.RegisterSpace = 0;
    srvRange.OffsetInDescriptorsFromTableStart = 0;

    D3D12_ROOT_PARAMETER params[2] = {};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[0].Descriptor.ShaderRegister = 0; // b0: PerFrame
    params[0].Descriptor.RegisterSpace = 0;
    params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL; // используется и VS, и PS

    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[1].DescriptorTable.NumDescriptorRanges = 1;
    params[1].DescriptorTable.pDescriptorRanges = &srvRange;
    params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_STATIC_SAMPLER_DESC sampler = {};
    sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.MipLODBias = 0.0f;
    sampler.MaxAnisotropy = 1;
    sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
    sampler.BorderColor = D3D12_STATIC_BORDER_COLOR_OPAQUE_BLACK;
    sampler.MinLOD = 0.0f;
    sampler.MaxLOD = FLT_MAX;
    sampler.ShaderRegister = 0; // s0: gLinearClamp
    sampler.RegisterSpace = 0;
    sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_ROOT_SIGNATURE_DESC rootDesc = {};
    rootDesc.NumParameters = 2;
    rootDesc.pParameters = params;
    rootDesc.NumStaticSamplers = 1;
    rootDesc.pStaticSamplers = &sampler;
    rootDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

    ComPtr<ID3DBlob> signature;
    ComPtr<ID3DBlob> errors;
    HRESULT hr = D3D12SerializeRootSignature(&rootDesc, D3D_ROOT_SIGNATURE_VERSION_1,
                                             &signature, &errors);
    if (FAILED(hr)) {
        lastError_ = L"D3D12SerializeRootSignature завершилась с ошибкой.";
        if (errors) {
            lastError_ += L"\n";
            lastError_ += Utf8ToWide(std::string(static_cast<const char*>(errors->GetBufferPointer()),
                                                 errors->GetBufferSize()));
        }
        return false;
    }

    hr = device_->CreateRootSignature(0, signature->GetBufferPointer(), signature->GetBufferSize(),
                                      IID_PPV_ARGS(&rootSignature_));
    if (FAILED(hr)) {
        return Fail(hr, L"CreateRootSignature");
    }
    return true;
}

bool DX12Renderer::CreatePipelineStates() {
    std::string shaderSource;
    if (!LoadEmbeddedShaderSource(shaderSource)) {
        lastError_ = L"Встроенный HLSL-ресурс (RCDATA 101) не найден в исполняемом файле.";
        return false;
    }

    ComPtr<ID3DBlob> particleVS;
    ComPtr<ID3DBlob> particlePS;
    ComPtr<ID3DBlob> ribbonVS;
    ComPtr<ID3DBlob> ribbonPS;
    ComPtr<ID3DBlob> fullscreenVS;
    ComPtr<ID3DBlob> brightPassPS;
    ComPtr<ID3DBlob> blurHorizontalPS;
    ComPtr<ID3DBlob> blurVerticalPS;
    ComPtr<ID3DBlob> compositePS;

    struct ShaderRequest {
        const char* entryPoint;
        const char* profile;
        ID3DBlob** target;
    };
    const ShaderRequest requests[] = {
        {"VSMain", "vs_5_0", &particleVS},
        {"PSMain", "ps_5_0", &particlePS},
        {"RibbonVSMain", "vs_5_0", &ribbonVS},
        {"RibbonPSMain", "ps_5_0", &ribbonPS},
        {"FullscreenVS", "vs_5_0", &fullscreenVS},
        {"BrightPassPS", "ps_5_0", &brightPassPS},
        {"BlurHorizontalPS", "ps_5_0", &blurHorizontalPS},
        {"BlurVerticalPS", "ps_5_0", &blurVerticalPS},
        {"CompositePS", "ps_5_0", &compositePS},
    };
    for (const ShaderRequest& request : requests) {
        if (!CompileShaderSource(shaderSource, request.entryPoint, request.profile,
                                 request.target, lastError_)) {
            OutputDebugStringW((L"[DX12Renderer] " + lastError_ + L"\n").c_str());
            return false;
        }
    }

    D3D12_RASTERIZER_DESC rasterizer = {};
    rasterizer.FillMode = D3D12_FILL_MODE_SOLID;
    rasterizer.CullMode = D3D12_CULL_MODE_NONE;
    rasterizer.FrontCounterClockwise = FALSE;
    rasterizer.DepthBias = 0;
    rasterizer.DepthBiasClamp = 0.0f;
    rasterizer.SlopeScaledDepthBias = 0.0f;
    rasterizer.DepthClipEnable = TRUE;
    rasterizer.MultisampleEnable = FALSE;
    rasterizer.AntialiasedLineEnable = FALSE;
    rasterizer.ForcedSampleCount = 0;
    rasterizer.ConservativeRaster = D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;

    D3D12_DEPTH_STENCIL_DESC depthDisabled = {};
    depthDisabled.DepthEnable = FALSE;
    depthDisabled.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    depthDisabled.DepthFunc = D3D12_COMPARISON_FUNC_ALWAYS;
    depthDisabled.StencilEnable = FALSE;

    D3D12_BLEND_DESC additiveBlend = {};
    additiveBlend.AlphaToCoverageEnable = FALSE;
    additiveBlend.IndependentBlendEnable = FALSE;
    D3D12_RENDER_TARGET_BLEND_DESC& additive = additiveBlend.RenderTarget[0];
    additive.BlendEnable = TRUE;
    additive.LogicOpEnable = FALSE;
    additive.SrcBlend = D3D12_BLEND_ONE;      // шейдер уже умножил цвет на alpha
    additive.DestBlend = D3D12_BLEND_ONE;
    additive.BlendOp = D3D12_BLEND_OP_ADD;
    additive.SrcBlendAlpha = D3D12_BLEND_ONE;
    additive.DestBlendAlpha = D3D12_BLEND_ONE;
    additive.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    additive.LogicOp = D3D12_LOGIC_OP_NOOP;
    additive.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

    // Ленты рисуются ДО частиц обычным alpha-blend (premultiplied):
    // полупрозрачный тёмный фон, поверх которого аддитивно светятся частицы.
    D3D12_BLEND_DESC ribbonBlend = additiveBlend;
    D3D12_RENDER_TARGET_BLEND_DESC& ribbonTarget = ribbonBlend.RenderTarget[0];
    ribbonTarget.SrcBlend = D3D12_BLEND_ONE;
    ribbonTarget.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
    ribbonTarget.BlendOp = D3D12_BLEND_OP_ADD;
    ribbonTarget.SrcBlendAlpha = D3D12_BLEND_ONE;
    ribbonTarget.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
    ribbonTarget.BlendOpAlpha = D3D12_BLEND_OP_ADD;

    D3D12_BLEND_DESC opaqueBlend = {};
    opaqueBlend.AlphaToCoverageEnable = FALSE;
    opaqueBlend.IndependentBlendEnable = FALSE;
    opaqueBlend.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

    // --- PSO частиц: инстансные квады, аддитивное смешивание в HDR-сцену ----
    D3D12_INPUT_ELEMENT_DESC particleInputLayout[] = {
        {"INSTANCE_CENTER", 0, DXGI_FORMAT_R32G32_FLOAT, 1,
         static_cast<UINT>(offsetof(ParticleInstance, center)),
         D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"INSTANCE_SIZE", 0, DXGI_FORMAT_R32G32_FLOAT, 1,
         static_cast<UINT>(offsetof(ParticleInstance, halfWidth)),
         D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"INSTANCE_COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1,
         static_cast<UINT>(offsetof(ParticleInstance, color)),
         D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"INSTANCE_DIRECTION", 0, DXGI_FORMAT_R32G32_FLOAT, 1,
         static_cast<UINT>(offsetof(ParticleInstance, direction)),
         D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
    };

    D3D12_GRAPHICS_PIPELINE_STATE_DESC particleDesc = {};
    particleDesc.pRootSignature = rootSignature_.Get();
    particleDesc.VS = {static_cast<const BYTE*>(particleVS->GetBufferPointer()), particleVS->GetBufferSize()};
    particleDesc.PS = {static_cast<const BYTE*>(particlePS->GetBufferPointer()), particlePS->GetBufferSize()};
    particleDesc.BlendState = additiveBlend;
    particleDesc.SampleMask = UINT_MAX;
    particleDesc.RasterizerState = rasterizer;
    particleDesc.DepthStencilState = depthDisabled;
    particleDesc.InputLayout = {particleInputLayout, _countof(particleInputLayout)};
    particleDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    particleDesc.NumRenderTargets = 1;
    particleDesc.RTVFormats[0] = kSceneFormat;
    particleDesc.SampleDesc.Count = 1;
    particleDesc.SampleDesc.Quality = 0;
    particleDesc.NodeMask = 0;
    particleDesc.Flags = D3D12_PIPELINE_STATE_FLAG_NONE;

    HRESULT hr = device_->CreateGraphicsPipelineState(&particleDesc, IID_PPV_ARGS(&particlePipeline_));
    if (FAILED(hr)) {
        return Fail(hr, L"CreateGraphicsPipelineState(particles)");
    }
    D3D12_INPUT_ELEMENT_DESC ribbonInputLayout[] = {
        {"RIBBON_CENTER", 0, DXGI_FORMAT_R32G32_FLOAT, 0,
         static_cast<UINT>(offsetof(RibbonVertex, center)),
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"RIBBON_NORMAL", 0, DXGI_FORMAT_R32G32_FLOAT, 0,
         static_cast<UINT>(offsetof(RibbonVertex, normal)),
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"RIBBON_UV", 0, DXGI_FORMAT_R32G32_FLOAT, 0,
         static_cast<UINT>(offsetof(RibbonVertex, uv)),
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"RIBBON_WIDTH", 0, DXGI_FORMAT_R32_FLOAT, 0,
         static_cast<UINT>(offsetof(RibbonVertex, halfWidth)),
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"RIBBON_COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0,
         static_cast<UINT>(offsetof(RibbonVertex, color)),
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
    };
    D3D12_GRAPHICS_PIPELINE_STATE_DESC ribbonDesc = particleDesc;
    ribbonDesc.VS = {static_cast<const BYTE*>(ribbonVS->GetBufferPointer()), ribbonVS->GetBufferSize()};
    ribbonDesc.PS = {static_cast<const BYTE*>(ribbonPS->GetBufferPointer()), ribbonPS->GetBufferSize()};
    ribbonDesc.BlendState = ribbonBlend;
    ribbonDesc.InputLayout = {ribbonInputLayout, _countof(ribbonInputLayout)};
    hr = device_->CreateGraphicsPipelineState(&ribbonDesc, IID_PPV_ARGS(&ribbonPipeline_));
    if (FAILED(hr)) {
        return Fail(hr, L"CreateGraphicsPipelineState(ribbons)");
    }

    // --- Полноэкранные пост-конвейеры ---------------------------------------
    auto createPostPipeline = [this, &fullscreenVS, &rasterizer, &depthDisabled, &opaqueBlend](
                                  ID3DBlob* pixelShader, DXGI_FORMAT renderTargetFormat,
                                  ComPtr<ID3D12PipelineState>& pipeline) -> HRESULT {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC desc = {};
        desc.pRootSignature = rootSignature_.Get();
        desc.VS = {static_cast<const BYTE*>(fullscreenVS->GetBufferPointer()), fullscreenVS->GetBufferSize()};
        desc.PS = {static_cast<const BYTE*>(pixelShader->GetBufferPointer()), pixelShader->GetBufferSize()};
        desc.BlendState = opaqueBlend;
        desc.SampleMask = UINT_MAX;
        desc.RasterizerState = rasterizer;
        desc.DepthStencilState = depthDisabled;
        desc.InputLayout = {nullptr, 0};
        desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        desc.NumRenderTargets = 1;
        desc.RTVFormats[0] = renderTargetFormat;
        desc.SampleDesc.Count = 1;
        desc.SampleDesc.Quality = 0;
        desc.NodeMask = 0;
        desc.Flags = D3D12_PIPELINE_STATE_FLAG_NONE;
        return device_->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&pipeline));
    };

    hr = createPostPipeline(brightPassPS.Get(), kSceneFormat, brightPassPipeline_);
    if (FAILED(hr)) {
        return Fail(hr, L"CreateGraphicsPipelineState(bright-pass)");
    }
    hr = createPostPipeline(blurHorizontalPS.Get(), kSceneFormat, blurHorizontalPipeline_);
    if (FAILED(hr)) {
        return Fail(hr, L"CreateGraphicsPipelineState(blur-horizontal)");
    }
    hr = createPostPipeline(blurVerticalPS.Get(), kSceneFormat, blurVerticalPipeline_);
    if (FAILED(hr)) {
        return Fail(hr, L"CreateGraphicsPipelineState(blur-vertical)");
    }
    hr = createPostPipeline(compositePS.Get(), DXGI_FORMAT_R8G8B8A8_UNORM, compositePipeline_);
    if (FAILED(hr)) {
        return Fail(hr, L"CreateGraphicsPipelineState(composite)");
    }
    return true;
}

bool DX12Renderer::CreateUploadBuffers() {
    D3D12_HEAP_PROPERTIES uploadHeap = {};
    uploadHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
    uploadHeap.CreationNodeMask = 1;
    uploadHeap.VisibleNodeMask = 1;
    const D3D12_RANGE readRange = {0, 0}; // CPU никогда не читает этот ресурс

    // Константы: kFrameCount кадров * kMaxSwapChains целей * 256 байт.
    const UINT64 constantBytes = static_cast<UINT64>(kFrameCount) * kMaxSwapChains * kConstantBufferStride;
    D3D12_RESOURCE_DESC desc = MakeBufferDesc(constantBytes);
    HRESULT hr = device_->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &desc,
                                                  D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                  IID_PPV_ARGS(&frameConstantsUpload_));
    if (FAILED(hr)) {
        return Fail(hr, L"CreateCommittedResource(PerFrame constants)");
    }
    hr = frameConstantsUpload_->Map(0, &readRange, reinterpret_cast<void**>(&mappedFrameConstants_));
    if (FAILED(hr)) {
        mappedFrameConstants_ = nullptr;
        return Fail(hr, L"Map(PerFrame constants)");
    }

    // Инстансы частиц: свой persistently mapped upload-ресурс на кадр in-flight.
    const UINT64 instanceBytes = static_cast<UINT64>(kMaxParticleInstances) * sizeof(ParticleInstance);
    for (UINT i = 0; i < kFrameCount; ++i) {
        desc = MakeBufferDesc(instanceBytes);
        hr = device_->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &desc,
                                              D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                              IID_PPV_ARGS(&particleInstanceUpload_[i]));
        if (FAILED(hr)) {
            return Fail(hr, L"CreateCommittedResource(ParticleInstance upload)");
        }
        hr = particleInstanceUpload_[i]->Map(0, &readRange,
                                              reinterpret_cast<void**>(&mappedParticleInstances_[i]));
        if (FAILED(hr)) {
            mappedParticleInstances_[i] = nullptr;
            return Fail(hr, L"Map(ParticleInstance upload)");
        }
    }

    // Сетка лент: вершины и индексы обновляются в upload каждого in-flight
    // кадра, поэтому запись не пересекается с чтением предыдущего кадра.
    const UINT64 ribbonVertexBytes =
        static_cast<UINT64>(ParticleSystem::kMaxRibbonVertices) * sizeof(RibbonVertex);
    for (UINT i = 0; i < kFrameCount; ++i) {
        desc = MakeBufferDesc(ribbonVertexBytes);
        hr = device_->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &desc,
                                              D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                              IID_PPV_ARGS(&ribbonVertexUpload_[i]));
        if (FAILED(hr)) {
            return Fail(hr, L"CreateCommittedResource(RibbonVertex upload)");
        }
        hr = ribbonVertexUpload_[i]->Map(0, &readRange,
                                         reinterpret_cast<void**>(&mappedRibbonVertices_[i]));
        if (FAILED(hr)) {
            mappedRibbonVertices_[i] = nullptr;
            return Fail(hr, L"Map(RibbonVertex upload)");
        }
    }
    const UINT64 ribbonIndexBytes =
        static_cast<UINT64>(ParticleSystem::kMaxRibbonIndices) * sizeof(std::uint32_t);
    for (UINT i = 0; i < kFrameCount; ++i) {
        desc = MakeBufferDesc(ribbonIndexBytes);
        hr = device_->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &desc,
                                              D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                              IID_PPV_ARGS(&ribbonIndexUpload_[i]));
        if (FAILED(hr)) {
            return Fail(hr, L"CreateCommittedResource(RibbonIndex upload)");
        }
        hr = ribbonIndexUpload_[i]->Map(0, &readRange,
                                        reinterpret_cast<void**>(&mappedRibbonIndices_[i]));
        if (FAILED(hr)) {
            mappedRibbonIndices_[i] = nullptr;
            return Fail(hr, L"Map(RibbonIndex upload)");
        }
    }
    return true;
}

bool DX12Renderer::WaitForFence(UINT64 value) {
    if (!fence_ || !fenceEvent_) {
        return true;
    }
    if (fence_->GetCompletedValue() < value) {
        HRESULT hr = fence_->SetEventOnCompletion(value, fenceEvent_);
        if (FAILED(hr)) {
            return Fail(hr, L"ID3D12Fence::SetEventOnCompletion");
        }
        if (WaitForSingleObject(fenceEvent_, INFINITE) != WAIT_OBJECT_0) {
            lastError_ = L"Ожидание fence было прервано.";
            return false;
        }
    }
    return true;
}

bool DX12Renderer::WaitForGpu() {
    if (!queue_ || !fence_ || !fenceEvent_) {
        return true;
    }
    const UINT64 value = nextFenceValue_++;
    HRESULT hr = queue_->Signal(fence_.Get(), value);
    if (FAILED(hr)) {
        return Fail(hr, L"ID3D12CommandQueue::Signal");
    }
    return WaitForFence(value);
}

D3D12_CPU_DESCRIPTOR_HANDLE DX12Renderer::RtvHandle(UINT slot) const {
    D3D12_CPU_DESCRIPTOR_HANDLE handle = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
    handle.ptr += static_cast<SIZE_T>(slot) * rtvDescriptorSize_;
    return handle;
}

D3D12_CPU_DESCRIPTOR_HANDLE DX12Renderer::SrvCpuHandle(UINT slot) const {
    D3D12_CPU_DESCRIPTOR_HANDLE handle = cbvSrvUavHeap_->GetCPUDescriptorHandleForHeapStart();
    handle.ptr += static_cast<SIZE_T>(slot) * cbvSrvUavDescriptorSize_;
    return handle;
}

D3D12_GPU_DESCRIPTOR_HANDLE DX12Renderer::SrvGpuHandle(UINT slot) const {
    D3D12_GPU_DESCRIPTOR_HANDLE handle = cbvSrvUavHeap_->GetGPUDescriptorHandleForHeapStart();
    handle.ptr += static_cast<UINT64>(slot) * cbvSrvUavDescriptorSize_;
    return handle;
}

void DX12Renderer::CreateSrv(UINT slot, ID3D12Resource* resource) {
    D3D12_SHADER_RESOURCE_VIEW_DESC srv = {};
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Format = resource->GetDesc().Format;
    srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Texture2D.MostDetailedMip = 0;
    srv.Texture2D.MipLevels = 1;
    srv.Texture2D.PlaneSlice = 0;
    srv.Texture2D.ResourceMinLODClamp = 0.0f;
    device_->CreateShaderResourceView(resource, &srv, SrvCpuHandle(slot));
}

bool DX12Renderer::CreateBackBufferViews(SwapChainTarget& target) {
    for (UINT i = 0; i < kBackBufferCount; ++i) {
        HRESULT hr = target.swapChain->GetBuffer(i, IID_PPV_ARGS(&target.backBuffers[i]));
        if (FAILED(hr)) {
            return Fail(hr, L"IDXGISwapChain::GetBuffer");
        }
        device_->CreateRenderTargetView(target.backBuffers[i].Get(), nullptr,
                                        RtvHandle(target.rtvBase + i));
    }
    return true;
}

bool DX12Renderer::CreateOffscreenTargets(SwapChainTarget& target) {
    target.bloomWidth = std::max(1U, (target.width + 1) / 2);
    target.bloomHeight = std::max(1U, (target.height + 1) / 2);

    D3D12_HEAP_PROPERTIES defaultHeap = {};
    defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
    defaultHeap.CreationNodeMask = 1;
    defaultHeap.VisibleNodeMask = 1;

    auto createColorTarget = [this, &defaultHeap](UINT width, UINT height,
                                                   ComPtr<ID3D12Resource>& resource,
                                                   const wchar_t* name) -> bool {
        D3D12_RESOURCE_DESC desc = {};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Alignment = 0;
        desc.Width = width;
        desc.Height = height;
        desc.DepthOrArraySize = 1;
        desc.MipLevels = 1;
        desc.Format = kSceneFormat;
        desc.SampleDesc.Count = 1;
        desc.SampleDesc.Quality = 0;
        desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        const HRESULT hr = device_->CreateCommittedResource(
            &defaultHeap, D3D12_HEAP_FLAG_NONE, &desc,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, nullptr, IID_PPV_ARGS(&resource));
        if (FAILED(hr)) {
            return Fail(hr, L"CreateCommittedResource(offscreen color target)");
        }
        if (name) {
            resource->SetName(name);
        }
        return true;
    };

    if (!createColorTarget(target.width, target.height, target.scene, L"Screensaver.SceneColor") ||
        !createColorTarget(target.bloomWidth, target.bloomHeight, target.bloomA, L"Screensaver.BloomA") ||
        !createColorTarget(target.bloomWidth, target.bloomHeight, target.bloomTemp, L"Screensaver.BloomTemp")) {
        return false;
    }

    const UINT rtvBase = target.rtvBase + kBackBufferCount;
    device_->CreateRenderTargetView(target.scene.Get(), nullptr, RtvHandle(rtvBase + SceneSlot));
    device_->CreateRenderTargetView(target.bloomA.Get(), nullptr, RtvHandle(rtvBase + BloomASlot));
    device_->CreateRenderTargetView(target.bloomTemp.Get(), nullptr, RtvHandle(rtvBase + BloomTempSlot));

    CreateSrv(target.srvBase + SceneSlot, target.scene.Get());
    CreateSrv(target.srvBase + BloomASlot, target.bloomA.Get());
    CreateSrv(target.srvBase + BloomTempSlot, target.bloomTemp.Get());
    return true;
}

bool DX12Renderer::AddSwapChain(HWND hwnd, UINT width, UINT height, UINT* outIndex) {
    if (!device_ || !queue_ || !factory_ || !rtvHeap_ || !cbvSrvUavHeap_ ||
        !rootSignature_ || !particlePipeline_ || !ribbonPipeline_) {
        lastError_ = L"Рендерер не инициализирован.";
        return false;
    }
    if (!hwnd || !IsWindow(hwnd)) {
        lastError_ = L"CreateSwapChainForHwnd: некорректный HWND.";
        return false;
    }
    if (width == 0 || height == 0) {
        lastError_ = L"CreateSwapChainForHwnd: нулевой размер окна.";
        return false;
    }
    if (targets_.size() >= kMaxSwapChains) {
        lastError_ = L"Превышено максимальное число swap chain'ов.";
        return false;
    }

    DXGI_SWAP_CHAIN_DESC1 desc = {};
    desc.Width = width;
    desc.Height = height;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; // формат из плана
    desc.Stereo = FALSE;
    desc.SampleDesc.Count = 1;
    desc.SampleDesc.Quality = 0;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = kBackBufferCount;
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;
    desc.Flags = 0;

    ComPtr<IDXGISwapChain1> swapChain1;
    HRESULT hr = factory_->CreateSwapChainForHwnd(queue_.Get(), hwnd, &desc, nullptr, nullptr,
                                                  &swapChain1);
    if (FAILED(hr)) {
        return Fail(hr, L"IDXGIFactory2::CreateSwapChainForHwnd");
    }

    ComPtr<IDXGISwapChain3> swapChain3;
    hr = swapChain1.As(&swapChain3);
    if (FAILED(hr)) {
        return Fail(hr, L"IDXGISwapChain1::QueryInterface(IDXGISwapChain3)");
    }

    // Alt+Enter не должен переключать полноэкранный режим: окна уже WS_POPUP.
    factory_->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);

    SwapChainTarget target;
    target.hwnd = hwnd;
    target.swapChain = swapChain3;
    target.width = width;
    target.height = height;
    target.rtvBase = static_cast<UINT>(targets_.size()) * kRtvPerTarget;
    target.srvBase = static_cast<UINT>(targets_.size()) * kSrvPerTarget;

    if (!CreateBackBufferViews(target) || !CreateOffscreenTargets(target)) {
        return false;
    }

    targets_.push_back(std::move(target));
    if (outIndex) {
        *outIndex = static_cast<UINT>(targets_.size() - 1);
    }
    return true;
}

bool DX12Renderer::ResizeSwapChain(UINT index, UINT width, UINT height) {
    if (index >= targets_.size()) {
        lastError_ = L"ResizeSwapChain: недопустимый индекс цели.";
        return false;
    }
    if (width == 0 || height == 0) {
        return true; // свёрнутое/скрытое окно — не трогаем
    }

    SwapChainTarget& target = targets_[index];
    if (target.width == width && target.height == height) {
        return true;
    }

    if (!WaitForGpu()) {
        return false;
    }

    // Все ссылки на ресурсы должны быть отпущены до ResizeBuffers / пересоздания.
    for (UINT i = 0; i < kBackBufferCount; ++i) {
        target.backBuffers[i].Reset();
    }
    target.scene.Reset();
    target.bloomA.Reset();
    target.bloomTemp.Reset();

    HRESULT hr = target.swapChain->ResizeBuffers(kBackBufferCount, width, height,
                                                 DXGI_FORMAT_R8G8B8A8_UNORM, 0);
    if (FAILED(hr)) {
        return Fail(hr, L"IDXGISwapChain::ResizeBuffers");
    }

    target.width = width;
    target.height = height;
    if (!CreateBackBufferViews(target)) {
        return false;
    }
    return CreateOffscreenTargets(target);
}

bool DX12Renderer::RenderFrame(float elapsedSeconds, const ParticleInstance* instances,
                               UINT instanceCount, const RibbonVertex* ribbonVertices,
                               UINT ribbonVertexCount, const std::uint32_t* ribbonIndices,
                               UINT ribbonIndexCount, float glowFalloff) {
    if (!commandList_ || !queue_ || !fence_ || !rootSignature_ || !particlePipeline_ ||
        !ribbonPipeline_ ||
        targets_.empty()) {
        return true;
    }
    if (!instances) {
        instanceCount = 0;
    }
    if (!ribbonVertices || !ribbonIndices) {
        ribbonVertexCount = 0;
        ribbonIndexCount = 0;
    }
    if (instanceCount > kMaxParticleInstances) {
        lastError_ = L"ParticleSystem вернула больше экземпляров, чем вмещает upload-буфер.";
        return false;
    }
    if (ribbonVertexCount > ParticleSystem::kMaxRibbonVertices ||
        ribbonIndexCount > ParticleSystem::kMaxRibbonIndices ||
        (ribbonIndexCount > 0 && ribbonVertexCount == 0)) {
        lastError_ = L"ParticleSystem вернула сетку лент больше вместимости upload-буферов.";
        return false;
    }
    if (!mappedFrameConstants_ || !mappedParticleInstances_[frameIndex_] ||
        !mappedRibbonVertices_[frameIndex_] || !mappedRibbonIndices_[frameIndex_]) {
        lastError_ = L"Upload-буферы кадра не отображены в память CPU.";
        return false;
    }

    FrameContext& frame = frames_[frameIndex_];

    // Ждём, пока GPU закончит кадр, использовавший этот аллокатор и upload-буферы.
    if (frame.fenceValue != 0 && !WaitForFence(frame.fenceValue)) {
        return false;
    }

    HRESULT hr = frame.allocator->Reset();
    if (FAILED(hr)) {
        return Fail(hr, L"ID3D12CommandAllocator::Reset");
    }
    hr = commandList_->Reset(frame.allocator.Get(), nullptr);
    if (FAILED(hr)) {
        return Fail(hr, L"ID3D12GraphicsCommandList::Reset");
    }

    // --- Обновляем upload-память кадра (GPU уже не читает её) ---------------
    if (instanceCount > 0) {
        std::memcpy(mappedParticleInstances_[frameIndex_], instances,
                    static_cast<size_t>(instanceCount) * sizeof(ParticleInstance));
    }
    if (ribbonVertexCount > 0) {
        std::memcpy(mappedRibbonVertices_[frameIndex_], ribbonVertices,
                    static_cast<size_t>(ribbonVertexCount) * sizeof(RibbonVertex));
    }
    if (ribbonIndexCount > 0) {
        std::memcpy(mappedRibbonIndices_[frameIndex_], ribbonIndices,
                    static_cast<size_t>(ribbonIndexCount) * sizeof(std::uint32_t));
    }

    // Для каждого окна — свои матрицы проекции (аспект) и размеры целей.
    for (size_t i = 0; i < targets_.size(); ++i) {
        const SwapChainTarget& target = targets_[i];
        FrameConstants data = {};
        XMStoreFloat4x4(&data.view, XMMatrixIdentity());
        XMStoreFloat4x4(&data.projection,
                        XMMatrixOrthographicOffCenterLH(-1.0f, 1.0f, -1.0f, 1.0f, 0.0f, 1.0f));

        const float width = static_cast<float>(target.width);
        const float height = static_cast<float>(target.height);
        data.time = {elapsedSeconds, 0.0f, width / height, static_cast<float>(instanceCount)};
        data.viewport = {width, height, 1.0f / width, 1.0f / height};
        data.bloom = {1.25f, 0.14f, 0.10f, 2.0f}; // intensity, threshold, knee, blur radius
        data.post = {1.0f / width, 1.0f / height,
                     1.0f / static_cast<float>(target.bloomWidth),
                     1.0f / static_cast<float>(target.bloomHeight)};
        data.glow = {std::clamp(glowFalloff, 0.0f, 1.0f), 0.0f, 0.0f, 0.0f};

        const UINT slot = frameIndex_ * kMaxSwapChains + static_cast<UINT>(i);
        std::memcpy(mappedFrameConstants_ + static_cast<size_t>(slot) * kConstantBufferStride,
                    &data, sizeof(data));
    }

    ID3D12DescriptorHeap* heaps[] = {cbvSrvUavHeap_.Get()};
    commandList_->SetDescriptorHeaps(1, heaps);
    commandList_->SetGraphicsRootSignature(rootSignature_.Get());
    commandList_->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    auto setViewport = [this](UINT width, UINT height) {
        D3D12_VIEWPORT viewport = {};
        viewport.TopLeftX = 0.0f;
        viewport.TopLeftY = 0.0f;
        viewport.Width = static_cast<float>(width);
        viewport.Height = static_cast<float>(height);
        viewport.MinDepth = 0.0f;
        viewport.MaxDepth = 1.0f;
        D3D12_RECT scissor = {};
        scissor.left = 0;
        scissor.top = 0;
        scissor.right = static_cast<LONG>(width);
        scissor.bottom = static_cast<LONG>(height);
        commandList_->RSSetViewports(1, &viewport);
        commandList_->RSSetScissorRects(1, &scissor);
    };

    const FLOAT clearColor[4] = {0.0f, 0.0f, 0.0f, 0.0f};

    for (size_t i = 0; i < targets_.size(); ++i) {
        SwapChainTarget& target = targets_[i];
        const UINT64 cbAddress = frameConstantsUpload_->GetGPUVirtualAddress() +
            static_cast<UINT64>(frameIndex_ * kMaxSwapChains + static_cast<UINT>(i)) *
                kConstantBufferStride;
        commandList_->SetGraphicsRootConstantBufferView(0, cbAddress);

        // === 1. Сцена: очистка + фоновые ленты + частицы ===================
        AddTransition(commandList_.Get(), target.scene.Get(),
                      D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                      D3D12_RESOURCE_STATE_RENDER_TARGET);
        AddTransition(commandList_.Get(), target.bloomA.Get(),
                      D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                      D3D12_RESOURCE_STATE_RENDER_TARGET);
        AddTransition(commandList_.Get(), target.bloomTemp.Get(),
                      D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                      D3D12_RESOURCE_STATE_RENDER_TARGET);

        const D3D12_CPU_DESCRIPTOR_HANDLE sceneRtv =
            RtvHandle(target.rtvBase + kBackBufferCount + SceneSlot);
        commandList_->OMSetRenderTargets(1, &sceneRtv, FALSE, nullptr);
        commandList_->ClearRenderTargetView(sceneRtv, clearColor, 0, nullptr);
        setViewport(target.width, target.height);

        commandList_->SetGraphicsRootDescriptorTable(1, SrvGpuHandle(target.srvBase));
        if (ribbonIndexCount > 0) {
            D3D12_VERTEX_BUFFER_VIEW ribbonView = {};
            ribbonView.BufferLocation =
                ribbonVertexUpload_[frameIndex_]->GetGPUVirtualAddress();
            ribbonView.SizeInBytes = ribbonVertexCount * sizeof(RibbonVertex);
            ribbonView.StrideInBytes = sizeof(RibbonVertex);
            D3D12_INDEX_BUFFER_VIEW ribbonIndexView = {};
            ribbonIndexView.BufferLocation =
                ribbonIndexUpload_[frameIndex_]->GetGPUVirtualAddress();
            ribbonIndexView.SizeInBytes = ribbonIndexCount * sizeof(std::uint32_t);
            ribbonIndexView.Format = DXGI_FORMAT_R32_UINT;
            commandList_->IASetVertexBuffers(0, 1, &ribbonView);
            commandList_->IASetIndexBuffer(&ribbonIndexView);
            commandList_->SetPipelineState(ribbonPipeline_.Get());
            commandList_->DrawIndexedInstanced(ribbonIndexCount, 1, 0, 0, 0);
        }
        if (instanceCount > 0) {
            const D3D12_GPU_VIRTUAL_ADDRESS instanceBase =
                particleInstanceUpload_[frameIndex_]->GetGPUVirtualAddress();
            D3D12_VERTEX_BUFFER_VIEW particleView = {};
            particleView.BufferLocation = instanceBase;
            particleView.SizeInBytes = instanceCount * sizeof(ParticleInstance);
            particleView.StrideInBytes = sizeof(ParticleInstance);
            commandList_->IASetVertexBuffers(1, 1, &particleView);
            commandList_->SetPipelineState(particlePipeline_.Get());
            commandList_->DrawInstanced(6, instanceCount, 0, 0);
        }
        AddTransition(commandList_.Get(), target.scene.Get(),
                      D3D12_RESOURCE_STATE_RENDER_TARGET,
                      D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

        // === 2. Bright-pass: сцена -> bloomA (половинное разрешение) ========
        const D3D12_CPU_DESCRIPTOR_HANDLE bloomARtv =
            RtvHandle(target.rtvBase + kBackBufferCount + BloomASlot);
        commandList_->OMSetRenderTargets(1, &bloomARtv, FALSE, nullptr);
        setViewport(target.bloomWidth, target.bloomHeight);
        commandList_->SetPipelineState(brightPassPipeline_.Get());
        commandList_->SetGraphicsRootDescriptorTable(1, SrvGpuHandle(target.srvBase + SceneSlot));
        commandList_->DrawInstanced(3, 1, 0, 0);
        AddTransition(commandList_.Get(), target.bloomA.Get(),
                      D3D12_RESOURCE_STATE_RENDER_TARGET,
                      D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

        // === 3. Горизонтальное размытие: bloomA -> bloomTemp ================
        const D3D12_CPU_DESCRIPTOR_HANDLE bloomTempRtv =
            RtvHandle(target.rtvBase + kBackBufferCount + BloomTempSlot);
        commandList_->OMSetRenderTargets(1, &bloomTempRtv, FALSE, nullptr);
        commandList_->SetPipelineState(blurHorizontalPipeline_.Get());
        commandList_->SetGraphicsRootDescriptorTable(1, SrvGpuHandle(target.srvBase + BloomASlot));
        commandList_->DrawInstanced(3, 1, 0, 0);
        AddTransition(commandList_.Get(), target.bloomTemp.Get(),
                      D3D12_RESOURCE_STATE_RENDER_TARGET,
                      D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

        // === 4. Вертикальное размытие: bloomTemp -> bloomA ==================
        AddTransition(commandList_.Get(), target.bloomA.Get(),
                      D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                      D3D12_RESOURCE_STATE_RENDER_TARGET);
        commandList_->OMSetRenderTargets(1, &bloomARtv, FALSE, nullptr);
        commandList_->SetPipelineState(blurVerticalPipeline_.Get());
        commandList_->SetGraphicsRootDescriptorTable(1, SrvGpuHandle(target.srvBase + BloomTempSlot));
        commandList_->DrawInstanced(3, 1, 0, 0);
        AddTransition(commandList_.Get(), target.bloomA.Get(),
                      D3D12_RESOURCE_STATE_RENDER_TARGET,
                      D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

        // === 5. Composite: scene(t0) + bloomA(t1) -> back buffer ============
        const UINT backBufferIndex = target.swapChain->GetCurrentBackBufferIndex();
        if (backBufferIndex >= kBackBufferCount) {
            lastError_ = L"GetCurrentBackBufferIndex вернул недопустимый индекс.";
            return false;
        }
        ID3D12Resource* backBuffer = target.backBuffers[backBufferIndex].Get();
        AddTransition(commandList_.Get(), backBuffer,
                      D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
        const D3D12_CPU_DESCRIPTOR_HANDLE backBufferRtv = RtvHandle(target.rtvBase + backBufferIndex);
        commandList_->OMSetRenderTargets(1, &backBufferRtv, FALSE, nullptr);
        setViewport(target.width, target.height);
        commandList_->SetPipelineState(compositePipeline_.Get());
        // scene и bloomA лежат подряд: t0 = scene, t1 = bloomA.
        commandList_->SetGraphicsRootDescriptorTable(1, SrvGpuHandle(target.srvBase));
        commandList_->DrawInstanced(3, 1, 0, 0);
        AddTransition(commandList_.Get(), backBuffer,
                      D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
    }

    hr = commandList_->Close();
    if (FAILED(hr)) {
        return Fail(hr, L"ID3D12GraphicsCommandList::Close");
    }

    ID3D12CommandList* commandLists[] = {commandList_.Get()};
    queue_->ExecuteCommandLists(1, commandLists);

    for (SwapChainTarget& target : targets_) {
        hr = target.swapChain->Present(1, 0); // VSync
        if (FAILED(hr)) {
            return Fail(hr, L"IDXGISwapChain::Present");
        }
    }

    const UINT64 signalValue = nextFenceValue_++;
    hr = queue_->Signal(fence_.Get(), signalValue);
    if (FAILED(hr)) {
        return Fail(hr, L"ID3D12CommandQueue::Signal");
    }
    frame.fenceValue = signalValue;
    frameIndex_ = (frameIndex_ + 1) % kFrameCount;
    return true;
}

int DX12Renderer::FindSwapChain(HWND hwnd) const {
    for (size_t i = 0; i < targets_.size(); ++i) {
        if (targets_[i].hwnd == hwnd) {
            return static_cast<int>(i);
        }
    }
    return -1;
}
