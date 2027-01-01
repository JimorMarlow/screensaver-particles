#pragma once

// ============================================================================
// TextRasterizer — рендеринг текста через DirectWrite + Direct2D в WIC-битмап
// (Этап 4). Результат — маска покрытия глифов в памяти CPU.
//
// ParticleSystem использует эту маску как источник точек притяжения частиц
// (контур букв + немного внутреннего заполнения). Никакого GDI-текста:
// раскладка и сглаживание выполняются DirectWrite/Direct2D.
// ============================================================================

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <dwrite_2.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <DirectXMath.h>
#include <cstdint>
#include <random>
#include <string>
#include <vector>

class TextRasterizer {
public:
    TextRasterizer() = default;
    ~TextRasterizer() = default;

    bool Initialize();
    void Shutdown();

    // Рисует две строки в общий битмап фиксированного размера (Primary — крупнее).
    bool Render(const std::wstring& primary, const std::wstring& secondary);

    // Возвращает count точек в нормированных координатах маски [0,1] x [0,1]
    // (u — слева направо, v — сверху вниз). Большинство точек — на контуре
    // букв, остальные — внутри штрихов.
    void SamplePoints(std::uint32_t count, std::mt19937& rng,
                      std::vector<DirectX::XMFLOAT2>& out) const;

    UINT Width() const { return width_; }
    UINT Height() const { return height_; }
    const std::vector<std::uint8_t>& Pixels() const { return pixels_; }
    const std::wstring& LastError() const { return lastError_; }

private:
    static constexpr UINT kWidth = 1600;
    static constexpr UINT kHeight = 800;

    bool Fail(const wchar_t* what, HRESULT hr = S_OK);

    Microsoft::WRL::ComPtr<IDWriteFactory> dwrite_;
    Microsoft::WRL::ComPtr<IDWriteFontFallback> fontFallback_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> primaryFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> secondaryFormat_;
    Microsoft::WRL::ComPtr<ID2D1Factory> d2d_;
    Microsoft::WRL::ComPtr<IWICImagingFactory> wic_;
    Microsoft::WRL::ComPtr<IWICBitmap> bitmap_;
    Microsoft::WRL::ComPtr<ID2D1RenderTarget> renderTarget_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> whiteBrush_;

    std::vector<std::uint8_t> pixels_; // BGRA, premultiplied
    UINT width_ = 0;
    UINT height_ = 0;
    std::wstring lastError_;
};
