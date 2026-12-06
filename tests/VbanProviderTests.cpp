#include <JuceHeader.h>
#include "providers/vban/VbanProtocol.h"
#include "providers/vban/VbanProvider.h"
#include <cstring>
#include <iostream>

namespace
{
int failures = 0;
void expect(bool ok, const char* message)
{
    if (!ok) { ++failures; std::cerr << "FAIL: " << message << std::endl; }
}

void testCodec()
{
    const auto packet = er::vban::encodeText("Command1", "Command.Version = ?;", 0x12345678);
    expect(packet.getSize() == er::vban::headerSize + 20, "VBAN packet must contain 28-byte header and UTF-8 payload");
    const auto* bytes = static_cast<const unsigned char*>(packet.getData());
    expect(bytes[4] == 0x52 && bytes[5] == 0 && bytes[6] == 0 && bytes[7] == 0x10,
           "TEXT header must use 256 kbit/s UTF-8 format");
    expect(bytes[24] == 0x78 && bytes[25] == 0x56 && bytes[26] == 0x34 && bytes[27] == 0x12,
           "Frame counter must be little-endian");
    const auto decoded = er::vban::decodeText(packet.getData(), static_cast<int>(packet.getSize()));
    expect(decoded && decoded->stream == "Command1" && decoded->text == "Command.Version = ?;"
           && decoded->frame == 0x12345678, "VBAN packet round-trip must preserve stream, message and frame");
    expect(er::vban::encodeText("stream-name-longer-than-16", "x;", 0).isEmpty(),
           "Stream names longer than 16 ASCII bytes must be rejected");
    auto corrupted = packet; static_cast<unsigned char*>(corrupted.getData())[0] = 'X';
    expect(!er::vban::decodeText(corrupted.getData(), static_cast<int>(corrupted.getSize())),
           "Invalid VBAN signature must be rejected");

    const char* replyText = "Command.Version = \"Matrix\";";
    juce::MemoryBlock reply(er::vban::headerSize + static_cast<int>(std::strlen(replyText)), true);
    auto* replyBytes = static_cast<unsigned char*>(reply.getData());
    std::memcpy(replyBytes, "VBAN", 4);
    replyBytes[4] = 0x60; replyBytes[5] = 0x80; replyBytes[6] = 0x02;
    std::memcpy(replyBytes + 8, "Request Reply", 13);
    replyBytes[24] = 0x78; replyBytes[25] = 0x56; replyBytes[26] = 0x34; replyBytes[27] = 0x12;
    std::memcpy(replyBytes + er::vban::headerSize, replyText, std::strlen(replyText));
    auto decodedReply = er::vban::decodeMatrixReply(reply.getData(), static_cast<int>(reply.getSize()));
    expect(decodedReply && decodedReply->stream == "Request Reply"
           && decodedReply->text == replyText && decodedReply->frame == 0x12345678,
           "Matrix SERVICE Request Reply packet must decode as a UTF-8 status message");
    expect(!er::vban::decodeText(reply.getData(), static_cast<int>(reply.getSize())),
           "Matrix SERVICE reply must not be mistaken for an incoming TEXT packet");
}

void testParserAndValues()
{
    const auto assignments = er::vban::parseAssignments(
        " Output(VBAN1.OUT[1]).Name = \"Music; Main\"; Point(A.IN[1], B.OUT[2]).Mute = 1; ");
    expect(assignments.size() == 2, "Parser must retain semicolons inside quoted values");
    expect(assignments.size() > 0 && assignments[0].value == "\"Music; Main\"",
           "Parser must preserve quoted UTF-8 string values");
    expect(er::vban::parseAssignments("x=\"truncated;").empty(),
           "Malformed unterminated quoted message must be rejected atomically");
    expect(er::vban::parseNumber("-inf") && *er::vban::parseNumber("-inf") == -100.0,
           "Negative infinity gain must map to the Matrix -100 dB floor");
    expect(!er::vban::parseNumber("-6 dB"), "Unexpected numeric suffixes must be rejected");
    expect(!er::vban::quoteValue("ok\";Command.Reset;"),
           "Text commands must reject quotes that could inject a second command");
}

void testLoopbackProvider()
{
    juce::DatagramSocket matrix(false);
    expect(matrix.bindToPort(0), "Test Matrix must bind a loopback UDP port");
    if (matrix.getBoundPort() <= 0) return;
    er::ProviderConfig config = er::ProviderConfig::createVbanDefault("Loopback Matrix");
    expect(config.port == 6980 && config.vbanLocalPort == 0,
           "VBAN provider must default to UDP 6980 for sending and an automatic local reply port");
    er::VbanProvider provider(config);
    expect(provider.connectTo("127.0.0.1", matrix.getBoundPort()), "Provider must start without waiting for a device reply");
    std::uint8_t rx[2048]; juce::String sender; int senderPort = 0;
    const auto deadline = juce::Time::getMillisecondCounter() + 2500;
    bool slotReplySent = false, coconutSlotReplySent = false;
    bool versionReplySent = false;
    while (juce::Time::getMillisecondCounter() < deadline)
    {
        if (matrix.waitUntilReady(true, 20) != 1) continue;
        const auto size = matrix.read(rx, sizeof(rx), false, sender, senderPort);
        const auto request = er::vban::decodeText(rx, size);
        if (!request) continue;
        juce::String response;
        const auto infoAt = request->text.indexOf("Slot(");
        const auto infoEnd = request->text.indexOf(".Info = ?;");
        if (infoAt >= 0 && infoEnd > infoAt)
        {
            const auto prefix = request->text.substring(infoAt, infoEnd + 5);
            response = prefix + " = \"in:2, out:2\";";
            slotReplySent = slotReplySent || prefix == "Slot(VBAN1).Info";
            coconutSlotReplySent = coconutSlotReplySent || prefix == "Slot(VBAN64).Info";
        }
        if (request->text.contains("Command.Version = ?;"))
        {
            response << "Command.Version = \"VB-Audio Matrix loopback\";";
            versionReplySent = true;
        }
        if (response.isEmpty()) continue;
        juce::MemoryBlock reply(er::vban::headerSize + response.getNumBytesAsUTF8(), true);
        auto* replyBytes = static_cast<unsigned char*>(reply.getData());
        std::memcpy(replyBytes, "VBAN", 4);
        replyBytes[4] = 0x60; replyBytes[5] = 0x80; replyBytes[6] = 0x02;
        std::memcpy(replyBytes + 8, "Request Reply", 13);
        for (int i = 0; i < 4; ++i) replyBytes[24 + i] = static_cast<unsigned char>(request->frame >> (8 * i));
        std::memcpy(replyBytes + er::vban::headerSize, response.toRawUTF8(), response.getNumBytesAsUTF8());
        matrix.write(sender, senderPort, reply.getData(), static_cast<int>(reply.getSize()));
        if (coconutSlotReplySent && versionReplySent) break;
    }
    const auto connectUntil = juce::Time::getMillisecondCounter() + 1000;
    while (!provider.isConnected() && juce::Time::getMillisecondCounter() < connectUntil) juce::Thread::sleep(10);
    expect(slotReplySent && provider.isConnected(), "A valid Matrix response must confirm the VBAN session");
    expect(coconutSlotReplySent && provider.findTreeEntry("2.44").has_value(),
           "Slot Info must discover the VBAN64 device slot");
    expect(provider.requestDirectory("1"), "Provider must lazily open the system parameters");
    const auto valueUntil = juce::Time::getMillisecondCounter() + 1000;
    while (juce::Time::getMillisecondCounter() < valueUntil)
    {
        const auto version = provider.findParameter("1.1");
        if (version && version->online && version->value.toString() == "VB-Audio Matrix loopback") break;
        juce::Thread::sleep(10);
    }
    const auto version = provider.findParameter("1.1");
    expect(version && version->online && version->value.toString() == "VB-Audio Matrix loopback",
           "Status replies must update displayed parameter values");
    provider.disconnect();
}
}

int main()
{
    testCodec();
    testParserAndValues();
    testLoopbackProvider();
    if (failures == 0) { std::cout << "All VBAN-TEXT tests passed." << std::endl; return 0; }
    std::cerr << failures << " VBAN-TEXT test(s) failed." << std::endl;
    return 1;
}
