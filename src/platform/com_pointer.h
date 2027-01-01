// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <utility>

namespace solidvnc::server {

/** Releases a COM object at the end of its life. */
template <typename Type>
class ComPointer {
public:
    ComPointer() = default;
    ~ComPointer() { reset(); }
    ComPointer(const ComPointer&) = delete;
    ComPointer& operator=(const ComPointer&) = delete;

    /** Release the object, and get the position for a new one. */
    Type** put() {
        reset();
        return &object_;
    }
    void** putVoid() { return reinterpret_cast<void**>(put()); }

    void reset() {
        if (object_) std::exchange(object_, nullptr)->Release();
    }

    /**
     * Exchange the objects.
     * @param other  The other pointer.
     */
    void swap(ComPointer& other) { std::swap(object_, other.object_); }

    Type* get() const { return object_; }
    Type* operator->() const { return object_; }
    explicit operator bool() const { return object_ != nullptr; }

private:
    Type* object_ = nullptr;
};

}  // namespace solidvnc::server
