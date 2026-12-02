#include "SdlTtfTextCache.h"

#include <functional>
#include <new>
#include <utility>

namespace Render::Text
{
std::size_t SdlTtfTextCache::KeyHash::operator()(const Key& key) const noexcept
{
    const std::size_t textHash = std::hash<std::string_view>{}(key.utf8);
    const std::size_t fontHash = std::hash<TTF_Font*>{}(key.font);
    return textHash ^ (fontHash + 0x9e3779b9u + (textHash << 6) + (textHash >> 2));
}

SdlTtfTextCache::SdlTtfTextCache(TTF_TextEngine* engine, std::size_t capacity)
    : m_engine(engine), m_capacity(capacity)
{
}

SdlTtfTextCache::~SdlTtfTextCache() = default;

SdlTtfTextCache::PreparedText SdlTtfTextCache::Prepare(TTF_Font* font, std::string_view utf8)
{
    if (m_engine == nullptr || font == nullptr)
        return {};

    const auto found = m_index.find(Key{font, utf8});
    if (found != m_index.end())
    {
        const EntryList::iterator entry = found->second;
        m_entries.splice(m_entries.begin(), m_entries, entry);
        return {entry->text.get(), entry->width, entry->height};
    }

    TextOwner text(TTF_CreateText(m_engine, font, utf8.data(), utf8.size()), TTF_DestroyText);
    if (text == nullptr)
        return {};

    int width = 0;
    int height = 0;
    if (!TTF_GetTextSize(text.get(), &width, &height))
        return {};

    if (m_capacity == 0)
    {
        PreparedText prepared{text.get(), width, height};
        prepared.transient = std::move(text);
        return prepared;
    }

    return Insert(font, utf8, std::move(text), width, height);
}

SdlTtfTextCache::PreparedText SdlTtfTextCache::Insert(TTF_Font* font, std::string_view utf8, TextOwner text,
                                                      int width, int height)
{
    // The text moves into the cache only after every allocation succeeded, so a failure can still hand it out.
    try
    {
        m_entries.push_front(Entry{font, std::string(utf8), TextOwner{nullptr, TTF_DestroyText}, width, height});
        try
        {
            m_index.emplace(Key{font, m_entries.front().utf8}, m_entries.begin());
        }
        catch (const std::bad_alloc&)
        {
            m_entries.pop_front();
            throw;
        }
    }
    catch (const std::bad_alloc&)
    {
        PreparedText prepared{text.get(), width, height};
        prepared.transient = std::move(text);
        return prepared;
    }

    Entry& entry = m_entries.front();
    entry.text = std::move(text);
    if (m_entries.size() > m_capacity)
        EvictLeastRecentlyUsed();

    return {entry.text.get(), entry.width, entry.height};
}

void SdlTtfTextCache::EvictLeastRecentlyUsed()
{
    const Entry& oldest = m_entries.back();
    m_index.erase(Key{oldest.font, oldest.utf8});
    m_entries.pop_back();
}

void SdlTtfTextCache::Reset(TTF_TextEngine* engine)
{
    Clear();
    m_engine = engine;
}

void SdlTtfTextCache::Clear()
{
    m_index.clear();
    m_entries.clear();
}

std::size_t SdlTtfTextCache::Size() const
{
    return m_entries.size();
}
}
