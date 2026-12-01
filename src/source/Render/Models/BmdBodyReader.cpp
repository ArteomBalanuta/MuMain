#include "BmdBodyReader.h"

#include <cstring>

namespace Render::Models
{
BmdBodyReader::BmdBodyReader(const unsigned char* data, std::size_t size) : data_(data), size_(data ? size : 0)
{
}

bool BmdBodyReader::ReadBytes(void* destination, std::size_t count)
{
    const std::size_t start = offset_;
    if (!Take(count))
    {
        return false;
    }
    if (count > 0)
    {
        std::memcpy(destination, data_ + start, count);
    }
    return true;
}

bool BmdBodyReader::Take(std::size_t count)
{
    if (failed_ || count > size_ - offset_)
    {
        failed_ = true;
        return false;
    }
    offset_ += count;
    return true;
}
} // namespace Render::Models
