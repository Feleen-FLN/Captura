// C++20 | captura.cpp | Windows 11 x64 | MSVC, Win32 + Direct2D + DirectComposition + GDI+
// Port de captura.ps1. Win+Shift+S congela los monitores. Direct2D dibuja por procesador (WARP): abre en
// ~20 ms contra ~200 ms de la tarjeta de video y casi no deja memoria. La mezcla final la hace Windows.
#define UNICODE
#define _UNICODE
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <objidl.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>
using std::max;
using std::min;
#include <gdiplus.h>
#include <commctrl.h>
#include <d2d1_1.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dwmapi.h>
#include <dxgi1_2.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wrl/client.h>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "dxguid.lib")
#pragma comment(lib, "dcomp.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

using Microsoft::WRL::ComPtr;
using Clock = std::chrono::steady_clock;
using Picture = std::unique_ptr<Gdiplus::Bitmap>;

static double Since(Clock::time_point from) { return std::chrono::duration<double, std::milli>(Clock::now() - from).count(); }

static HINSTANCE instance;
static HWND mainWindow;
static std::wstring home;
static bool saveFiles = true, testing = false;

// tecla sin ninguna funcion asignada
static void EmptyKey()
{
    INPUT tap[2]{};
    tap[0].type = tap[1].type = INPUT_KEYBOARD;
    tap[0].ki.wVk = tap[1].ki.wVk = 0xE8;
    tap[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, tap, sizeof(INPUT));
}

// ---------------------------------------------------------------- portapapeles y archivos

static std::wstring PicturesFolder()
{
    PWSTR raw = nullptr;
    std::wstring folder;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Pictures, 0, nullptr, &raw))) folder = std::wstring(raw) + L"\\Capturas";
    CoTaskMemFree(raw);
    return folder;
}

static const CLSID PngEncoder = { 0x557cf406, 0x1a04, 0x11d3, { 0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e } };

// el PNG en memoria, para pegarlo sin perder la transparencia
static HGLOBAL PngInMemory(Gdiplus::Bitmap& picture)
{
    Microsoft::WRL::ComPtr<IStream> stream;
    HGLOBAL memory = nullptr;
    if (FAILED(CreateStreamOnHGlobal(nullptr, FALSE, &stream))) return nullptr;
    if (FAILED(GetHGlobalFromStream(stream.Get(), &memory))) return nullptr;
    if (picture.Save(stream.Get(), &PngEncoder) == Gdiplus::Ok) return memory;
    GlobalFree(memory);
    return nullptr;
}

// Explorer usa CF_HDROP para pegar la captura como archivo en el escritorio.
static HGLOBAL FileDrop(const std::wstring& file)
{
    if (file.empty() || GetFileAttributesW(file.c_str()) == INVALID_FILE_ATTRIBUTES) return nullptr;
    const size_t bytes = (file.size() + 2) * sizeof(wchar_t);
    HGLOBAL block = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(DROPFILES) + bytes);
    if (!block) return nullptr;
    auto* drop = static_cast<DROPFILES*>(GlobalLock(block));
    if (!drop) { GlobalFree(block); return nullptr; }
    drop->pFiles = sizeof(DROPFILES);
    drop->fWide = TRUE;
    memcpy(reinterpret_cast<char*>(drop) + sizeof(DROPFILES), file.c_str(), bytes - sizeof(wchar_t));
    GlobalUnlock(block);
    return block;
}

static bool CopyToClipboard(Gdiplus::Bitmap& picture, const std::wstring& file = {})
{
    const int w = static_cast<int>(picture.GetWidth()), h = static_cast<int>(picture.GetHeight());
    // forma libre: va como PNG con transparencia; CF_DIB no la admite y queda sobre blanco
    HGLOBAL png = nullptr;
    std::unique_ptr<Gdiplus::Bitmap> flat;
    if (Gdiplus::IsAlphaPixelFormat(picture.GetPixelFormat()))
    {
        png = PngInMemory(picture);
        flat = std::make_unique<Gdiplus::Bitmap>(w, h, PixelFormat24bppRGB);
        Gdiplus::Graphics g(flat.get());
        g.Clear(Gdiplus::Color(0xFFFFFFFF));
        g.DrawImage(&picture, Gdiplus::Rect(0, 0, w, h));
    }
    Gdiplus::Bitmap& opaque = flat ? *flat : picture;
    const size_t stride = (static_cast<size_t>(w) * 3 + 3) & ~static_cast<size_t>(3);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + stride * h);
    if (!memory) return false;
    auto* header = static_cast<BITMAPINFOHEADER*>(GlobalLock(memory));
    *header = { sizeof(BITMAPINFOHEADER), w, h, 1, 24, BI_RGB };
    Gdiplus::BitmapData data{};
    data.Width = w; data.Height = h; data.PixelFormat = PixelFormat24bppRGB;
    // de abajo hacia arriba: se escribe desde la ultima fila con paso negativo
    data.Stride = -static_cast<int>(stride);
    data.Scan0 = reinterpret_cast<uint8_t*>(header + 1) + stride * (h - 1);
    Gdiplus::Rect whole(0, 0, w, h);
    bool ok = opaque.LockBits(&whole, Gdiplus::ImageLockModeRead | Gdiplus::ImageLockModeUserInputBuf, PixelFormat24bppRGB, &data) == Gdiplus::Ok;
    if (ok) opaque.UnlockBits(&data);
    GlobalUnlock(memory);
    for (int attempt = 0; ok && attempt < 10; attempt++, Sleep(100))
    {
        if (!OpenClipboard(mainWindow)) continue;
        EmptyClipboard();
        if (HGLOBAL drop = FileDrop(file))
            if (!SetClipboardData(CF_HDROP, drop)) GlobalFree(drop);
        if (png && SetClipboardData(RegisterClipboardFormatW(L"PNG"), png)) png = nullptr;
        ok = SetClipboardData(CF_DIB, memory) != nullptr;
        CloseClipboard();
        if (png) GlobalFree(png);
        png = nullptr;
        if (ok) return true;   // ahora la memoria es del portapapeles
        break;
    }
    GlobalFree(memory);
    if (png) GlobalFree(png);
    return false;
}

static bool SavePng(Gdiplus::Bitmap& picture, const std::wstring& file)
{
    return picture.Save(file.c_str(), &PngEncoder, nullptr) == Gdiplus::Ok;
}

// ---------------------------------------------------------------- barra: mismo dibujo que antes, con GDI+

enum class Mode { Rectangulo, Ventana, Pantalla, Libre };
static Mode mode = Mode::Rectangulo;   // se recuerda entre capturas

constexpr int BarW = 273, BarH = 48, ShadowPad = 18, ShadowDrop = 8, ButtonCount = 6;
constexpr RECT Buttons[ButtonCount] = { { 11, 9, 41, 39 }, { 53, 9, 83, 39 }, { 95, 9, 125, 39 }, { 137, 9, 167, 39 }, { 179, 9, 209, 39 }, { 232, 9, 262, 39 } };
static const wchar_t* const Names[ButtonCount] = { L"Rectángulo", L"Forma libre", L"Ventana", L"Pantalla completa", L"Las 2 pantallas", L"Cerrar" };

static void AddRound(Gdiplus::GraphicsPath& shape, int x, int y, int w, int h, int radius)
{
    const int d = radius * 2;
    shape.AddArc(x, y, d, d, 180, 90);
    shape.AddArc(x + w - d, y, d, d, 270, 90);
    shape.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    shape.AddArc(x, y + h - d, d, d, 90, 90);
    shape.CloseFigure();
}

static void FillRound(Gdiplus::Graphics& g, int x, int y, int w, int h, int radius, Gdiplus::Color color)
{
    Gdiplus::GraphicsPath shape;
    AddRound(shape, x, y, w, h, radius);
    Gdiplus::SolidBrush brush(color);
    g.FillPath(&brush, &shape);
}

static void DrawRound(Gdiplus::Graphics& g, Gdiplus::Pen& pen, int x, int y, int w, int h, int radius)
{
    Gdiplus::GraphicsPath shape;
    AddRound(shape, x, y, w, h, radius);
    g.DrawPath(&pen, &shape);
}

// el "+" de la esquina: primero borra lo que haya debajo
static void Plus(Gdiplus::Graphics& g, Gdiplus::Pen& pen, Gdiplus::Color back)
{
    Gdiplus::SolidBrush erase(back);
    g.FillRectangle(&erase, 17, 17, 8, 8);
    g.DrawLine(&pen, 17, 20, 23, 20);
    g.DrawLine(&pen, 20, 17, 20, 23);
}

// pixeles exactos del boton de 30x30, linea de 1 px en coordenadas enteras
static void DrawIcon(Gdiplus::Graphics& g, int index, Gdiplus::Color color, Gdiplus::Color back)
{
    using Gdiplus::Point;
    Gdiplus::Pen pen(color, 1.0f);
    switch (index)
    {
    case 0: DrawRound(g, pen, 7, 8, 15, 12, 2); Plus(g, pen, back); break;
    case 1:
    {
        const Point curve[] = { { 12, 7 }, { 16, 10 }, { 22, 15 }, { 18, 20 }, { 10, 20 }, { 7, 13 } };
        g.DrawClosedCurve(&pen, curve, 6);
        Plus(g, pen, back);
        break;
    }
    case 2: DrawRound(g, pen, 8, 7, 13, 13, 2); g.DrawLine(&pen, 8, 10, 21, 10); Plus(g, pen, back); break;
    case 3:
    {
        DrawRound(g, pen, 7, 9, 15, 11, 1);
        const Point corners[4][3] = { { { 10, 13 }, { 10, 12 }, { 12, 12 } }, { { 17, 12 }, { 19, 12 }, { 19, 13 } },
                                      { { 10, 16 }, { 10, 17 }, { 12, 17 } }, { { 17, 17 }, { 19, 17 }, { 19, 16 } } };
        for (const auto& corner : corners) g.DrawLines(&pen, corner, 3);
        break;
    }
    case 4:   // monitor grande y, a su derecha, uno chico
        DrawRound(g, pen, 6, 9, 11, 9, 1);
        g.DrawLine(&pen, 11, 18, 11, 21); g.DrawLine(&pen, 9, 21, 14, 21);
        DrawRound(g, pen, 19, 13, 5, 5, 1);
        g.DrawLine(&pen, 21, 18, 21, 21); g.DrawLine(&pen, 20, 21, 23, 21);
        break;
    default: g.DrawLine(&pen, 9, 9, 20, 20); g.DrawLine(&pen, 20, 9, 9, 20); break;
    }
}

static Picture RenderBar(int over)
{
    using Gdiplus::Color;
    auto image = std::make_unique<Gdiplus::Bitmap>(BarW, BarH, PixelFormat32bppPARGB);
    Gdiplus::Graphics g(image.get());
    const Color base(32, 32, 32);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    FillRound(g, 0, 0, BarW - 1, BarH - 1, 10, base);
    Gdiplus::SolidBrush line(Color(90, 90, 90));
    g.FillRectangle(&line, 220, 14, 1, 20);
    for (int i = 0; i < ButtonCount; i++)
    {
        const bool selected = (i == 0 && mode == Mode::Rectangulo) || (i == 1 && mode == Mode::Libre) || (i == 2 && mode == Mode::Ventana);
        const Color back = selected ? Color(196, 190, 240) : i == over ? Color(58, 58, 58) : base;
        Gdiplus::GraphicsState state = g.Save();
        g.TranslateTransform(static_cast<float>(Buttons[i].left), static_cast<float>(Buttons[i].top));
        if (selected || i == over) FillRound(g, 0, 0, 29, 29, 6, back);
        DrawIcon(g, i, selected ? Color(30, 30, 40) : Color(255, 255, 255), back);
        g.Restore(state);
    }
    return image;
}

// sombra medida sobre la del recorte de Windows: caida 8 px, difuminado de 5 px, 23 % de negro
static std::vector<uint32_t> ShadowPixels()
{
    const int w = BarW + 2 * ShadowPad, h = BarH + 2 * ShadowPad;
    const double radius = 10, blur = 5, strength = 0.235, halfW = (BarW - 1) / 2.0, halfH = (BarH - 1) / 2.0;
    std::vector<uint32_t> pixels(static_cast<size_t>(w) * h);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
        {
            const double dx = std::abs(x + 0.5 - ShadowPad - halfW) - (halfW - radius);
            const double dy = std::abs(y + 0.5 - ShadowPad - halfH) - (halfH - radius);
            const double ox = max(dx, 0.0), oy = max(dy, 0.0);
            const double distance = std::sqrt(ox * ox + oy * oy) + min(max(dx, dy), 0.0) - radius;
            const double amount = strength / (1 + std::exp(1.7 * distance / blur));
            pixels[static_cast<size_t>(y) * w + x] = static_cast<uint32_t>(std::lround(255 * amount)) << 24;
        }
    return pixels;
}

// ---------------------------------------------------------------- capa de seleccion

class Selector
{
public:
    Picture result;
    RECT area{};   // zona elegida, en coordenadas de la foto

    // pixels: foto de todos los monitores, 32 bits de arriba hacia abajo, del tamano de desk
    Selector(const uint32_t* pixels, RECT desk, RECT monitor, std::vector<RECT> windows)
        : pixels_(pixels), desk_(desk), monitor_(monitor), windows_(std::move(windows))
    {
        width_ = desk.right - desk.left;
        height_ = desk.bottom - desk.top;
        barX_ = monitor.left + (monitor.right - monitor.left - BarW) / 2;
        barTop_ = monitor.top + 12;
    }

    ~Selector()
    {
        if (tips_) DestroyWindow(tips_);
        if (window_) { RemovePropW(window_, L"NonRudeHWND"); DestroyWindow(window_); }
    }

    bool Run()
    {
        const auto started = Clock::now();
        window_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP, L"CapturaCapa", L"", WS_POPUP,
                                  desk_.left, desk_.top, width_, height_, nullptr, nullptr, instance, this);
        if (!window_ || !CreateDevice()) return false;
        // sin esto Windows la toma por una app a pantalla completa y activa "No molestar"
        SetPropW(window_, L"NonRudeHWND", reinterpret_cast<HANDLE>(1));
        const double device = Since(started);
        if (!Draw(0, barTop_ - SlideDistance(), 1)) return false;
        ShowWindow(window_, SW_SHOW);
        EmptyKey();   // Windows solo deja pasar al frente a quien envio la ultima tecla
        SetForegroundWindow(window_);
        SetFocus(window_);
        if (testing) std::printf("dispositivo %.0f ms, primer cuadro %.0f ms\n", device, Since(started));
        Entrance();
        CreateTips();

        MSG message{};
        while (!done_)
        {
            const BOOL got = GetMessageW(&message, nullptr, 0, 0);
            if (got <= 0) { if (got == 0) PostQuitMessage(static_cast<int>(message.wParam)); break; }
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        ShowWindow(window_, SW_HIDE);
        // El selector ya no necesita la copia de pantalla ni las superficies graficas.
        brush_.Reset(); shadow_.Reset(); bar_.Reset(); shot_.Reset();
        d2d_.Reset(); factory_.Reset(); visual_.Reset(); target_.Reset();
        composition_.Reset(); chain_.Reset(); d3d_.Reset();
        return result != nullptr;
    }

    static LRESULT CALLBACK Proc(HWND window, UINT message, WPARAM wp, LPARAM lp)
    {
        if (message == WM_NCCREATE)
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
        auto* self = reinterpret_cast<Selector*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        return self && self->d2d_ ? self->Handle(window, message, wp, lp) : DefWindowProcW(window, message, wp, lp);
    }

private:
    const uint32_t* pixels_;
    RECT desk_, monitor_;
    std::vector<RECT> windows_;
    std::vector<POINT> path_;
    int width_ = 0, height_ = 0, barX_ = 0, barTop_ = 0, over_ = -1, pressed_ = -1;
    POINT start_{}, end_{};
    RECT hover_{};
    bool dragging_ = false, barVisible_ = true, done_ = false;
    Clock::time_point barLeft_{};   // cuando empezo a irse la barra
    HWND window_ = nullptr, tips_ = nullptr;

    ComPtr<ID3D11Device> d3d_;
    ComPtr<IDXGISwapChain1> chain_;
    ComPtr<ID2D1Factory1> factory_;
    ComPtr<ID2D1DeviceContext> d2d_;
    ComPtr<IDCompositionDevice> composition_;
    ComPtr<IDCompositionTarget> target_;
    ComPtr<IDCompositionVisual> visual_;
    ComPtr<ID2D1Bitmap1> shot_, bar_, shadow_;
    ComPtr<ID2D1SolidColorBrush> brush_;

    bool CreateDevice()
    {
        if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                     nullptr, 0, D3D11_SDK_VERSION, &d3d_, nullptr, nullptr))) return false;
        ComPtr<IDXGIDevice1> dxgi;
        ComPtr<IDXGIAdapter> adapter;
        ComPtr<IDXGIFactory2> dxgiFactory;
        if (FAILED(d3d_.As(&dxgi)) || FAILED(dxgi->GetAdapter(&adapter)) || FAILED(adapter->GetParent(IID_PPV_ARGS(&dxgiFactory)))) return false;
        dxgi->SetMaximumFrameLatency(1);

        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = width_; desc.Height = height_;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 2;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
        if (FAILED(dxgiFactory->CreateSwapChainForComposition(d3d_.Get(), &desc, nullptr, &chain_))) return false;

        ComPtr<ID2D1Device> device;
        ComPtr<ID2D1DeviceContext> context;
        ComPtr<IDXGISurface> surface;
        ComPtr<ID2D1Bitmap1> back;
        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory_.GetAddressOf())) ||
            FAILED(factory_->CreateDevice(dxgi.Get(), &device)) ||
            FAILED(device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &context)) ||
            FAILED(chain_->GetBuffer(0, IID_PPV_ARGS(&surface)))) return false;

        const auto pixel = D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED);
        if (FAILED(context->CreateBitmapFromDxgiSurface(surface.Get(),
                D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW, pixel), &back))) return false;
        context->SetTarget(back.Get());
        if (FAILED(context->CreateBitmap(D2D1::SizeU(width_, height_), pixels_, width_ * 4,
                D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE)), &shot_)) ||
            FAILED(context->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0), &brush_))) return false;
        const auto shadowPixels = ShadowPixels();
        if (FAILED(context->CreateBitmap(D2D1::SizeU(BarW + 2 * ShadowPad, BarH + 2 * ShadowPad), shadowPixels.data(),
                (BarW + 2 * ShadowPad) * 4, D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE, pixel), &shadow_)) ||
            FAILED(context->CreateBitmap(D2D1::SizeU(BarW, BarH), nullptr, 0,
                D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE, pixel), &bar_))) return false;

        if (FAILED(DCompositionCreateDevice(dxgi.Get(), IID_PPV_ARGS(&composition_))) ||
            FAILED(composition_->CreateTargetForHwnd(window_, TRUE, &target_)) ||
            FAILED(composition_->CreateVisual(&visual_))) return false;
        visual_->SetContent(chain_.Get());
        target_->SetRoot(visual_.Get());
        composition_->Commit();
        d2d_ = context;
        UpdateBar();
        return true;
    }

    void UpdateBar()
    {
        Picture image = RenderBar(over_);
        Gdiplus::Rect whole(0, 0, BarW, BarH);
        Gdiplus::BitmapData data{};
        if (image->LockBits(&whole, Gdiplus::ImageLockModeRead, PixelFormat32bppPARGB, &data) != Gdiplus::Ok) return;
        bar_->CopyFromMemory(nullptr, data.Scan0, data.Stride);
        image->UnlockBits(&data);
    }

    static D2D1_RECT_F ToF(const RECT& r) { return D2D1::RectF(float(r.left), float(r.top), float(r.right), float(r.bottom)); }

    void Original(const D2D1_RECT_F& r) { d2d_->DrawBitmap(shot_.Get(), r, 1.0f, D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR, &r); }

    ComPtr<ID2D1PathGeometry> Polyline(bool closed)
    {
        ComPtr<ID2D1PathGeometry> geometry;
        ComPtr<ID2D1GeometrySink> sink;
        if (FAILED(factory_->CreatePathGeometry(&geometry)) || FAILED(geometry->Open(&sink))) return nullptr;
        sink->BeginFigure(D2D1::Point2F(float(path_[0].x), float(path_[0].y)), D2D1_FIGURE_BEGIN_FILLED);
        for (size_t i = 1; i < path_.size(); i++) sink->AddLine(D2D1::Point2F(float(path_[i].x), float(path_[i].y)));
        sink->EndFigure(closed ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
        sink->Close();
        return geometry;
    }

    void OriginalInside(ID2D1Geometry* shape, const D2D1_RECT_F& r)
    {
        d2d_->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), shape), nullptr);
        Original(r);
        d2d_->PopLayer();
    }

    RECT Clip(RECT r) const
    {
        const RECT whole{ 0, 0, width_, height_ };
        RECT out{};
        IntersectRect(&out, &r, &whole);
        return out;
    }

    RECT Dragged() const { return Clip({ min(start_.x, end_.x), min(start_.y, end_.y), max(start_.x, end_.x), max(start_.y, end_.y) }); }

    RECT Lit() const
    {
        if (mode == Mode::Ventana) return hover_;
        if (mode == Mode::Rectangulo && dragging_) return Dragged();
        return {};
    }

    // un cuadro completo. fade: oscurecido 0..1; barY: altura de la barra; opacity: barra, borde y destello;
    // flash: zona elegida que destella al capturar
    bool Draw(double fade, double barY, double opacity, const RECT* flash = nullptr, ID2D1Geometry* flashShape = nullptr)
    {
        d2d_->BeginDraw();
        const D2D1_RECT_F whole = D2D1::RectF(0, 0, float(width_), float(height_));
        d2d_->Clear(D2D1::ColorF(0, 1.0f));
        // oscurecer en una sola pasada: la foto sobre negro con menos opacidad
        Original(whole);
        brush_->SetColor(D2D1::ColorF(0, float(150.0 / 255.0 * fade)));
        d2d_->FillRectangle(whole, brush_.Get());

        const RECT lit = Lit();
        brush_->SetColor(D2D1::ColorF(1, 1, 1, float(opacity)));
        if (!IsRectEmpty(&lit))
        {
            Original(ToF(lit));
            d2d_->DrawRectangle(ToF(lit), brush_.Get(), 2);
        }
        else if (mode == Mode::Libre && dragging_ && path_.size() > 1)
        {
            if (path_.size() > 2)
                if (auto inside = Polyline(true)) OriginalInside(inside.Get(), whole);
            if (auto line = Polyline(false)) d2d_->DrawGeometry(line.Get(), brush_.Get(), 2);
        }

        if (flash)
        {
            const D2D1_RECT_F r = ToF(*flash);
            brush_->SetColor(D2D1::ColorF(170 / 255.0f, 165 / 255.0f, 235 / 255.0f, float(80 / 255.0 * opacity)));
            if (flashShape) { OriginalInside(flashShape, r); d2d_->FillGeometry(flashShape, brush_.Get()); }
            else { Original(r); d2d_->FillRectangle(r, brush_.Get()); }
        }

        // al empezar a arrastrar la barra se va hacia arriba acelerando, como la de Windows (150 ms)
        const bool leaving = BarLeaving();
        if (barVisible_ || leaving)
        {
            const double gone = leaving ? Since(barLeft_) / 150.0 : 0;
            const float x = float(barX_), y = float(barY - gone * gone * SlideDistance());
            const float alpha = float(leaving ? 1 - gone / 2 : opacity);   // al irse no sigue el desvanecido
            d2d_->DrawBitmap(shadow_.Get(), D2D1::RectF(x - ShadowPad, y - ShadowPad + ShadowDrop,
                                                        x + BarW + ShadowPad, y + BarH + ShadowPad + ShadowDrop), alpha);
            d2d_->DrawBitmap(bar_.Get(), D2D1::RectF(x, y, x + BarW, y + BarH), alpha);
        }
        if (FAILED(d2d_->EndDraw())) return false;
        return SUCCEEDED(chain_->Present(1, 0));   // un cuadro por refresco del monitor
    }


    void Redraw() { if (!done_) Draw(1, barTop_, 1); }

    bool BarLeaving() const { return !barVisible_ && Since(barLeft_) < 150.0; }

    double SlideDistance() const { return BarH + barTop_ - monitor_.top + ShadowPad + ShadowDrop; }

    // la barra baja frenando y el oscurecido aparece de a poco (333 ms)
    void Entrance()
    {
        const auto clock = Clock::now();
        int frames = 0;
        double t;
        do
        {
            t = min(1.0, Since(clock) / 333.0);
            const double eased = 1 - std::pow(1 - t, 3);
            if (!Draw(t, barTop_ - (1 - eased) * SlideDistance(), 1)) break;
            frames++;
        } while (t < 1);
        if (testing) std::printf("entrada: %d cuadros en %.0f ms\n", frames, Since(clock));
    }

    void FadeOut(const RECT* flash, ID2D1Geometry* shape)
    {
        const auto clock = Clock::now();
        int frames = 0;
        double t;
        // con los botones o una ventana la barra sigue a la vista: se va igual que al arrastrar
        if (barVisible_) { barVisible_ = false; barLeft_ = clock; }
        bool leaving;
        do
        {
            // debajo esta la misma foto: quitar el oscurecido es lo mismo que desvanecer la capa
            t = min(1.0, Since(clock) / 125.0);
            leaving = BarLeaving();   // antes de dibujar, para que el ultimo cuadro salga sin ella
            if (!Draw(1 - t, barTop_, 1 - t, flash, shape)) break;
            frames++;
        } while (t < 1 || leaving);
        if (testing) std::printf("salida: %d cuadros en %.0f ms\n", frames, Since(clock));
    }

    // la X, Esc o clic derecho: la barra sube acelerando y todo se desvanece (200 ms)
    void Cancel()
    {
        if (done_) return;
        ReleaseCapture();
        const auto clock = Clock::now();
        double t;
        do
        {
            t = min(1.0, Since(clock) / 200.0);
            if (!Draw(1 - t, barTop_ - t * t * SlideDistance(), 1 - t)) break;
        } while (t < 1);
        done_ = true;
    }

    void Finish(const RECT& chosen)
    {
        area = chosen;
        const int w = chosen.right - chosen.left, h = chosen.bottom - chosen.top;
        result = std::make_unique<Gdiplus::Bitmap>(w, h, PixelFormat24bppRGB);
        {
            Gdiplus::Bitmap source(width_, height_, width_ * 4, PixelFormat32bppRGB, reinterpret_cast<BYTE*>(const_cast<uint32_t*>(pixels_)));
            Gdiplus::Graphics g(result.get());
            g.DrawImage(&source, Gdiplus::Rect(0, 0, w, h), chosen.left, chosen.top, w, h, Gdiplus::UnitPixel);
        }
        // sin destello en "pantalla completa" y "las 2": aclararia el monitor entero de golpe
        const bool whole = EqualRect(&chosen, &monitor_) || (w == width_ && h == height_);
        FadeOut(whole ? nullptr : &chosen, nullptr);
        done_ = true;
    }

    void FinishFreeform()
    {
        std::vector<Gdiplus::Point> points;
        for (const POINT& p : path_) points.emplace_back(p.x, p.y);
        Gdiplus::GraphicsPath shape;
        shape.AddPolygon(points.data(), int(points.size()));
        Gdiplus::RectF bounds;
        shape.GetBounds(&bounds);
        const RECT chosen = Clip({ std::lround(bounds.X), std::lround(bounds.Y),
                                   std::lround(bounds.X + bounds.Width), std::lround(bounds.Y + bounds.Height) });
        const int w = chosen.right - chosen.left, h = chosen.bottom - chosen.top;
        if (w < 5 || h < 5) return;
        area = chosen;
        result = std::make_unique<Gdiplus::Bitmap>(w, h, PixelFormat32bppARGB);
        {
            Gdiplus::Bitmap source(width_, height_, width_ * 4, PixelFormat32bppRGB, reinterpret_cast<BYTE*>(const_cast<uint32_t*>(pixels_)));
            Gdiplus::Graphics g(result.get());
            g.Clear(Gdiplus::Color(0x00000000));   // fuera de la forma queda transparente
            g.TranslateTransform(float(-chosen.left), float(-chosen.top));
            // SetClip corta a pixel entero (borde escalonado): se rellena la forma con suavizado, como Windows
            Gdiplus::TextureBrush brush(&source);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
            g.FillPath(&brush, &shape);
        }
        const auto geometry = Polyline(true);
        FadeOut(&chosen, geometry.Get());
        done_ = true;
    }

    int ButtonAt(POINT p) const
    {
        if (!barVisible_) return -1;
        const POINT local{ p.x - barX_, p.y - barTop_ };
        for (int i = 0; i < ButtonCount; i++)
            if (PtInRect(&Buttons[i], local)) return i;
        return -1;
    }

    bool OverBar(POINT p) const { return barVisible_ && p.x >= barX_ && p.x < barX_ + BarW && p.y >= barTop_ && p.y < barTop_ + BarH; }

    void CreateTips()
    {
        tips_ = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP, 0, 0, 0, 0, window_, nullptr, instance, nullptr);
        if (!tips_) return;
        for (int i = 0; i < ButtonCount; i++)
        {
            TOOLINFOW info{ sizeof(TOOLINFOW) };
            info.uFlags = TTF_SUBCLASS;
            info.hwnd = window_;
            info.uId = i;
            info.rect = Buttons[i];
            OffsetRect(&info.rect, barX_, barTop_);
            info.lpszText = const_cast<wchar_t*>(Names[i]);
            SendMessageW(tips_, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&info));
        }
    }

    void Press(int button)
    {
        if (button == 5) Cancel();
        else if (button == 4) Finish({ 0, 0, width_, height_ });
        else if (button == 3) Finish(monitor_);
        else
        {
            mode = button == 0 ? Mode::Rectangulo : button == 1 ? Mode::Libre : Mode::Ventana;
            hover_ = {};
            UpdateBar();
            Redraw();
        }
    }

    RECT WindowAt(POINT p) const
    {
        for (const RECT& w : windows_)
            if (PtInRect(&w, p)) return Clip(w);
        return {};
    }

    LRESULT Handle(HWND window, UINT message, WPARAM wp, LPARAM lp)
    {
        const POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        switch (message)
        {
        case WM_PAINT:
        {
            ValidateRect(window, nullptr);
            // mientras la barra se va se pide otro cuadro; el raton tiene prioridad sobre WM_PAINT
            const bool leaving = BarLeaving();
            Redraw();
            if (leaving) InvalidateRect(window, nullptr, FALSE);
            return 0;
        }
        case WM_SETCURSOR:
        {
            POINT cursor;
            GetCursorPos(&cursor);
            ScreenToClient(window, &cursor);
            SetCursor(LoadCursorW(nullptr, OverBar(cursor) ? IDC_ARROW : IDC_CROSS));
            return TRUE;
        }
        case WM_KEYDOWN: if (wp == VK_ESCAPE) Cancel(); return 0;
        case WM_CLOSE: Cancel(); return 0;
        case WM_RBUTTONDOWN:
        case WM_MBUTTONDOWN: Cancel(); return 0;
        case WM_LBUTTONDOWN:
            if (done_) return 0;
            if (OverBar(p)) { pressed_ = ButtonAt(p); SetCapture(window); return 0; }
            if (mode == Mode::Ventana)
            {
                const RECT w = WindowAt(p);
                if (!IsRectEmpty(&w)) { hover_ = w; Finish(w); }
                return 0;
            }
            start_ = end_ = p;
            path_.assign(1, p);
            dragging_ = true;
            barVisible_ = false;
            barLeft_ = Clock::now();
            SetCapture(window);
            InvalidateRect(window, nullptr, FALSE);
            return 0;
        case WM_MOUSEMOVE:
        {
            if (done_) return 0;
            const int over = dragging_ ? -1 : ButtonAt(p);
            if (over != over_) { over_ = over; UpdateBar(); InvalidateRect(window, nullptr, FALSE); }
            if (mode == Mode::Ventana)
            {
                const RECT w = OverBar(p) ? RECT{} : WindowAt(p);
                if (!EqualRect(&w, &hover_)) { hover_ = w; InvalidateRect(window, nullptr, FALSE); }
            }
            else if (dragging_)
            {
                end_ = p;
                if (mode == Mode::Libre) path_.push_back(p);
                InvalidateRect(window, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONUP:
        {
            if (done_) return 0;
            if (pressed_ >= 0)
            {
                const int button = pressed_;
                pressed_ = -1;
                ReleaseCapture();
                if (ButtonAt(p) == button) Press(button);
                return 0;
            }
            if (!dragging_) { ReleaseCapture(); return 0; }
            dragging_ = false;
            end_ = p;
            ReleaseCapture();
            if (mode == Mode::Libre) { if (path_.size() > 2) FinishFreeform(); }
            else
            {
                const RECT chosen = Dragged();
                if (chosen.right - chosen.left >= 5 && chosen.bottom - chosen.top >= 5) Finish(chosen);
            }
            if (!result) { barVisible_ = true; InvalidateRect(window, nullptr, FALSE); }
            return 0;
        }
        }
        return DefWindowProcW(window, message, wp, lp);
    }
};

// ---------------------------------------------------------------- editor

struct Stroke
{
    int tool;   // 0 lapiz, 1 resaltador, 2 flecha, 3 rectangulo, 4 circulo
    Gdiplus::Color color;
    std::vector<Gdiplus::Point> points;

    // Muestreo uniforme y filtro local. Los giros pronunciados conservan su forma.
    static std::vector<Gdiplus::PointF> Smooth(const std::vector<Gdiplus::Point>& input)
    {
        using Gdiplus::PointF;
        std::vector<PointF> samples;
        if (input.empty()) return samples;
        samples.emplace_back(float(input.front().X), float(input.front().Y));
        constexpr double spacing = 2.0;
        double next = spacing;
        for (size_t i = 1; i < input.size(); ++i) {
            const double ax = input[i-1].X, ay = input[i-1].Y;
            const double dx = double(input[i].X) - ax, dy = double(input[i].Y) - ay;
            const double length = std::hypot(dx, dy);
            if (length < 0.0001) continue;
            while (next <= length) {
                samples.emplace_back(float(ax + dx * next / length), float(ay + dy * next / length));
                next += spacing;
            }
            next -= length;
        }
        const PointF last(float(input.back().X), float(input.back().Y));
        if (std::hypot(samples.back().X-last.X, samples.back().Y-last.Y) > 0.01f) samples.push_back(last);
        if (samples.size() < 5) return samples;
        std::vector<PointF> filtered = samples;
        for (size_t i = 2; i + 2 < samples.size(); ++i) {
            const float ax = samples[i].X - samples[i-2].X, ay = samples[i].Y - samples[i-2].Y;
            const float bx = samples[i+2].X - samples[i].X, by = samples[i+2].Y - samples[i].Y;
            const double lengths = std::hypot(ax, ay) * std::hypot(bx, by);
            const bool corner = lengths > 0.01 && (ax*bx + ay*by) < 0.5 * lengths;
            if (corner) continue;
            filtered[i].X = (samples[i-2].X + 4*samples[i-1].X + 6*samples[i].X + 4*samples[i+1].X + samples[i+2].X) / 16;
            filtered[i].Y = (samples[i-2].Y + 4*samples[i-1].Y + 6*samples[i].Y + 4*samples[i+1].Y + samples[i+2].Y) / 16;
        }
        return filtered;
    }

    void Draw(Gdiplus::Graphics& g) const
    {
        using namespace Gdiplus;
        if (points.size() < 2) return;
        const bool marker = tool == 1;
        Pen pen(marker ? Color(100, color.GetR(), color.GetG(), color.GetB()) : color, marker ? 22.0f : 4.0f);
        pen.SetStartCap(LineCapRound);
        pen.SetEndCap(LineCapRound);
        pen.SetLineJoin(LineJoinRound);
        const Point a = points.front(), b = points.back();
        const Rect box(min(a.X, b.X), min(a.Y, b.Y), std::abs(a.X - b.X), std::abs(a.Y - b.Y));
        if (tool == 2)
        {
            AdjustableArrowCap head(4, 5);
            pen.SetCustomEndCap(&head);
            g.DrawLine(&pen, a, b);
        }
        else if (tool == 3) g.DrawRectangle(&pen, box);
        else if (tool == 4) g.DrawEllipse(&pen, box);
        else {
            const auto smooth = Smooth(points);
            if (smooth.size() >= 3) g.DrawCurve(&pen, smooth.data(), int(smooth.size()), 0.45f);
            else if (smooth.size() == 2) g.DrawLine(&pen, smooth[0], smooth[1]);
        }
    }
};

class Editor
{
public:
    static void Open(Picture picture, std::wstring file)
    {
        auto* editor = new Editor(std::move(picture), std::move(file));   // se libera en WM_NCDESTROY
        const int w = 1100, h = 750;
        HWND window = CreateWindowExW(0, L"CapturaEditor", L"Editar captura", WS_OVERLAPPEDWINDOW,
                                      (GetSystemMetrics(SM_CXSCREEN) - w) / 2, (GetSystemMetrics(SM_CYSCREEN) - h) / 2, w, h,
                                      nullptr, nullptr, instance, editor);
        if (!window) { delete editor; return; }
        ShowWindow(window, SW_SHOW);
        SetForegroundWindow(window);
    }

    static LRESULT CALLBACK Proc(HWND window, UINT message, WPARAM wp, LPARAM lp)
    {
        if (message == WM_NCCREATE)
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
        auto* self = reinterpret_cast<Editor*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (!self) return DefWindowProcW(window, message, wp, lp);
        if (message == WM_NCDESTROY)
        {
            SetWindowLongPtrW(window, GWLP_USERDATA, 0);
            delete self;
            return 0;
        }
        return self->Handle(window, message, wp, lp);
    }

private:
    static constexpr int Top = 30, ItemCount = 12;
    Picture image_;
    Picture canvas_;
    bool canvasDirty_ = true;
    std::wstring file_;
    std::vector<Stroke> strokes_;
    Stroke current_{};
    bool drawing_ = false;
    DWORD lastMotion_ = 0;
    int tool_ = 0, color_ = 0;

    Editor(Picture picture, std::wstring file) : image_(std::move(picture)), file_(std::move(file)) {}

    static Gdiplus::Color Palette(int i)
    {
        static const Gdiplus::ARGB values[] = { 0xFFFF0000, 0xFFFFFF00, 0xFF32CD32, 0xFF1E90FF, 0xFF000000 };   // rojo, amarillo, lima, azul, negro
        return Gdiplus::Color(values[i]);
    }

    // 0..4 herramientas, 5..9 colores, 10 deshacer, 11 listo
    static Gdiplus::Rect Item(int i)
    {
        static const int x[ItemCount] = { 4, 54, 134, 184, 264, 342, 368, 394, 420, 446, 484, 554 };
        static const int w[ItemCount] = { 48, 78, 48, 78, 58, 24, 24, 24, 24, 24, 68, 92 };
        return Gdiplus::Rect(x[i], 3, w[i], 24);
    }

    float Zoom(const RECT& client) const
    {
        const float w = float(client.right), h = float(max<LONG>(1, client.bottom - Top));
        return max(0.01f, min(1.0f, min(w / image_->GetWidth(), h / image_->GetHeight())));
    }

    Gdiplus::PointF Origin(const RECT& client) const
    {
        const float z = Zoom(client);
        // Evitar que una imagen al 100 % quede entre dos pixeles de pantalla.
        return { std::round((client.right - image_->GetWidth() * z) / 2),
                 std::round(Top + (client.bottom - Top - image_->GetHeight() * z) / 2) };
    }

    Gdiplus::Point ToImage(HWND window, LPARAM lp) const
    {
        RECT client;
        GetClientRect(window, &client);
        const float z = Zoom(client);
        const auto o = Origin(client);
        return { int((GET_X_LPARAM(lp) - o.X) / z), int((GET_Y_LPARAM(lp) - o.Y) / z) };
    }

    void AppendShape(HWND window, LPARAM lp)
    {
        const auto p = ToImage(window, lp);
        if (current_.points.size() == 1) current_.points.push_back(p);
        else current_.points.back() = p;
    }

    // Recupera muestras que Windows agrupo antes de entregar WM_MOUSEMOVE.
    void AppendMotion(HWND window, LPARAM lp)
    {
        const DWORD now = static_cast<DWORD>(GetMessageTime());
        POINT screen{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ClientToScreen(window, &screen);
        MOUSEMOVEPOINT query{};
        query.x = screen.x; query.y = screen.y; query.time = now;
        MOUSEMOVEPOINT history[64]{};
        const int count = GetMouseMovePointsEx(sizeof(query), &query, history, 64, GMMP_USE_DISPLAY_POINTS);
        for (int i = count - 1; i >= 0; --i)
        {
            const auto& sample = history[i];
            if (static_cast<LONG>(sample.time - lastMotion_) <= 0 || static_cast<LONG>(now - sample.time) < 0) continue;
            POINT p{ sample.x, sample.y };
            if (p.x >= 32768) p.x -= 65536;
            if (p.y >= 32768) p.y -= 65536;
            ScreenToClient(window, &p);
            const auto point = ToImage(window, MAKELPARAM(p.x, p.y));
            if (point.X != current_.points.back().X || point.Y != current_.points.back().Y) current_.points.push_back(point);
            lastMotion_ = sample.time;
        }
        const auto point = ToImage(window, lp);
        if (point.X != current_.points.back().X || point.Y != current_.points.back().Y) current_.points.push_back(point);
        lastMotion_ = now;
    }

    // Reutiliza la imagen y los trazos terminados; solo compone el area invalidada.
    void Paint(HWND window)
    {
        using namespace Gdiplus;
        PAINTSTRUCT paint;
        HDC screen = BeginPaint(window, &paint);
        RECT client; GetClientRect(window, &client);
        const int w = client.right, h = client.bottom;
        if (w > 0 && h > Top) {
            if (!canvas_ || canvas_->GetWidth() != UINT(w) || canvas_->GetHeight() != UINT(h)) {
                canvas_ = std::make_unique<Bitmap>(w, h, PixelFormat32bppPARGB);
                canvasDirty_ = true;
            }
            const auto origin = Origin(client);
            const float zoom = Zoom(client);
            auto transform = [&](Graphics& g, int x, int y) {
                g.TranslateTransform(origin.X - x, origin.Y - y);
                g.ScaleTransform(zoom, zoom);
                g.SetSmoothingMode(SmoothingModeAntiAlias);
            };
            if (canvasDirty_) {
                Graphics g(canvas_.get());
                g.Clear(Color(32, 32, 32));
                GraphicsState saved = g.Save();
                transform(g, 0, 0);
                const int iw = int(image_->GetWidth()), ih = int(image_->GetHeight());
                g.SetInterpolationMode(zoom == 1 ? InterpolationModeNearestNeighbor : InterpolationModeHighQualityBicubic);
                g.SetPixelOffsetMode(PixelOffsetModeHalf);
                g.DrawImage(image_.get(), Rect(0, 0, iw, ih), 0, 0, iw, ih, UnitPixel);
                for (const Stroke& stroke : strokes_) stroke.Draw(g);
                g.Restore(saved);
                PaintToolbar(g, w);
                canvasDirty_ = false;
            }
            RECT dirty = paint.rcPaint;
            if (dirty.right > dirty.left && dirty.bottom > dirty.top) {
                const int x = dirty.left, y = dirty.top, dw = dirty.right - x, dh = dirty.bottom - y;
                Graphics output(screen);
                output.SetInterpolationMode(InterpolationModeNearestNeighbor);
                output.SetPixelOffsetMode(PixelOffsetModeHalf);
                if (!drawing_) {
                    output.DrawImage(canvas_.get(), Rect(x, y, dw, dh), x, y, dw, dh, UnitPixel);
                } else {
                    Bitmap patch(dw, dh, PixelFormat32bppPARGB);
                    {
                        Graphics g(&patch);
                        g.SetInterpolationMode(InterpolationModeNearestNeighbor);
                        g.SetPixelOffsetMode(PixelOffsetModeHalf);
                        g.DrawImage(canvas_.get(), Rect(0, 0, dw, dh), x, y, dw, dh, UnitPixel);
                        transform(g, x, y);
                        current_.Draw(g);
                    }
                    output.DrawImage(&patch, Rect(x, y, dw, dh), 0, 0, dw, dh, UnitPixel);
                }
            }
        }
        EndPaint(window, &paint);
    }

    RECT StrokeDamage(HWND window, size_t from = static_cast<size_t>(-1)) const
    {
        RECT client{}; GetClientRect(window, &client);
        if (current_.points.empty()) return {};
        const auto o = Origin(client); const float z = Zoom(client);
        const auto& pts = current_.points;
        size_t first = current_.tool <= 1 && pts.size() > 4 ? pts.size() - 4 : 0;
        if (current_.tool <= 1 && from < first) first = from;
        int l = pts[first].X, r = l, t = pts[first].Y, b = t;
        auto include = [&](const Gdiplus::Point& p) { l = min(l, p.X); r = max(r, p.X); t = min(t, p.Y); b = max(b, p.Y); };
        if (current_.tool <= 1) { for (size_t i = first; i < pts.size(); ++i) include(pts[i]); }
        else { include(pts.front()); include(pts.back()); }
        const int pad = 40;
        RECT area{ int(std::floor(o.X + l*z)) - pad, int(std::floor(o.Y + t*z)) - pad,
                   int(std::ceil(o.X + r*z)) + pad, int(std::ceil(o.Y + b*z)) + pad };
        RECT clipped{}; IntersectRect(&clipped, &area, &client); return clipped;
    }

    void PaintToolbar(Gdiplus::Graphics& g, int width) const
    {
        using namespace Gdiplus;
        static const wchar_t* const labels[ItemCount] = { L"Lápiz", L"Resaltador", L"Flecha", L"Rectángulo", L"Círculo",
                                                          L"", L"", L"", L"", L"", L"Deshacer", L"Listo (copiar)" };
        SolidBrush back(Color(240, 240, 240)), text(Color(0, 0, 0)), marked(Color(179, 215, 243));
        g.FillRectangle(&back, 0, 0, width, Top);
        Font font(L"Segoe UI", 12.0f, FontStyleRegular, UnitPixel);
        StringFormat center;
        center.SetAlignment(StringAlignmentCenter);
        center.SetLineAlignment(StringAlignmentCenter);
        for (int i = 0; i < ItemCount; i++)
        {
            const Rect r = Item(i);
            if ((i < 5 && i == tool_) || (i >= 5 && i < 10 && i - 5 == color_)) g.FillRectangle(&marked, r);
            if (i >= 5 && i < 10)
            {
                SolidBrush swatch(Palette(i - 5));
                g.FillRectangle(&swatch, r.X + 5, r.Y + 5, 14, 14);
            }
            else g.DrawString(labels[i], -1, &font, RectF(float(r.X), float(r.Y), float(r.Width), float(r.Height)), &center, &text);
        }
    }

    void Undo(HWND window)
    {
        if (strokes_.empty()) return;
        strokes_.pop_back();
        canvasDirty_ = true;
        InvalidateRect(window, nullptr, FALSE);
    }

    void Done(HWND window)
    {
        // Clonar conserva los pixeles y la transparencia originales sin volver a rasterizarlos.
        Picture result(image_->Clone(0, 0, int(image_->GetWidth()), int(image_->GetHeight()), image_->GetPixelFormat()));
        if (!result || result->GetLastStatus() != Gdiplus::Ok) {
            MessageBoxW(window, L"No se pudo preparar la imagen.", L"Captura", MB_ICONERROR);
            return;
        }
        {
            Gdiplus::Graphics g(result.get());
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            for (const Stroke& s : strokes_) s.Draw(g);
        }
        if ((!file_.empty() && !SavePng(*result, file_)) || !CopyToClipboard(*result, file_))
        {
            MessageBoxW(window, L"No se pudo copiar o guardar.", L"Captura", MB_ICONERROR);
            return;
        }
        DestroyWindow(window);
    }

    LRESULT Handle(HWND window, UINT message, WPARAM wp, LPARAM lp)
    {
        switch (message)
        {
        case WM_PAINT: Paint(window); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_SIZE: canvasDirty_ = true; InvalidateRect(window, nullptr, FALSE); return 0;
        case WM_SETCURSOR:
        {
            if (LOWORD(lp) != HTCLIENT) break;
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(window, &p);
            SetCursor(LoadCursorW(nullptr, p.y < Top ? IDC_ARROW : IDC_CROSS));
            return TRUE;
        }
        case WM_LBUTTONDOWN:
        {
            const int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            if (y < Top)
            {
                for (int i = 0; i < ItemCount; i++)
                {
                    if (!Item(i).Contains(x, y)) continue;
                    if (i < 5) tool_ = i;
                    else if (i < 10) color_ = i - 5;
                    else if (i == 10) Undo(window);
                    else { Done(window); return 0; }
                    canvasDirty_ = true;
                    InvalidateRect(window, nullptr, FALSE);
                }
                return 0;
            }
            current_ = { tool_, Palette(color_), { ToImage(window, lp) } };
            drawing_ = true;
            lastMotion_ = static_cast<DWORD>(GetMessageTime());
            SetCapture(window);
            return 0;
        }
        case WM_MOUSEMOVE:
            if (drawing_) {
                RECT before = StrokeDamage(window);
                const size_t previous = current_.points.size();
                if (tool_ <= 1) AppendMotion(window, lp);
                else AppendShape(window, lp);
                RECT after = StrokeDamage(window, previous > 3 ? previous - 3 : 0), dirty{};
                UnionRect(&dirty, &before, &after);
                InvalidateRect(window, &dirty, FALSE);
            }
            return 0;
        case WM_LBUTTONUP:
            if (drawing_)
            {
                if (tool_ <= 1) AppendMotion(window, lp);
                else AppendShape(window, lp);
                drawing_ = false;
                ReleaseCapture();
                if (current_.points.size() > 1) strokes_.push_back(current_);
                canvasDirty_ = true;
                InvalidateRect(window, nullptr, FALSE);
            }
            return 0;
        case WM_KEYDOWN:
            if (GetKeyState(VK_CONTROL) < 0 && wp == 'Z') Undo(window);
            else if (GetKeyState(VK_CONTROL) < 0 && wp == 'C') Done(window);
            return 0;
        }
        return DefWindowProcW(window, message, wp, lp);
    }
};

// ---------------------------------------------------------------- aviso con miniatura

static HWND toastWindow;
static Picture toastPicture;
static std::wstring toastFile;

static LRESULT CALLBACK ToastProc(HWND window, UINT message, WPARAM wp, LPARAM lp)
{
    switch (message)
    {
    case WM_PAINT:
    {
        using namespace Gdiplus;
        PAINTSTRUCT paint;
        Graphics g(BeginPaint(window, &paint));
        g.Clear(Color(32, 32, 32));
        if (toastPicture)
        {
            const float w = float(toastPicture->GetWidth()), h = float(toastPicture->GetHeight());
            const float zoom = min(304 / w, 170 / h);
            g.DrawImage(toastPicture.get(), RectF(8 + (304 - w * zoom) / 2, 8 + (170 - h * zoom) / 2, w * zoom, h * zoom));
        }
        Font font(L"Microsoft Sans Serif", 11.0f, FontStyleRegular, UnitPixel);
        SolidBrush white(Color(255, 255, 255));
        StringFormat center;
        center.SetAlignment(StringAlignmentCenter);
        center.SetLineAlignment(StringAlignmentCenter);
        g.DrawString(L"Copiada. Clic para editar", -1, &font, RectF(8, 180, 304, 26), &center, &white);
        EndPaint(window, &paint);
        return 0;
    }
    case WM_SETCURSOR: SetCursor(LoadCursorW(nullptr, IDC_HAND)); return TRUE;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_TIMER: DestroyWindow(window); return 0;
    case WM_LBUTTONUP:
    {
        Picture picture = std::move(toastPicture);   // el editor pasa a ser dueno de la imagen
        const std::wstring file = toastFile;
        DestroyWindow(window);
        if (picture) Editor::Open(std::move(picture), file);
        return 0;
    }
    case WM_DESTROY: toastWindow = nullptr; toastPicture.reset(); return 0;
    }
    return DefWindowProcW(window, message, wp, lp);
}

static void ShowToast(Picture picture, std::wstring file, const RECT& work)
{
    toastPicture = std::move(picture);
    toastFile = std::move(file);
    toastWindow = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"CapturaAviso", L"", WS_POPUP,
                                  work.right - 336, work.bottom - 226, 320, 210, nullptr, nullptr, instance, nullptr);
    if (!toastWindow) return;
    ShowWindow(toastWindow, SW_SHOWNOACTIVATE);
    SetTimer(toastWindow, 1, 5000, nullptr);
}

// ---------------------------------------------------------------- captura

struct WindowList { RECT desk; std::vector<RECT> found; };

static BOOL CALLBACK AddWindow(HWND window, LPARAM lp)
{
    auto& list = *reinterpret_cast<WindowList*>(lp);
    if (!IsWindowVisible(window) || IsIconic(window)) return TRUE;
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) && cloaked) return TRUE;
    wchar_t name[64]{};
    GetClassNameW(window, name, 64);
    if (!wcscmp(name, L"Progman") || !wcscmp(name, L"WorkerW")) return TRUE;
    RECT bounds{}, area{};
    if (FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &bounds, sizeof bounds))) return TRUE;
    if (!IntersectRect(&area, &bounds, &list.desk) || area.right - area.left < 40 || area.bottom - area.top < 20) return TRUE;
    OffsetRect(&area, -list.desk.left, -list.desk.top);
    list.found.push_back(area);
    return TRUE;
}

static void Balloon(const wchar_t* text)
{
    NOTIFYICONDATAW data{ sizeof data };
    data.hWnd = mainWindow;
    data.uID = 1;
    data.uFlags = NIF_INFO;
    data.dwInfoFlags = NIIF_ERROR;
    wcscpy_s(data.szInfoTitle, L"No se pudo capturar");
    wcsncpy_s(data.szInfo, text, _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &data);
}

static void Grab()
{
    static bool busy = false;
    if (busy) return;
    busy = true;
    const auto started = Clock::now();
    const HWND previous = GetForegroundWindow();
    if (toastWindow) { DestroyWindow(toastWindow); DwmFlush(); DwmFlush(); }   // que el aviso no salga en la foto

    POINT cursor;
    GetCursorPos(&cursor);
    MONITORINFO info{ sizeof info };
    GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST), &info);
    const RECT desk{ GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
                     GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN),
                     GetSystemMetrics(SM_YVIRTUALSCREEN) + GetSystemMetrics(SM_CYVIRTUALSCREEN) };
    const int w = desk.right - desk.left, h = desk.bottom - desk.top;
    RECT local = info.rcMonitor;
    OffsetRect(&local, -desk.left, -desk.top);

    BITMAPINFO format{};
    format.bmiHeader = { sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB };
    void* bits = nullptr;
    HDC screen = GetDC(nullptr);
    HDC memory = CreateCompatibleDC(screen);
    HBITMAP bitmap = CreateDIBSection(screen, &format, DIB_RGB_COLORS, &bits, nullptr, 0);
    bool copied = false;
    if (memory && bitmap)
    {
        const HGDIOBJ old = SelectObject(memory, bitmap);
        copied = BitBlt(memory, 0, 0, w, h, screen, desk.left, desk.top, SRCCOPY);   // huecos en negro
        GdiFlush();
        SelectObject(memory, old);
    }
    if (memory) DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    if (testing) std::printf("copiar pantallas %.0f ms\n", Since(started));

    if (copied)
    {
        WindowList list{ desk, {} };
        EnumWindows(AddWindow, reinterpret_cast<LPARAM>(&list));
        Selector selector(static_cast<const uint32_t*>(bits), desk, local, std::move(list.found));
        if (selector.Run())
        {
            std::wstring file;
            const std::wstring folder = PicturesFolder();
            if (saveFiles && !testing && !folder.empty())
            {
                CreateDirectoryW(folder.c_str(), nullptr);
                SYSTEMTIME t;
                GetLocalTime(&t);
                wchar_t name[64];
                swprintf_s(name, L"\\Captura %04d-%02d-%02d %02d-%02d-%02d-%03d.png", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
                file = folder + name;
                if (!SavePng(*selector.result, file)) { Balloon(L"No se pudo guardar el archivo."); file.clear(); }
            }
            if (!CopyToClipboard(*selector.result, file)) Balloon(L"No se pudo copiar al portapapeles.");
            RECT chosen = selector.area;
            OffsetRect(&chosen, desk.left, desk.top);
            MONITORINFO where{ sizeof where };
            GetMonitorInfoW(MonitorFromRect(&chosen, MONITOR_DEFAULTTONEAREST), &where);
            ShowToast(std::move(selector.result), file, where.rcWork);
        }
    }
    else Balloon(L"Windows no dejo copiar la pantalla.");
    if (bitmap) DeleteObject(bitmap);
    SetForegroundWindow(previous);
    busy = false;
}

// ---------------------------------------------------------------- icono junto al reloj y arranque

constexpr UINT TrayMessage = WM_APP + 1;

static void AddTrayIcon()
{
    NOTIFYICONDATAW data{ sizeof data };
    data.hWnd = mainWindow;
    data.uID = 1;
    data.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
    data.uCallbackMessage = TrayMessage;
    data.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wcscpy_s(data.szTip, L"Captura: Win+Shift+S");
    Shell_NotifyIconW(NIM_ADD, &data);
}

static void TrayMenu()
{
    const std::wstring offFlag = home + L"\\sin-guardar";
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING | (saveFiles ? MF_CHECKED : 0u), 1, L"Guardar archivos");
    AppendMenuW(menu, MF_STRING, 2, L"Abrir carpeta");
    AppendMenuW(menu, MF_STRING, 3, L"Salir");
    POINT p;
    GetCursorPos(&p);
    SetForegroundWindow(mainWindow);
    const int choice = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, mainWindow, nullptr);
    DestroyMenu(menu);
    if (choice == 1)
    {
        saveFiles = !saveFiles;
        if (saveFiles) DeleteFileW(offFlag.c_str());
        else
        {
            const HANDLE file = CreateFileW(offFlag.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
        }
    }
    else if (choice == 2)
    {
        const std::wstring folder = PicturesFolder();
        CreateDirectoryW(folder.c_str(), nullptr);
        ShellExecuteW(nullptr, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
    else if (choice == 3) PostQuitMessage(0);
}

static LRESULT CALLBACK MainProc(HWND window, UINT message, WPARAM wp, LPARAM lp)
{
    static const UINT taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    if (message == WM_HOTKEY) { Grab(); return 0; }
    if (message == TrayMessage && (LOWORD(lp) == WM_RBUTTONUP || LOWORD(lp) == WM_CONTEXTMENU)) { TrayMenu(); return 0; }
    if (message == taskbarCreated) AddTrayIcon();   // el Explorador se reinicio
    return DefWindowProcW(window, message, wp, lp);
}

// El gancho solo intercepta Win+Shift+S. Se ejecuta en su propio hilo.
static HANDLE hookReady;
static LONG hookInstalled;
static LRESULT CALLBACK CaptureKeyHook(int code, WPARAM wp, LPARAM lp)
{
    static bool held = false;
    if (code == HC_ACTION) {
        const auto* key = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lp);
        if (key->vkCode == 'S' && !(key->flags & LLKHF_INJECTED)) {
            const bool down = wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN;
            if (!down && held) { held = false; return 1; }
            if (down) {
                const auto pressed = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
                if ((pressed(VK_LWIN) || pressed(VK_RWIN)) && pressed(VK_SHIFT) && !pressed(VK_CONTROL) && !pressed(VK_MENU)) {
                    if (!held) {
                        held = true;
                        EmptyKey();
                        PostMessageW(mainWindow, WM_HOTKEY, 1, 0);
                    }
                    return 1;
                }
            }
        }
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}
static DWORD WINAPI CaptureKeyThread(void*)
{
    MSG message;
    PeekMessageW(&message, nullptr, WM_USER, WM_USER, PM_NOREMOVE);
    HHOOK hook = SetWindowsHookExW(WH_KEYBOARD_LL, CaptureKeyHook, instance, 0);
    InterlockedExchange(&hookInstalled, hook ? 1 : 0);
    SetEvent(hookReady);
    if (!hook) return 1;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {}
    UnhookWindowsHookEx(hook);
    return 0;
}

static void Register(const wchar_t* name, WNDPROC proc, HCURSOR cursor)
{
    WNDCLASSEXW wc{ sizeof wc };
    wc.lpfnWndProc = proc;
    wc.hInstance = instance;
    wc.lpszClassName = name;
    wc.hCursor = cursor;
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    RegisterClassExW(&wc);
}

int WINAPI wWinMain(HINSTANCE current, HINSTANCE, PWSTR arguments, int)
{
    instance = current;
    testing = wcsstr(arguments, L"--probar") != nullptr;   // abre una vez y no guarda
    if (testing) setvbuf(stdout, nullptr, _IONBF, 0);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    wchar_t exe[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    home = exe;
    home.erase(home.find_last_of(L'\\'));
    saveFiles = GetFileAttributesW((home + L"\\sin-guardar").c_str()) == INVALID_FILE_ATTRIBUTES;

    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR gdiplus = 0;
    Gdiplus::GdiplusStartup(&gdiplus, &input, nullptr);
    InitCommonControls();
    Register(L"CapturaMain", MainProc, nullptr);
    Register(L"CapturaCapa", Selector::Proc, nullptr);
    Register(L"CapturaEditor", Editor::Proc, LoadCursorW(nullptr, IDC_ARROW));
    Register(L"CapturaAviso", ToastProc, nullptr);
    mainWindow = CreateWindowExW(WS_EX_TOOLWINDOW, L"CapturaMain", L"Captura", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, nullptr);

    // una sola copia abierta (la de prueba va aparte, para probar sin cerrar la del usuario)
    CreateMutexW(nullptr, FALSE, testing ? L"Local\\CapturaPrueba" : L"Local\\Captura");
    if (mainWindow && GetLastError() != ERROR_ALREADY_EXISTS)
    {
        AddTrayIcon();
        DWORD hookThreadId = 0;
        HANDLE hookThread = nullptr;
        bool fallback = false;
        if (!testing) {
            hookReady = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            if (hookReady) hookThread = CreateThread(nullptr, 0, CaptureKeyThread, nullptr, 0, &hookThreadId);
            if (hookThread) WaitForSingleObject(hookReady, 3000);
            if (!hookInstalled) {
                fallback = RegisterHotKey(mainWindow, 1, MOD_CONTROL | MOD_SHIFT | MOD_NOREPEAT, VK_F12) != 0;
                MessageBoxW(nullptr, fallback ? L"No se pudo activar Win+Shift+S. Usá Ctrl+Shift+F12." : L"No se pudo registrar ningún atajo.", L"Captura", MB_ICONWARNING);
            }
        }
        if (testing) PostMessageW(mainWindow, WM_HOTKEY, 1, 0);
        MSG message;
        while (GetMessageW(&message, nullptr, 0, 0) > 0)
        {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        NOTIFYICONDATAW data{ sizeof data };
        data.hWnd = mainWindow;
        data.uID = 1;
        Shell_NotifyIconW(NIM_DELETE, &data);
        if (fallback) UnregisterHotKey(mainWindow, 1);
        if (hookThread) {
            PostThreadMessageW(hookThreadId, WM_QUIT, 0, 0);
            WaitForSingleObject(hookThread, INFINITE);
            CloseHandle(hookThread);
        }
        if (hookReady) CloseHandle(hookReady);
    }
    else MessageBoxW(nullptr, L"La captura ya está abierta (icono junto al reloj).", L"Captura", MB_ICONINFORMATION);

    if (toastWindow) DestroyWindow(toastWindow);
    toastPicture.reset();
    Gdiplus::GdiplusShutdown(gdiplus);
    CoUninitialize();
    return 0;
}
