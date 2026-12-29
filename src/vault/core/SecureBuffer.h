// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>

#include <cstddef>
#include <cstdint>
#include <memory>

namespace moodboost {

/// Public, header-clean secure buffer backed by a scrubbing allocator.
/// Contents are cleansed with OPENSSL_cleanse on shrink, clear, and free.
template <typename T>
class SecureBuffer {
public:
    SecureBuffer();
    explicit SecureBuffer(std::size_t size);
    ~SecureBuffer();

    SecureBuffer(const SecureBuffer& other);
    SecureBuffer& operator=(const SecureBuffer& other);
    SecureBuffer(SecureBuffer&& other) noexcept;
    SecureBuffer& operator=(SecureBuffer&& other) noexcept;

    T* data() noexcept;
    const T* data() const noexcept;
    std::size_t size() const noexcept;
    bool empty() const noexcept;

    void resize(std::size_t newSize);
    void reserve(std::size_t newCapacity);
    void push_back(T value);
    void clear() noexcept;

    T* begin() noexcept;
    T* end() noexcept;
    const T* begin() const noexcept;
    const T* end() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

using SecureByteBuffer = SecureBuffer<std::uint8_t>;

/// Scrubs arbitrary memory with a compiler-barrier-protected wipe.
void scrubMemory(void* ptr, std::size_t len) noexcept;

/// Copies UTF-8 bytes of `str` into scrubbing memory, best-effort zeroes
/// unshared UTF-16 data, and clears `str`.
SecureByteBuffer secureFromQStringAndClear(QString& str);

/// Disables core dumps in release builds on Unix/Linux and hardens crash dump behavior.
void hardenProcessSecurity() noexcept;

} // namespace moodboost
