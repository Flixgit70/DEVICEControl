#include "VbanProtocol.h"
#include <cmath>
#include <cstring>
#include <cstdlib>

namespace er::vban
{
bool validStream(const juce::String& name)
{
    if (name.isEmpty() || name.length() > 16) return false;
    for (auto c : name) if (c < 32 || c > 126) return false;
    return true;
}

juce::MemoryBlock encodeText(const juce::String& stream, const juce::String& text, std::uint32_t frame)
{
    const auto bytes = text.getNumBytesAsUTF8();
    if (!validStream(stream) || bytes == 0 || bytes > maxTextBytes) return {};
    juce::MemoryBlock result(headerSize + bytes, true);
    auto* p = static_cast<std::uint8_t*>(result.getData());
    std::memcpy(p, "VBAN", 4);
    p[4] = 0x52; p[7] = 0x10;
    std::memcpy(p + 8, stream.toRawUTF8(), stream.getNumBytesAsUTF8());
    for (int i = 0; i < 4; ++i) p[24 + i] = static_cast<std::uint8_t>(frame >> (8 * i));
    std::memcpy(p + headerSize, text.toRawUTF8(), bytes);
    return result;
}

std::optional<TextPacket> decodeText(const void* data, int bytes)
{
    if (!data || bytes <= headerSize || bytes > headerSize + 1436) return {};
    const auto* p = static_cast<const std::uint8_t*>(data);
    if (std::memcmp(p, "VBAN", 4) != 0 || (p[4] & 0xe0) != 0x40
        || p[5] != 0 || p[6] != 0 || (p[7] != 0 && p[7] != 0x10)) return {};
    int length = 0;
    while (length < 16 && p[8 + length] != 0) ++length;
    const auto stream = juce::String::fromUTF8(reinterpret_cast<const char*>(p + 8), length);
    if (!validStream(stream)) return {};
    auto size = bytes - headerSize;
    if (p[bytes - 1] == 0) --size;
    const auto* payload = reinterpret_cast<const char*>(p + headerSize);
    if (size == 0 || std::memchr(payload, 0, static_cast<size_t>(size))
        || !juce::CharPointer_UTF8::isValidString(payload, size)) return {};
    if (p[7] == 0)
        for (int i = 0; i < size; ++i) if (static_cast<unsigned char>(payload[i]) > 127) return {};
    TextPacket result { stream, juce::String::fromUTF8(payload, size), 0 };
    for (int i = 0; i < 4; ++i) result.frame |= static_cast<std::uint32_t>(p[24 + i]) << (8 * i);
    return result;
}

std::optional<TextPacket> decodeMatrixReply(const void* data, int bytes)
{
    // Matrix returns VBAN-TEXT command results inside a VBAN-SERVICE packet:
    // protocol SERVICE (0x60), function REPLY (0x80), service REQUESTREPLY (2),
    // stream name "Request Reply". This is distinct from an incoming TEXT packet.
    if (!data || bytes <= headerSize || bytes > headerSize + 1436) return {};
    const auto* p = static_cast<const std::uint8_t*>(data);
    if (std::memcmp(p, "VBAN", 4) != 0 || p[4] != 0x60 || p[5] != 0x80
        || p[6] != 0x02 || p[7] != 0) return {};
    int nameLength = 0;
    while (nameLength < 16 && p[8 + nameLength] != 0) ++nameLength;
    const auto stream = juce::String::fromUTF8(reinterpret_cast<const char*>(p + 8), nameLength);
    if (stream != "Request Reply") return {};
    auto size = bytes - headerSize;
    if (p[bytes - 1] == 0) --size;
    const auto* payload = reinterpret_cast<const char*>(p + headerSize);
    if (size == 0 || std::memchr(payload, 0, static_cast<size_t>(size))
        || !juce::CharPointer_UTF8::isValidString(payload, size)) return {};
    TextPacket result { stream, juce::String::fromUTF8(payload, size), 0 };
    for (int i = 0; i < 4; ++i) result.frame |= static_cast<std::uint32_t>(p[24 + i]) << (8 * i);
    return result;
}

juce::String canonicalAddress(const juce::String& input)
{
    return input.removeCharacters(" \t\r\n").toLowerCase();
}

std::vector<Assignment> parseAssignments(const juce::String& input)
{
    std::vector<Assignment> result;
    bool quoted = false;
    juce::String statement;
    const auto append = [&result] (const juce::String& line)
    {
        const auto eq = line.indexOfChar('=');
        if (eq <= 0) return;
        auto address = canonicalAddress(line.substring(0, eq));
        auto value = line.substring(eq + 1).trim();
        if (address.isNotEmpty() && value.isNotEmpty() && value != "?") result.push_back({address, value});
    };
    for (auto c : input)
    {
        if (c == '"') quoted = !quoted;
        if (c == ';' && !quoted) { append(statement); statement.clear(); }
        else statement += juce::String::charToString(c);
    }
    if (quoted) return {}; // reject a truncated or malformed message atomically
    if (statement.trim().isNotEmpty()) append(statement);
    return result;
}

std::optional<juce::String> quoteValue(const juce::String& value)
{
    // The Matrix manual specifies no escaping convention. Reject ambiguous input
    // instead of allowing an edited label to inject another remote command.
    for (auto c : value) if (c < 32 || c == '"' || c == '\\') return {};
    return "\"" + value + "\"";
}

std::optional<juce::String> parseString(const juce::String& value)
{
    const auto v = value.trim();
    if (v.length() >= 2 && v.startsWithChar('"') && v.endsWithChar('"'))
    {
        const auto inner = v.substring(1, v.length() - 1);
        if (inner.containsChar('"')) return {};
        return inner;
    }
    return {}; // do not interpret error messages as successful string feedback
}

std::optional<double> parseNumber(const juce::String& value)
{
    const auto text = value.trim();
    if (text.equalsIgnoreCase("-inf")) return -100.0;
    if (text.isEmpty()) return {};
    char* end = nullptr;
    const auto* begin = text.toRawUTF8();
    const auto number = std::strtod(begin, &end);
    if (end == begin || *end != 0 || !std::isfinite(number)) return {};
    return number;
}
}
