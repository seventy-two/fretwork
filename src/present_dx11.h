// The frame is drawn into a 10-bit texture, not straight to the window,
// then copied to it in one pass that dithers: so the faint glows and
// shadows the app draws, layer on layer, blend at four times the window's
// precision and come out with no bands. Dithering in each shape's own
// shader can't do this: under a few per cent of opacity the noise it may
// add before blending is too small to hide an 8-bit step.
#pragma once

#include <d3d11.h>
#include <d3dcompiler.h>

namespace fw {

class Present {
public:
    // Begin is the target to draw the frame into: the 10-bit texture,
    // or, if that couldn't be made, the window's own.
    ID3D11RenderTargetView* Begin(ID3D11Device* device, ID3D11RenderTargetView* window, int w, int h) {
        if (failed_ || w <= 0 || h <= 0) return window;
        if (!vs_ && !makeShaders(device)) return fail(window);
        if (w != w_ || h != h_) {
            releaseTexture();
            D3D11_TEXTURE2D_DESC d{};
            d.Width = UINT(w), d.Height = UINT(h), d.MipLevels = 1, d.ArraySize = 1;
            d.Format = DXGI_FORMAT_R10G10B10A2_UNORM;
            d.SampleDesc.Count = 1;
            d.Usage = D3D11_USAGE_DEFAULT;
            d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
            if (FAILED(device->CreateTexture2D(&d, nullptr, &tex_)) ||
                FAILED(device->CreateRenderTargetView(tex_, nullptr, &rtv_)) ||
                FAILED(device->CreateShaderResourceView(tex_, nullptr, &srv_)))
                return fail(window);
            w_ = w, h_ = h;
        }
        return rtv_;
    }

    // End copies the frame to the window, dithered (nothing if Begin
    // gave the window itself).
    void End(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* window) {
        if (failed_ || !srv_) return;
        ctx->OMSetRenderTargets(1, &window, nullptr);
        D3D11_VIEWPORT vp{0, 0, float(w_), float(h_), 0, 1};
        ctx->RSSetViewports(1, &vp);
        ctx->RSSetState(nullptr);
        ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
        ctx->OMSetDepthStencilState(nullptr, 0);
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(vs_, nullptr, 0);
        ctx->GSSetShader(nullptr, nullptr, 0);
        ctx->PSSetShader(ps_, nullptr, 0);
        ctx->PSSetShaderResources(0, 1, &srv_);
        ctx->Draw(3, 0);
        // Not bound as an input when it's drawn into next frame.
        ID3D11ShaderResourceView* none = nullptr;
        ctx->PSSetShaderResources(0, 1, &none);
    }

    void Release() {
        releaseTexture();
        if (vs_) vs_->Release();
        if (ps_) ps_->Release();
        vs_ = nullptr, ps_ = nullptr;
    }

private:
    ID3D11RenderTargetView* fail(ID3D11RenderTargetView* window) {
        Release();
        failed_ = true;
        return window;
    }

    void releaseTexture() {
        if (srv_) srv_->Release();
        if (rtv_) rtv_->Release();
        if (tex_) tex_->Release();
        srv_ = nullptr, rtv_ = nullptr, tex_ = nullptr;
        w_ = h_ = 0;
    }

    bool makeShaders(ID3D11Device* device) {
        // One triangle over the whole window; each pixel is the texture's,
        // plus triangular noise of up to one 8-bit step either way (two
        // interleaved gradient noises), fixed to the pixel so it doesn't
        // crawl.
        static const char* vs =
            "float4 main(uint id : SV_VertexID) : SV_POSITION {\n"
            "    float2 p = float2((id << 1) & 2, id & 2);\n"
            "    return float4(p * float2(2, -2) + float2(-1, 1), 0, 1);\n"
            "}\n";
        static const char* ps =
            "Texture2D frame : register(t0);\n"
            "float ign(float2 p) { return frac(52.9829189 * frac(dot(p, float2(0.06711056, 0.00583715)))); }\n"
            "float4 main(float4 pos : SV_POSITION) : SV_Target {\n"
            "    float2 p = floor(pos.xy);\n"
            "    float3 c = frame.Load(int3(p, 0)).rgb;\n"
            "    float n = ign(p) + ign(p.yx + float2(17.0, 59.0)) - 1.0;\n"
            "    return float4(c + n / 255.0, 1);\n"
            "}\n";
        ID3DBlob *vb = nullptr, *pb = nullptr;
        bool ok = SUCCEEDED(D3DCompile(vs, strlen(vs), nullptr, nullptr, nullptr, "main", "vs_4_0", 0, 0, &vb, nullptr)) &&
                  SUCCEEDED(D3DCompile(ps, strlen(ps), nullptr, nullptr, nullptr, "main", "ps_4_0", 0, 0, &pb, nullptr)) &&
                  SUCCEEDED(device->CreateVertexShader(vb->GetBufferPointer(), vb->GetBufferSize(), nullptr, &vs_)) &&
                  SUCCEEDED(device->CreatePixelShader(pb->GetBufferPointer(), pb->GetBufferSize(), nullptr, &ps_));
        if (vb) vb->Release();
        if (pb) pb->Release();
        return ok;
    }

    ID3D11Texture2D* tex_ = nullptr;
    ID3D11RenderTargetView* rtv_ = nullptr;
    ID3D11ShaderResourceView* srv_ = nullptr;
    ID3D11VertexShader* vs_ = nullptr;
    ID3D11PixelShader* ps_ = nullptr;
    int w_ = 0, h_ = 0;
    bool failed_ = false;
};

}  // namespace fw
