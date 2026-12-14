#pragma once

#include <unknwn.h>

#include <utility>

namespace aster::win {

// Minimal owning COM pointer.
template <class T>
class ComPtr {
public:
    ComPtr() = default;
    ComPtr(std::nullptr_t) {}
    // Shares `p` (adds a reference).
    explicit ComPtr(T *p) : p_(p) {
        if (p_) {
            p_->AddRef();
        }
    }
    ComPtr(const ComPtr &other) : ComPtr(other.p_) {}
    ComPtr(ComPtr &&other) noexcept : p_(std::exchange(other.p_, nullptr)) {}
    ComPtr &operator=(ComPtr other) noexcept {
        std::swap(p_, other.p_);
        return *this;
    }
    ~ComPtr() { reset(); }

    void reset() {
        if (p_) {
            std::exchange(p_, nullptr)->Release();
        }
    }
    // Takes over a reference the caller already owns.
    void attach(T *p) {
        reset();
        p_ = p;
    }
    T *detach() { return std::exchange(p_, nullptr); }
    // For out parameters: releases the current pointer first.
    T **put() {
        reset();
        return &p_;
    }
    void **putVoid() { return reinterpret_cast<void **>(put()); }

    T *get() const { return p_; }
    T *operator->() const { return p_; }
    explicit operator bool() const { return p_ != nullptr; }
    bool operator==(const ComPtr &other) const { return p_ == other.p_; }

    template <class U>
    HRESULT as(ComPtr<U> &out) const {
        if (!p_) {
            out.reset();
            return E_POINTER;
        }
        return p_->QueryInterface(__uuidof(U), out.putVoid());
    }

private:
    T *p_ = nullptr;
};

} // namespace aster::win
