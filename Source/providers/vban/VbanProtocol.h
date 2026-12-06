#pragma once
#include <JuceHeader.h>
#include <optional>
#include <vector>

namespace er::vban
{
constexpr int headerSize = 28;
constexpr int maxTextBytes = 1435;
struct TextPacket
{
    juce::String stream, text;
    std::uint32_t frame = 0;
};
struct Assignment { juce::String address, value; };
bool validStream(const juce::String&);
juce::MemoryBlock encodeText(const juce::String& stream, const juce::String& text, std::uint32_t frame);
std::optional<TextPacket> decodeText(const void*, int bytes);
/** Decode the VBAN SERVICE reply used by Matrix for TEXT command responses. */
std::optional<TextPacket> decodeMatrixReply(const void*, int bytes);
juce::String canonicalAddress(const juce::String&);
std::vector<Assignment> parseAssignments(const juce::String&);
std::optional<juce::String> quoteValue(const juce::String&);
std::optional<double> parseNumber(const juce::String&);
std::optional<juce::String> parseString(const juce::String&);
}
