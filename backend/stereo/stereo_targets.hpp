#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
// Independent D3D11 VR render-resource ownership. No OpenXR/game globals.
#include <d3d11.h>
#include <array>
#include <cstdint>
#include <utility>

namespace vr_dx11 {

template<class T> class ComPtr {
    T* pointer_ = nullptr;
public:
    ComPtr() = default;
    ~ComPtr() { reset(); }
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;
    ComPtr(ComPtr&& other) noexcept : pointer_(std::exchange(other.pointer_, nullptr)) {}
    ComPtr& operator=(ComPtr&& other) noexcept {
        if (this != &other) { reset(); pointer_ = std::exchange(other.pointer_, nullptr); }
        return *this;
    }
    void reset() { if (pointer_) pointer_->Release(); pointer_ = nullptr; }
    void retain(T* value) { if (value) value->AddRef(); reset(); pointer_ = value; }
    T* get() const { return pointer_; }
    T** put() { reset(); return &pointer_; }
    T* operator->() const { return pointer_; }
    explicit operator bool() const { return pointer_ != nullptr; }
};

enum class EyeIndex : unsigned { Left = 0, Right = 1 };
enum class TargetKind : unsigned { Left, Right, Hud };
enum class ObjectKind : unsigned { RenderTexture, RenderView, DepthTexture, DepthView, PublishedTexture, PublishedView };
struct TargetSpec {
    UINT width = 0, height = 0, samples = 1;
    bool operator==(const TargetSpec&) const = default;
};

class Target {
    friend class StereoTargets;
    TargetSpec spec_{};
    ComPtr<ID3D11Texture2D> render_, depth_, published_;
    ComPtr<ID3D11RenderTargetView> rtv_;
    ComPtr<ID3D11DepthStencilView> dsv_;
    ComPtr<ID3D11ShaderResourceView> srv_;
public:
    Target() = default;
    Target(Target&&) noexcept = default;
    Target& operator=(Target&&) noexcept = default;
    Target(const Target&) = delete;
    Target& operator=(const Target&) = delete;
    UINT width() const { return spec_.width; }
    UINT height() const { return spec_.height; }
    UINT samples() const { return spec_.samples; }
    ID3D11RenderTargetView* rtv() const { return rtv_.get(); }
    ID3D11DepthStencilView* dsv() const { return dsv_.get(); }
    ID3D11Texture2D* renderTexture() const { return render_.get(); }
    ID3D11Texture2D* depthTexture() const { return depth_.get(); }
    ID3D11Texture2D* resolvedTexture() const { return published_.get(); }
    ID3D11ShaderResourceView* resolvedSrv() const { return srv_.get(); }
    explicit operator bool() const { return rtv_ && published_ && srv_; }
};

// Saves/restores OM RTV/DSV and complete viewport/scissor arrays. The caller
// remains responsible for shader, blend, depth state and UAVs. Use only on the
// immediate-context owner thread; ensure/resize/reset before opening a scope.
class ScopedBindings {
    ComPtr<ID3D11DeviceContext> context_;
    std::array<ComPtr<ID3D11RenderTargetView>, D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT> targets_;
    ComPtr<ID3D11DepthStencilView> depth_;
    std::array<D3D11_VIEWPORT, D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE> viewports_{};
    std::array<D3D11_RECT, D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE> scissors_{};
    UINT targetCount_ = 0, viewportCount_ = static_cast<UINT>(viewports_.size());
    UINT scissorCount_ = static_cast<UINT>(scissors_.size());
public:
    explicit ScopedBindings(ID3D11DeviceContext* context);
    ~ScopedBindings() { restore(); }
    ScopedBindings(const ScopedBindings&) = delete;
    ScopedBindings& operator=(const ScopedBindings&) = delete;
    void restore();
};

class StereoTargets {
public:
    static constexpr DXGI_FORMAT ColorFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
    static constexpr DXGI_FORMAT DepthFormat = DXGI_FORMAT_D24_UNORM_S8_UINT;
    static constexpr UINT MaxDimension = 8192;
    static constexpr std::uint64_t MaxPixelsPerTarget = 16u * 1024u * 1024u;
    // Optional allocation-policy/test hook, called before each Create*. A failed
    // HRESULT aborts transactionally; nullptr is the production default.
    using AllocationGate = HRESULT (*)(void*, TargetKind, ObjectKind);
private:
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> context_;
    std::array<Target, 2> eyes_;
    Target hud_;
    AllocationGate gate_ = nullptr;
    void* gateUser_ = nullptr;
    HRESULT create(Target& target, TargetSpec spec, TargetKind kind, bool depth);
    HRESULT validate(TargetSpec spec, bool depth) const;
    HRESULT gate(TargetKind target, ObjectKind object) const;
    HRESULT begin(Target& target, const float rgba[4], float depth, UINT8 stencil);
    HRESULT resolve(Target& target);
    void detach(const Target& target);
public:
    StereoTargets() = default;
    ~StereoTargets() { reset(); }
    StereoTargets(const StereoTargets&) = delete;
    StereoTargets& operator=(const StereoTargets&) = delete;
    // Retains borrowed interfaces. Invalid/mismatched/deferred contexts preserve
    // the previous initialization. A valid new device releases previous targets.
    HRESULT initialize(ID3D11Device* device, ID3D11DeviceContext* context);
    bool initialized() const { return device_ && context_; }
    ID3D11Device* device() const { return device_.get(); }
    HRESULT ensureEyes(TargetSpec left, TargetSpec right);
    HRESULT ensureEye(EyeIndex index, TargetSpec spec);
    HRESULT ensureHud(UINT width, UINT height);
    const Target* eye(EyeIndex index) const;
    const Target* hud() const { return hud_ ? &hud_ : nullptr; }
    HRESULT beginEye(EyeIndex index, const float rgba[4], float depth = 1.0f, UINT8 stencil = 0);
    HRESULT beginHud(); // Clears RGBA to transparent zero; no world depth.
    HRESULT resolveEye(EyeIndex index);
    HRESULT resolveHud();
    // Unbinds only owned RTV/DSV/SRV objects, preserving unrelated slots and
    // viewports, then releases resources/interfaces. Idempotent. No ClearState.
    void reset();
    void setAllocationGate(AllocationGate value, void* user = nullptr) { gate_ = value; gateUser_ = user; }
};
} // namespace vr_dx11
