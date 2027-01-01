// ============================================================================
// TextRasterizer — DirectWrite/Direct2D -> WIC bitmap (Этап 4).
//
// Текст рисуется в прозрачный BGRA-битмап 1600x800 с использованием
// DirectWrite (IDWriteTextFormat + DrawText) и Direct2D software render target.
// Затем альфа-канал (покрытие глифов) считывается в память CPU.
// ============================================================================

#include "text_rasterizer.h"

#include <algorithm>
#include <cmath>
#include <string>

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "uuid.lib")

namespace {

// Верхняя (крупная) и нижняя (мелкая) строки расположены близко друг к другу;
// их прямоугольники могут пересекаться, но видимые глифы не накладываются.
constexpr float kPrimaryLayoutTop = 80.0f;
constexpr float kPrimaryLayoutBottom = 600.0f;
constexpr float kSecondaryLayoutTop = 468.0f;
constexpr float kSecondaryLayoutBottom = 632.0f;
constexpr float kHorizontalMargin = 80.0f;
constexpr std::uint8_t kCoverageThreshold = 96;

} // namespace

bool TextRasterizer::Fail(const wchar_t* what, HRESULT hr) {
    lastError_ = std::wstring(what) + L" (HRESULT " + std::to_wstring(static_cast<long>(hr)) + L")";
    OutputDebugStringW((L"[TextRasterizer] " + lastError_ + L"\n").c_str());
    return false;
}

void TextRasterizer::Shutdown() {
    whiteBrush_.Reset();
    renderTarget_.Reset();
    bitmap_.Reset();
    wic_.Reset();
    d2d_.Reset();
    secondaryFormat_.Reset();
    primaryFormat_.Reset();
    fontFallback_.Reset();
    dwrite_.Reset();
    pixels_.clear();
    width_ = 0;
    height_ = 0;
    lastError_.clear();
}

bool TextRasterizer::Initialize() {
    Shutdown();

    HRESULT hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                     reinterpret_cast<IUnknown**>(dwrite_.GetAddressOf()));
    if (FAILED(hr)) {
        return Fail(L"DWriteCreateFactory", hr);
    }
    // DirectWrite's system fallback resolves emoji to Segoe UI Emoji /
    // Segoe UI Symbol. Keep it explicitly for status layouts (alpha masks
    // use the monochrome glyph outlines; color emoji bitmaps are not needed).
    Microsoft::WRL::ComPtr<IDWriteFactory2> factory2;
    if (SUCCEEDED(dwrite_.As(&factory2))) {
        (void)factory2->GetSystemFontFallback(&fontFallback_);
    }

    hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), nullptr,
                           reinterpret_cast<void**>(d2d_.GetAddressOf()));
    if (FAILED(hr)) {
        return Fail(L"D2D1CreateFactory", hr);
    }

    hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                          IID_PPV_ARGS(&wic_));
    if (FAILED(hr)) {
        return Fail(L"CoCreateInstance(WICImagingFactory)", hr);
    }

    hr = wic_->CreateBitmap(kWidth, kHeight, GUID_WICPixelFormat32bppPBGRA,
                            WICBitmapCacheOnLoad, bitmap_.GetAddressOf());
    if (FAILED(hr)) {
        return Fail(L"IWICImagingFactory::CreateBitmap", hr);
    }

    D2D1_RENDER_TARGET_PROPERTIES rtProps = {};
    rtProps.type = D2D1_RENDER_TARGET_TYPE_SOFTWARE;
    rtProps.pixelFormat.format = DXGI_FORMAT_B8G8R8A8_UNORM;
    rtProps.pixelFormat.alphaMode = D2D1_ALPHA_MODE_PREMULTIPLIED;
    rtProps.dpiX = 96.0f;
    rtProps.dpiY = 96.0f;
    rtProps.usage = D2D1_RENDER_TARGET_USAGE_NONE;
    rtProps.minLevel = D2D1_FEATURE_LEVEL_DEFAULT;
    hr = d2d_->CreateWicBitmapRenderTarget(bitmap_.Get(), &rtProps, renderTarget_.GetAddressOf());
    if (FAILED(hr)) {
        return Fail(L"ID2D1Factory::CreateWicBitmapRenderTarget", hr);
    }
    renderTarget_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);

    const D2D1_COLOR_F white = {1.0f, 1.0f, 1.0f, 1.0f};
    hr = renderTarget_->CreateSolidColorBrush(&white, nullptr, whiteBrush_.GetAddressOf());
    if (FAILED(hr)) {
        return Fail(L"CreateSolidColorBrush", hr);
    }

    // Крупная светлая строка (время / кастомный текст) и строка поменьше (дата).
    auto createFormat = [this](float fontSize, DWRITE_FONT_WEIGHT weight,
                               Microsoft::WRL::ComPtr<IDWriteTextFormat>& format) -> HRESULT {
        HRESULT hrFormat = dwrite_->CreateTextFormat(L"Segoe UI", nullptr, weight,
                                                     DWRITE_FONT_STYLE_NORMAL,
                                                     DWRITE_FONT_STRETCH_NORMAL, fontSize,
                                                     L"en-US", format.GetAddressOf());
        if (SUCCEEDED(hrFormat)) {
            format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            format->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
        }
        return hrFormat;
    };

    hr = createFormat(330.0f, DWRITE_FONT_WEIGHT_LIGHT, primaryFormat_);
    if (FAILED(hr)) {
        return Fail(L"IDWriteFactory::CreateTextFormat(primary)", hr);
    }
    hr = createFormat(112.0f, DWRITE_FONT_WEIGHT_MEDIUM, secondaryFormat_);
    if (FAILED(hr)) {
        return Fail(L"IDWriteFactory::CreateTextFormat(secondary)", hr);
    }

    width_ = kWidth;
    height_ = kHeight;
    pixels_.resize(static_cast<size_t>(width_) * height_ * 4);
    return true;
}

bool TextRasterizer::Render(const std::wstring& primary, const std::wstring& secondary) {
    if (!renderTarget_ || !bitmap_ || pixels_.empty()) {
        lastError_ = L"TextRasterizer не инициализирован.";
        return false;
    }

    HRESULT hr = S_OK;
    Microsoft::WRL::ComPtr<IDWriteTextLayout> fittedLayout;
    DWRITE_TEXT_METRICS fittedMetrics = {};
    const bool autoFitStatus = !primary.empty() && secondary.empty();

    if (autoFitStatus) {
        // Внешний статус dsh может быть длинной строкой без времени/даты под ней.
        // Используем почти весь холст и подбираем кегль так, чтобы текст
        // (включая переносы) полностью поместился по высоте.
        constexpr float kStatusAreaTop = 35.0f;
        constexpr float kStatusAreaBottom = 765.0f;
        constexpr float kStatusAreaHeight = kStatusAreaBottom - kStatusAreaTop;
        const float areaWidth = static_cast<float>(width_) - 2.0f * kHorizontalMargin;

        for (float fontSize = 330.0f; fontSize >= 80.0f; fontSize -= 10.0f) {
            primaryFormat_.Reset();
            fittedLayout.Reset();
            hr = dwrite_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                           DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                           fontSize, L"en-US", primaryFormat_.GetAddressOf());
            if (FAILED(hr)) {
                return Fail(L"IDWriteFactory::CreateTextFormat(status)", hr);
            }
            primaryFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            // Выравниваем вручную по metrics.height ниже (maxHeight здесь 4096,
            // поэтому CENTER внутри такого высокого бокса сдвинул бы текст вниз).
            primaryFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
            primaryFormat_->SetWordWrapping(DWRITE_WORD_WRAPPING_EMERGENCY_BREAK);

            hr = dwrite_->CreateTextLayout(primary.c_str(), static_cast<UINT32>(primary.size()),
                                           primaryFormat_.Get(), areaWidth, 4096.0f,
                                           fittedLayout.GetAddressOf());
            if (FAILED(hr)) {
                return Fail(L"IDWriteFactory::CreateTextLayout(status)", hr);
            }
            if (fontFallback_) {
                Microsoft::WRL::ComPtr<IDWriteTextLayout2> layout2;
                if (SUCCEEDED(fittedLayout.As(&layout2))) {
                    (void)layout2->SetFontFallback(fontFallback_.Get());
                }
            }
            fittedLayout->GetMetrics(&fittedMetrics);
            if (fittedMetrics.height <= kStatusAreaHeight) {
                break;
            }
        }
    } else {
        // Время/дата или короткий кастомный текст с нижней строкой.
        float primarySize = 330.0f;
        if (primary.size() > 14) {
            primarySize = 190.0f;
        } else if (primary.size() > 9) {
            primarySize = 240.0f;
        } else if (primary.size() > 6) {
            primarySize = 290.0f;
        }
        primaryFormat_.Reset();
        hr = dwrite_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_LIGHT,
                                       DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                       primarySize, L"en-US", primaryFormat_.GetAddressOf());
        if (FAILED(hr)) {
            return Fail(L"IDWriteFactory::CreateTextFormat(primary size)", hr);
        }
        primaryFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        primaryFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        primaryFormat_->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    }

    renderTarget_->BeginDraw();
    renderTarget_->SetTransform(D2D1::Matrix3x2F::Identity());
    renderTarget_->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));

    if (autoFitStatus && fittedLayout) {
        constexpr float kStatusAreaTop = 35.0f;
        constexpr float kStatusAreaBottom = 765.0f;
        const float originY = kStatusAreaTop +
                              (kStatusAreaBottom - kStatusAreaTop - fittedMetrics.height) * 0.5f;
        const D2D1_POINT_2F origin = {kHorizontalMargin, originY};
        renderTarget_->DrawTextLayout(origin, fittedLayout.Get(), whiteBrush_.Get(),
                                      D2D1_DRAW_TEXT_OPTIONS_NONE);
    } else if (!primary.empty()) {
        const D2D1_RECT_F layout = {kHorizontalMargin, kPrimaryLayoutTop,
                                    static_cast<FLOAT>(width_) - kHorizontalMargin,
                                    kPrimaryLayoutBottom};
        renderTarget_->DrawText(primary.c_str(), static_cast<UINT32>(primary.size()),
                                primaryFormat_.Get(), &layout, whiteBrush_.Get(),
                                D2D1_DRAW_TEXT_OPTIONS_NONE, DWRITE_MEASURING_MODE_NATURAL);
    }
    if (!secondary.empty()) {
        const D2D1_RECT_F layout = {kHorizontalMargin, kSecondaryLayoutTop,
                                    static_cast<FLOAT>(width_) - kHorizontalMargin,
                                    kSecondaryLayoutBottom};
        renderTarget_->DrawText(secondary.c_str(), static_cast<UINT32>(secondary.size()),
                                secondaryFormat_.Get(), &layout, whiteBrush_.Get(),
                                D2D1_DRAW_TEXT_OPTIONS_NONE, DWRITE_MEASURING_MODE_NATURAL);
    }

    hr = renderTarget_->EndDraw();
    if (FAILED(hr)) {
        return Fail(L"ID2D1RenderTarget::EndDraw", hr);
    }

    const UINT stride = width_ * 4;
    hr = bitmap_->CopyPixels(nullptr, stride, static_cast<UINT>(pixels_.size()), pixels_.data());
    if (FAILED(hr)) {
        return Fail(L"IWICBitmap::CopyPixels", hr);
    }
    return true;
}

void TextRasterizer::SamplePoints(std::uint32_t count, std::mt19937& rng,
                                  std::vector<DirectX::XMFLOAT2>& out) const {
    out.clear();
    if (count == 0 || width_ == 0 || height_ == 0 || pixels_.size() < static_cast<size_t>(width_) * height_ * 4) {
        return;
    }

    std::vector<std::uint32_t> edge;
    std::vector<std::uint32_t> fill;

    // Альфа-канал PBGRA — покрытие глифа (0..255).
    auto alphaAt = [this](UINT x, UINT y) -> std::uint8_t {
        return pixels_[(static_cast<size_t>(y) * width_ + x) * 4 + 3];
    };
    for (UINT y = 1; y + 1 < height_; ++y) {
        for (UINT x = 1; x + 1 < width_; ++x) {
            const std::uint8_t a = alphaAt(x, y);
            if (a < kCoverageThreshold) {
                continue;
            }
            const bool boundary =
                alphaAt(x - 1, y) < kCoverageThreshold || alphaAt(x + 1, y) < kCoverageThreshold ||
                alphaAt(x, y - 1) < kCoverageThreshold || alphaAt(x, y + 1) < kCoverageThreshold;
            const std::uint32_t index = y * width_ + x;
            if (boundary) {
                edge.push_back(index);
            } else {
                fill.push_back(index);
            }
        }
    }

    if (edge.empty() && fill.empty()) {
        return; // на маске нет покрытия
    }

    std::shuffle(edge.begin(), edge.end(), rng);
    std::shuffle(fill.begin(), fill.end(), rng);

    // 80% точек — по контуру букв, 20% — внутри штрихов для плотности.
    const std::uint32_t edgeQuota = count * 4 / 5;
    std::vector<std::uint32_t> chosen;
    chosen.reserve(count);
    const std::uint32_t edgeTake = std::min<std::uint32_t>(edgeQuota, static_cast<std::uint32_t>(edge.size()));
    chosen.insert(chosen.end(), edge.begin(), edge.begin() + edgeTake);
    const std::uint32_t fillTake = std::min<std::uint32_t>(count - edgeTake, static_cast<std::uint32_t>(fill.size()));
    chosen.insert(chosen.end(), fill.begin(), fill.begin() + fillTake);

    // Если одного пула не хватило — добираем из другого.
    if (chosen.size() < count) {
        const std::uint32_t edgeExtra = std::min<std::uint32_t>(
            count - static_cast<std::uint32_t>(chosen.size()),
            static_cast<std::uint32_t>(edge.size()) - edgeTake);
        chosen.insert(chosen.end(), edge.begin() + edgeTake, edge.begin() + edgeTake + edgeExtra);
    }
    if (chosen.size() < count) {
        const std::uint32_t fillExtra = std::min<std::uint32_t>(
            count - static_cast<std::uint32_t>(chosen.size()),
            static_cast<std::uint32_t>(fill.size()) - fillTake);
        chosen.insert(chosen.end(), fill.begin() + fillTake, fill.begin() + fillTake + fillExtra);
    }

    // Повторное использование точек с небольшим джиттером — крайний случай.
    std::vector<std::uint32_t> pool;
    if (chosen.empty()) {
        pool = edge;
        pool.insert(pool.end(), fill.begin(), fill.end());
    }
    size_t poolIndex = 0;
    while (chosen.size() < count) {
        if (!pool.empty()) {
            chosen.push_back(pool[poolIndex % pool.size()]);
            ++poolIndex;
        } else {
            chosen.push_back(chosen[chosen.size() % chosen.size()]);
        }
    }

    std::shuffle(chosen.begin(), chosen.end(), rng);
    std::uniform_real_distribution<float> jitter(-0.5f, 0.5f);
    out.reserve(count);
    for (std::uint32_t index : chosen) {
        const UINT x = index % width_;
        const UINT y = index / width_;
        float u = (static_cast<float>(x) + 0.5f + jitter(rng)) / static_cast<float>(width_);
        float v = (static_cast<float>(y) + 0.5f + jitter(rng)) / static_cast<float>(height_);
        u = std::clamp(u, 0.0f, 1.0f);
        v = std::clamp(v, 0.0f, 1.0f);
        out.push_back({u, v});
    }
}
