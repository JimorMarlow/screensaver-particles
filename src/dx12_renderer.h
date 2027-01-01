#pragma once

// ============================================================================
// DX12Renderer — DirectX 12: устройство, очереди, окна и рендер (Этапы 2–3).
//
// Один экземпляр владеет устройством D3D12, очередью команд, fence,
// дескрипторными хипами и набором swap chain'ов — по одному на окно.
//
// Этап 3: HLSL-конвейеры частиц и bloom, константные буферы, off-screen
// текстуры (сцена + две bloom-цели половинного размера), инстансные
// вершинные буферы. Симуляция частиц выполняется на CPU (ParticleSystem),
// сюда приходит готовый массив ParticleInstance.
//
// Потокобезопасность не предусмотрена: все методы вызываются из потока,
// создавшего окна.
// ============================================================================

#ifndef NOMINMAX
#define NOMINMAX // иначе windows.h определяет макрос max(), ломающий std::numeric_limits::max()
#endif

#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <cstdint>
#include <string>
#include <vector>

#include "particle_system.h"

class DX12Renderer {
public:
    DX12Renderer() = default;
    ~DX12Renderer();

    DX12Renderer(const DX12Renderer&) = delete;
    DX12Renderer& operator=(const DX12Renderer&) = delete;

    // Устройство, очередь, fence, heaps, корневая подпись, PSO и upload-буферы.
    bool Initialize();

    // Дождаться GPU и освободить все ресурсы. Безопасно вызывать повторно.
    void Shutdown();

    // Создаёт swap chain и off-screen цели для уже существующего окна.
    // outIndex — необязательный индекс цели для ResizeSwapChain.
    bool AddSwapChain(HWND hwnd, UINT width, UINT height, UINT* outIndex);

    // Меняет размер swap chain и всех off-screen целей при WM_SIZE.
    bool ResizeSwapChain(UINT index, UINT width, UINT height);

    // Один кадр: очистка сцены, фоновые ленты (индексированные triangle strips,
    // premultiplied alpha-blend), частицы поверх (additive), bright-pass,
    // гауссов blur, composite в back buffer и Present.
    bool RenderFrame(float elapsedSeconds, const ParticleInstance* instances, UINT instanceCount,
                     const RibbonVertex* ribbonVertices, UINT ribbonVertexCount,
                     const std::uint32_t* ribbonIndices, UINT ribbonIndexCount,
                     float glowFalloff);

    // Индекс цели по HWND или -1, если окно не принадлежит рендереру.
    int FindSwapChain(HWND hwnd) const;

    UINT SwapChainCount() const { return static_cast<UINT>(targets_.size()); }

    const std::wstring& LastError() const { return lastError_; }

private:
    static constexpr UINT kBackBufferCount = 2; // flip model: >= 2 буферов
    static constexpr UINT kFrameCount = 2;      // allocate per-frame
    static constexpr UINT kMaxSwapChains = 16;

    // RTV на цель: 2 back buffer + scene + bloomA + bloomTemp.
    static constexpr UINT kOffscreenCount = 3;
    static constexpr UINT kRtvPerTarget = kBackBufferCount + kOffscreenCount;
    static constexpr UINT kRtvDescriptorCount = kMaxSwapChains * kRtvPerTarget;

    // SRV на цель: scene, bloomA, bloomTemp (scene и bloomA идут подряд).
    static constexpr UINT kSrvPerTarget = 3;
    static constexpr UINT kCbvSrvUavDescriptorCount = 1024;

    static constexpr UINT kMaxParticleInstances = 4096;
    static constexpr UINT kConstantBufferStride = 256; // D3D12: выравнивание 256 байт

    enum TargetSlot : UINT {
        SceneSlot = 0,
        BloomASlot = 1,
        BloomTempSlot = 2
    };

    struct FrameContext {
        Microsoft::WRL::ComPtr<ID3D12CommandAllocator> allocator;
        UINT64 fenceValue = 0;
    };

    struct SwapChainTarget {
        HWND hwnd = nullptr;
        Microsoft::WRL::ComPtr<IDXGISwapChain3> swapChain;
        Microsoft::WRL::ComPtr<ID3D12Resource> backBuffers[kBackBufferCount];
        Microsoft::WRL::ComPtr<ID3D12Resource> scene;     // HDR-сцена с частицами
        Microsoft::WRL::ComPtr<ID3D12Resource> bloomA;    // bright -> horizontal -> итоговый bloom
        Microsoft::WRL::ComPtr<ID3D12Resource> bloomTemp; // результат горизонтального blur
        UINT rtvBase = 0; // индекс первого RTV цели в rtvHeap_
        UINT srvBase = 0; // индекс первого SRV цели в cbvSrvUavHeap_
        UINT width = 0;
        UINT height = 0;
        UINT bloomWidth = 0;
        UINT bloomHeight = 0;
    };

    bool Fail(HRESULT hr, const wchar_t* operation);
    bool WaitForFence(UINT64 value);
    bool WaitForGpu();

    bool CreateRootSignature();
    bool CreatePipelineStates();
    bool CreateUploadBuffers();

    bool CreateBackBufferViews(SwapChainTarget& target);
    bool CreateOffscreenTargets(SwapChainTarget& target);
    void CreateSrv(UINT slot, ID3D12Resource* resource);

    D3D12_CPU_DESCRIPTOR_HANDLE RtvHandle(UINT slot) const;
    D3D12_CPU_DESCRIPTOR_HANDLE SrvCpuHandle(UINT slot) const;
    D3D12_GPU_DESCRIPTOR_HANDLE SrvGpuHandle(UINT slot) const;

    Microsoft::WRL::ComPtr<ID3D12Device> device_;
    Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue_;
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> commandList_;
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> rtvHeap_;
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> cbvSrvUavHeap_;
    Microsoft::WRL::ComPtr<ID3D12Fence> fence_;
    Microsoft::WRL::ComPtr<IDXGIFactory2> factory_;

    Microsoft::WRL::ComPtr<ID3D12RootSignature> rootSignature_;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> particlePipeline_;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> ribbonPipeline_;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> brightPassPipeline_;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> blurHorizontalPipeline_;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> blurVerticalPipeline_;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> compositePipeline_;

    // Upload-буфер констант: kFrameCount * kMaxSwapChains слотов по 256 байт.
    Microsoft::WRL::ComPtr<ID3D12Resource> frameConstantsUpload_;
    std::uint8_t* mappedFrameConstants_ = nullptr;

    // Вершинные буферы инстансов частиц: свой на каждый кадр in-flight.
    Microsoft::WRL::ComPtr<ID3D12Resource> particleInstanceUpload_[kFrameCount];
    ParticleInstance* mappedParticleInstances_[kFrameCount] = {};

    // Сетка лент: вершинный и индексный upload на каждый кадр in-flight.
    Microsoft::WRL::ComPtr<ID3D12Resource> ribbonVertexUpload_[kFrameCount];
    RibbonVertex* mappedRibbonVertices_[kFrameCount] = {};
    Microsoft::WRL::ComPtr<ID3D12Resource> ribbonIndexUpload_[kFrameCount];
    std::uint32_t* mappedRibbonIndices_[kFrameCount] = {};

    UINT rtvDescriptorSize_ = 0;
    UINT cbvSrvUavDescriptorSize_ = 0;
    HANDLE fenceEvent_ = nullptr;
    UINT64 nextFenceValue_ = 1;
    UINT frameIndex_ = 0;

    FrameContext frames_[kFrameCount];
    std::vector<SwapChainTarget> targets_;
    std::wstring lastError_;
};
