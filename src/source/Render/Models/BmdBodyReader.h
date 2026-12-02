#pragma once

#include <cstddef>
#include <type_traits>

namespace Render::Models
{
// Reads the body of a BMD model file front to back, never past its end. A read that does not fit fails and
// leaves its destination untouched; every read after it fails too, so a load can check once at a step's end.
class BmdBodyReader
{
public:
    BmdBodyReader(const unsigned char* data, std::size_t size);

    // Copies the next `count` bytes to `destination`.
    bool ReadBytes(void* destination, std::size_t count);

    template <class T> bool Read(T& value)
    {
        static_assert(std::is_trivially_copyable_v<T>, "a body holds plain values");
        return ReadBytes(&value, sizeof(T));
    }

    // The next `count` values of T, stored one after another.
    template <class T> bool ReadArray(T* values, std::size_t count)
    {
        static_assert(std::is_trivially_copyable_v<T>, "a body holds plain values");
        if (count > Remaining() / sizeof(T))
        {
            failed_ = true;
            return false;
        }
        return ReadBytes(values, count * sizeof(T));
    }

    [[nodiscard]] std::size_t Remaining() const
    {
        return failed_ ? 0 : size_ - offset_;
    }

    [[nodiscard]] bool Failed() const
    {
        return failed_;
    }

private:
    bool Take(std::size_t count);

    const unsigned char* data_;
    std::size_t size_;
    std::size_t offset_ = 0;
    bool failed_ = false;
};
} // namespace Render::Models
