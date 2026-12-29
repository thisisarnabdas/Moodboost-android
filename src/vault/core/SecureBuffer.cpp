// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/SecureBuffer.h"

#include <QByteArray>
#include <openssl/crypto.h>

#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <utility>
#include <vector>

#if defined(Q_OS_UNIX)
#include <sys/resource.h>
#endif
#if defined(Q_OS_LINUX)
#include <sys/prctl.h>
#endif
#if defined(Q_OS_WIN)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace moodboost {

namespace {

template <typename T>
struct ScrubAllocator {
    using value_type = T;

    ScrubAllocator() noexcept = default;
    template <typename U>
    ScrubAllocator(const ScrubAllocator<U>&) noexcept {}

    T* allocate(std::size_t n) {
        if (n > std::numeric_limits<std::size_t>::max() / sizeof(T)) {
            throw std::bad_alloc();
        }
        return std::allocator<T>{}.allocate(n);
    }

    void deallocate(T* p, std::size_t n) noexcept {
        if (p != nullptr && n > 0) {
            OPENSSL_cleanse(p, n * sizeof(T));
        }
        std::allocator<T>{}.deallocate(p, n);
    }

    template <typename U>
    struct rebind {
        using other = ScrubAllocator<U>;
    };

    template <typename U>
    bool operator==(const ScrubAllocator<U>&) const noexcept { return true; }
    template <typename U>
    bool operator!=(const ScrubAllocator<U>&) const noexcept { return false; }
};

} // namespace

template <typename T>
struct SecureBuffer<T>::Impl {
    std::vector<T, ScrubAllocator<T>> data;
};

template <typename T>
SecureBuffer<T>::SecureBuffer()
    : m_impl(std::make_unique<Impl>()) {}

template <typename T>
SecureBuffer<T>::SecureBuffer(std::size_t size)
    : m_impl(std::make_unique<Impl>()) {
    m_impl->data.resize(size);
}

template <typename T>
SecureBuffer<T>::~SecureBuffer() = default;

template <typename T>
SecureBuffer<T>::SecureBuffer(const SecureBuffer& other)
    : m_impl(std::make_unique<Impl>()) {
    if (other.m_impl) {
        m_impl->data = other.m_impl->data;
    }
}

template <typename T>
SecureBuffer<T>& SecureBuffer<T>::operator=(const SecureBuffer& other) {
    if (this == &other) {
        return *this;
    }
    if (!m_impl) {
        m_impl = std::make_unique<Impl>();
    }
    m_impl->data = other.m_impl ? other.m_impl->data : std::vector<T, ScrubAllocator<T>>{};
    return *this;
}

template <typename T>
SecureBuffer<T>::SecureBuffer(SecureBuffer&& other) noexcept
    : m_impl(std::move(other.m_impl)) {}

template <typename T>
SecureBuffer<T>& SecureBuffer<T>::operator=(SecureBuffer&& other) noexcept {
    if (this != &other) {
        m_impl = std::move(other.m_impl);
    }
    return *this;
}

template <typename T>
T* SecureBuffer<T>::data() noexcept {
    return (m_impl && !m_impl->data.empty()) ? m_impl->data.data() : nullptr;
}

template <typename T>
const T* SecureBuffer<T>::data() const noexcept {
    return (m_impl && !m_impl->data.empty()) ? m_impl->data.data() : nullptr;
}

template <typename T>
std::size_t SecureBuffer<T>::size() const noexcept {
    return m_impl ? m_impl->data.size() : 0;
}

template <typename T>
bool SecureBuffer<T>::empty() const noexcept {
    return !m_impl || m_impl->data.empty();
}

template <typename T>
void SecureBuffer<T>::resize(std::size_t newSize) {
    if (!m_impl) {
        m_impl = std::make_unique<Impl>();
    }
    const std::size_t oldSize = m_impl->data.size();
    if (newSize < oldSize) {
        OPENSSL_cleanse(m_impl->data.data() + newSize, (oldSize - newSize) * sizeof(T));
    }
    m_impl->data.resize(newSize);
}

template <typename T>
void SecureBuffer<T>::reserve(std::size_t newCapacity) {
    if (!m_impl) {
        m_impl = std::make_unique<Impl>();
    }
    m_impl->data.reserve(newCapacity);
}

template <typename T>
void SecureBuffer<T>::push_back(T value) {
    if (!m_impl) {
        m_impl = std::make_unique<Impl>();
    }
    m_impl->data.push_back(value);
}

template <typename T>
void SecureBuffer<T>::clear() noexcept {
    if (!m_impl) {
        return;
    }
    scrubMemory(m_impl->data.data(), m_impl->data.size() * sizeof(T));
    m_impl->data.clear();
}

template <typename T>
T* SecureBuffer<T>::begin() noexcept {
    return data();
}

template <typename T>
T* SecureBuffer<T>::end() noexcept {
    return data() + size();
}

template <typename T>
const T* SecureBuffer<T>::begin() const noexcept {
    return data();
}

template <typename T>
const T* SecureBuffer<T>::end() const noexcept {
    return data() + size();
}

// Explicit instantiations used across the vault module.
template class SecureBuffer<std::uint8_t>;

void scrubMemory(void* ptr, std::size_t len) noexcept {
    if (ptr != nullptr && len > 0) {
        OPENSSL_cleanse(ptr, len);
    }
}

SecureByteBuffer secureFromQStringAndClear(QString& str) {
    QByteArray utf8 = str.toUtf8();
    SecureByteBuffer result(static_cast<std::size_t>(utf8.size()));
    if (!utf8.isEmpty()) {
        std::memcpy(result.data(), utf8.constData(), static_cast<std::size_t>(utf8.size()));
        OPENSSL_cleanse(utf8.data(), static_cast<std::size_t>(utf8.size()));
    }
    if (!str.isEmpty() && str.isDetached()) {
        OPENSSL_cleanse(str.data(), static_cast<std::size_t>(str.size()) * sizeof(QChar));
    }
    str.clear();
    return result;
}

void hardenProcessSecurity() noexcept {
#if defined(NDEBUG) || defined(QT_NO_DEBUG)
#if defined(Q_OS_UNIX)
    struct rlimit rl {};
    rl.rlim_cur = 0;
    rl.rlim_max = 0;
    (void)::setrlimit(RLIMIT_CORE, &rl);
#endif
#if defined(Q_OS_LINUX)
    (void)::prctl(PR_SET_DUMPABLE, 0, 0, 0, 0);
#endif
#if defined(Q_OS_WIN)
    ::SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
#endif
#endif
}

} // namespace moodboost
