#include "VbanProvider.h"
#include <algorithm>
#include <cmath>

namespace er
{
namespace
{
double clockMs() { return juce::Time::getMillisecondCounterHiRes(); }
juce::String child(const juce::String& p, int i) { return p + "." + juce::String(i); }
juce::String parent(const juce::String& p) { return ControlTreeModel::parentOf(p); }
}

const juce::StringArray& VbanProvider::slotIds()
{
    // Append only: these positions are persisted as numeric panel addresses.
    static const juce::StringArray ids {
        "ASIO128", "ASIO64A", "ASIO64B", "ASIO32", "ASIO512", "ASIO256A", "ASIO256B",
        "WIN1.IN", "WIN2.IN", "WIN3.IN", "WIN4.IN", "WIN5.IN", "WIN6.IN", "WIN7.IN", "WIN8.IN", "WIN32.IN", "WIN64.IN",
        "WIN1.OUT", "WIN2.OUT", "WIN3.OUT", "WIN4.OUT", "WIN5.OUT", "WIN6.OUT", "WIN7.OUT", "WIN8.OUT", "WIN32.OUT", "WIN64.OUT",
        "VAIO1", "VAIO2", "VAIO3", "VAIO4", "VAIO5", "VAIO6", "VAIO7", "VAIO8",
        "VBAN1", "VBAN2", "VBAN3", "VBAN4", "VBAN5", "VBAN6", "VBAN7", "VBAN8", "VBAN64", "VBAN128",
        "VASIO8", "VASIO128", "VASIO64A", "VASIO64B", "VASIO256A", "VASIO256B", "VASIO32", "VASIO512"
    };
    return ids;
}

VbanProvider::VbanProvider(const ProviderConfig& c) : juce::Thread("VBAN TEXT"), config(c) {}
VbanProvider::~VbanProvider() { disconnect(); }

bool VbanProvider::validIPv4(const juce::String& ip)
{
    auto fields = juce::StringArray::fromTokens(ip, ".", "");
    if (fields.size() != 4) return false;
    for (const auto& field : fields)
        if (field.isEmpty() || field.length() > 3 || !field.containsOnly("0123456789") || field.getIntValue() > 255) return false;
    return true;
}

bool VbanProvider::connectTo(const juce::String& address, int destinationPort)
{
    disconnect();
    if (!validIPv4(address) || destinationPort < 1 || destinationPort > 65535
        || !vban::validStream(config.vbanSendStream)
        || (config.vbanReceiveStream.isNotEmpty() && !vban::validStream(config.vbanReceiveStream))
        || config.vbanLocalPort < 0 || config.vbanLocalPort > 65535)
    {
        setStatus("Invalid VBAN IP, port or stream (1-16 ASCII characters)");
        return false;
    }
    socket = std::make_unique<juce::DatagramSocket>(false);
    socket->setEnablePortReuse(false);
    if (!socket->bindToPort(config.vbanLocalPort))
    {
        socket.reset();
        setStatus("Cannot bind VBAN reply port (already in use?)");
        return false;
    }
    {
        const juce::ScopedLock sl(lock);
        host = address; port = destinationPort;
        frame = 0; lastReply = lastHeartbeat = lastSend = 0;
        pending.clear(); bindings.clear(); addresses.clear(); slots.clear(); directories.clear(); requested.clear(); sequences.clear();
        tree.clear(); parameters.clear();
        tree.upsertNode("1", "System"); tree.upsertNode("2", "Slots");
        tree.upsertNode("3", "Routing", "Open source slot / channel / destination slot / channel");
        tree.upsertNode("4", "Preset patches"); tree.markDirectoryLoaded("");
        buildDirectory("1");
        for (const auto& id : slotIds()) queue("info:" + id, "Slot(" + id + ").Info = ?;");
        status = "Waiting for Matrix status (UDP " + juce::String(socket->getBoundPort()) + ")";
    }
    boundPort = socket->getBoundPort(); active = true;
    if (!startThread()) { disconnect(); setStatus("Cannot start VBAN worker"); return false; }
    return true;
}

void VbanProvider::disconnect()
{
    signalThreadShouldExit();
    if (socket) socket->shutdown();
    stopThread(2000);
    socket.reset();
    const juce::ScopedLock sl(lock);
    active = false; connected = false; scanning = false; boundPort = 0;
    pending.clear(); directories.clear(); requested.clear();
    invalidateFeedback(clockMs(), true);
    status = "Disconnected";
}

juce::String VbanProvider::statusText() const { const juce::ScopedLock sl(lock); return status; }
void VbanProvider::setStatus(const juce::String& text) { const juce::ScopedLock sl(lock); status = text; }

bool VbanProvider::queue(const juce::String& key, const juce::String& text, bool write)
{
    // Called with lock held. Writes supersede queued writes for the same control;
    // commands are never replayed on a timeout or following a reconnect.
    for (auto& item : pending)
        if (item.key == key && item.write == write) { item.text = text; return true; }
    if (pending.size() >= 512) return false;
    if (write) pending.push_front({key, text, true});
    else pending.push_back({key, text, false});
    return true;
}

bool VbanProvider::requestDirectory(const juce::String& path)
{
    if (!active) return false;
    const juce::ScopedLock sl(lock);
    if (requested.count(path) != 0) return true;
    if (directories.size() >= 256) return false;
    requested.insert(path); directories.push_back(path);
    tree.markDirectoryLoading(path, true);
    return true;
}

bool VbanProvider::refreshDirectory(const juce::String& path)
{
    if (!requestDirectory(path)) return false;
    const juce::ScopedLock sl(lock);
    if (path.isEmpty() || path == "2")
        for (const auto& id : slotIds()) queue("info:" + id, "Slot(" + id + ").Info = ?;");
    const auto now = clockMs();
    for (auto& [p, b] : bindings)
        if (parent(p) == path) { b.touched = now; b.queried = 0; }
    return true;
}

void VbanProvider::startSubtreeScan(const std::vector<juce::String>& roots)
{
    // VBAN has no directory operation. Collect just the selected directories;
    // never expand the potentially millions of routing crosspoints recursively.
    scanning = !roots.empty();
    for (const auto& root : roots) requestDirectory(root);
}

std::optional<ParameterInfo> VbanProvider::findParameter(const juce::String& path) const
{
    const juce::ScopedLock sl(lock);
    if (auto it = bindings.find(path); it != bindings.end()) it->second.touched = clockMs();
    return parameters.find(path);
}

void VbanProvider::addParameter(const juce::String& path, const juce::String& label, const juce::String& address,
                                 ParameterKind kind, bool writable, bool trigger, bool meter, bool count,
                                 const juce::String& command)
{
    if (bindings.count(path))
    {
        auto& b = bindings.at(path); b.touched = clockMs(); b.queried = 0;
        return;
    }
    ParameterInfo p;
    p.path = path; p.identifier = label; p.description = address;
    p.kind = kind; p.writable = writable; p.online = false;
    std::vector<juce::String> names;
    for (auto dir = parent(path); dir.isNotEmpty(); dir = parent(dir))
        if (auto entry = tree.find(dir)) names.insert(names.begin(), entry->identifier);
    juce::StringArray parts;
    for (const auto& name : names) parts.add(name);
    parts.add(label); p.treePath = parts.joinIntoString(" / ");
    if (kind == ParameterKind::real) { p.minimum = -100.0; p.maximum = meter ? 12.0 : 24.0; }
    parameters.upsert(p);
    tree.upsertParameter(path, label, address, writable, false);
    bindings.emplace(path, Binding{address, command, trigger, meter, count, clockMs(), 0, 0});
    if (!trigger) addresses[vban::canonicalAddress(address)] = path;
}

juce::String VbanProvider::channel(const juce::String& slot, bool output, int index)
{
    const auto base = slot.endsWith(".IN") || slot.endsWith(".OUT") ? slot.upToLastOccurrenceOf(".", false, false) : slot;
    return base + (output ? ".OUT[" : ".IN[") + juce::String(index) + "]";
}

juce::String VbanProvider::point(const juce::StringArray& a) const
{
    if (a.size() < 5) return {};
    const int s = a[1].getIntValue(), i = a[2].getIntValue(), t = a[3].getIntValue(), j = a[4].getIntValue();
    auto from = slots.find(s), to = slots.find(t);
    if (from == slots.end() || to == slots.end() || i < 1 || i > from->second.inputs || j < 1 || j > to->second.outputs) return {};
    return "Point(" + channel(slotIds()[s - 1], false, i) + ", " + channel(slotIds()[t - 1], true, j) + ")";
}

void VbanProvider::buildDirectory(const juce::String& path)
{
    // Worker only (apart from the tiny System directory at connection startup).
    const auto a = juce::StringArray::fromTokens(path, ".", "");
    if (path == "1")
    {
        addParameter("1.1", "Version", "Command.Version", ParameterKind::stringValue, false);
        addParameter("1.2", "Settings file", "Command.Load", ParameterKind::stringValue, false);
        addParameter("1.3", "Grid file", "Command.LoadGrid", ParameterKind::stringValue, false);
        addParameter("1.4", "Engine", "Command.Engine", ParameterKind::stringValue, false);
    }
    else if (path == "2" || path == "3")
    {
        for (const auto& [id, slot] : slots)
            if (path == "2" || slot.inputs > 0) tree.upsertNode(child(path, id), slotIds()[id - 1]);
    }
    else if (a[0] == "2" && a.size() >= 2)
    {
        const int id = a[1].getIntValue();
        auto it = slots.find(id);
        if (it == slots.end()) { tree.markDirectoryLoading(path, false); return; }
        const auto prefix = "Slot(" + slotIds()[id - 1] + ")";
        if (a.size() == 2)
        {
            addParameter(child(path, 1), "Online", prefix + ".Online", ParameterKind::booleanValue, true);
            addParameter(child(path, 2), "Master", prefix + ".Master", ParameterKind::booleanValue, true);
            addParameter(child(path, 3), "Device", prefix + ".Device", ParameterKind::stringValue, false);
            addParameter(child(path, 4), "Running", prefix + ".RunningStatus", ParameterKind::booleanValue, false);
            if (it->second.inputs > 0) tree.upsertNode(child(path, 10), "Inputs");
            if (it->second.outputs > 0) tree.upsertNode(child(path, 11), "Outputs");
        }
        else if (a[2] == "10" || a[2] == "11")
        {
            const bool output = a[2] == "11";
            const int count = output ? it->second.outputs : it->second.inputs;
            if (a.size() == 3)
                for (int i = 1; i <= count; ++i) tree.upsertNode(child(path, i), "Channel " + juce::String(i));
            else if (a.size() == 4 && a[3].getIntValue() >= 1 && a[3].getIntValue() <= count)
            {
                const auto prefix2 = juce::String(output ? "Output(" : "Input(") + channel(slotIds()[id - 1], output, a[3].getIntValue()) + ")";
                addParameter(child(path, 1), "Name", prefix2 + ".Name", ParameterKind::stringValue, true);
                // The vendor manual's input Level address is ambiguous. Expose
                // only the unambiguous output request until verified on hardware.
                if (config.vbanMetering && output)
                    addParameter(child(path, 2), "Level dB", prefix2 + ".Level", ParameterKind::real, false, false, true);
            }
        }
    }
    else if (a[0] == "3" && a.size() >= 2)
    {
        const int sid = a[1].getIntValue(); auto source = slots.find(sid);
        if (source == slots.end()) { tree.markDirectoryLoading(path, false); return; }
        if (a.size() == 2)
            for (int i = 1; i <= source->second.inputs; ++i) tree.upsertNode(child(path, i), "Input " + juce::String(i));
        else if (a[2].getIntValue() >= 1 && a[2].getIntValue() <= source->second.inputs)
        {
            if (a.size() == 3)
            {
                for (const auto& [id, slot] : slots)
                    if (slot.outputs > 0) tree.upsertNode(child(path, id), slotIds()[id - 1]);
            }
            else if (a.size() == 4)
            {
                auto to = slots.find(a[3].getIntValue());
                if (to != slots.end())
                    for (int j = 1; j <= to->second.outputs; ++j) tree.upsertNode(child(path, j), "Output " + juce::String(j));
            }
            else if (a.size() == 5)
            {
                const auto p = point(a);
                if (p.isNotEmpty())
                {
                    addParameter(child(path, 1), "Gain dB", p + ".dBGain", ParameterKind::real, true);
                    addParameter(child(path, 2), "Mute", p + ".Mute", ParameterKind::booleanValue, true);
                    addParameter(child(path, 3), "Phase", p + ".Phase", ParameterKind::booleanValue, true);
                    addParameter(child(path, 4), "Connect at 0 dB", p + ".Connect", ParameterKind::trigger, true, true, false, false, p + ".dBGain = 0;");
                    addParameter(child(path, 5), "Remove route", p + ".Remove", ParameterKind::trigger, true, true, false, false, p + ".Remove;");
                }
            }
        }
    }
    else if (path == "4")
        for (int i = 0; i < 64; ++i) tree.upsertNode(child(path, i + 1), "PresetPatch[" + juce::String(i) + "]");
    else if (a[0] == "4" && a.size() == 2 && a[1].getIntValue() >= 1 && a[1].getIntValue() <= 64)
    {
        const auto p = "PresetPatch[" + juce::String(a[1].getIntValue() - 1) + "]";
        addParameter(child(path, 1), "Name", p + ".Name", ParameterKind::stringValue, true);
        addParameter(child(path, 2), "Gain dB", p + ".Gain", ParameterKind::real, true);
        addParameter(child(path, 3), "Muted points", p + ".Mute", ParameterKind::integer, true, false, false, true);
        addParameter(child(path, 4), "Inverted points", p + ".Phase", ParameterKind::integer, true, false, false, true);
        addParameter(child(path, 5), "Applied points", p + ".Apply", ParameterKind::stringValue, false);
        addParameter(child(path, 6), "Selected", p + ".Select", ParameterKind::booleanValue, false);
        const juce::StringArray commands {"Recall", "Apply", "Unapply", "Select"};
        for (int i = 0; i < commands.size(); ++i)
            addParameter(child(path, 10 + i), commands[i], p + "." + commands[i], ParameterKind::trigger, true, true, false, false, p + "." + commands[i] + ";");
    }
    tree.markDirectoryLoaded(path); tree.markDirectoryLoading(path, false);
}

bool VbanProvider::setParameterValue(const juce::String& path, const juce::var& value)
{
    if (!connected) return false;
    const juce::ScopedLock sl(lock);
    const auto it = bindings.find(path);
    const auto p = parameters.find(path);
    if (it == bindings.end() || !p || !p->writable) return false;
    auto& b = it->second;
    juce::String command;
    if (b.trigger)
    {
        if (!static_cast<bool>(value)) return false;
        command = b.command;
    }
    else
    {
        juce::String encoded;
        if (p->kind == ParameterKind::stringValue)
        {
            if (!value.isString()) return false;
            auto quoted = vban::quoteValue(value.toString());
            if (!quoted) return false;
            encoded = *quoted;
        }
        else
        {
            auto number = vban::parseNumber(value.toString());
            if (!number) return false;
            if (p->kind == ParameterKind::booleanValue || b.count)
            {
                if (*number != 0.0 && *number != 1.0) return false;
                encoded = juce::String(static_cast<int>(*number));
            }
            else
            {
                if (*number < -100.0 || *number > 24.0) return false;
                encoded = juce::String(*number, 4);
            }
        }
        command = b.address + " = " + encoded + ";";
    }
    if (vban::encodeText(config.vbanSendStream, command, 0).getSize() == 0) return false;
    if (!queue(path, command, true)) return false;
    b.touched = clockMs(); b.queried = 0;
    // Only a received status changes the displayed value. A successful UDP send
    // is not an acknowledgement; triggers have no invented on/off state.
    return true;
}

bool VbanProvider::setMatrixCrosspoint(const juce::String& path, int target, int source, bool connect)
{
    // A selected source-channel/destination-slot directory can also address one
    // point through the protocol-neutral matrix API (indices here are 1-based).
    auto a = juce::StringArray::fromTokens(path, ".", "");
    if (a.size() != 4 || a[0] != "3" || source != a[2].getIntValue()) return false;
    a.add(juce::String(target));
    const juce::ScopedLock sl(lock);
    const auto p = point(a);
    return connected && p.isNotEmpty() && queue("crosspoint:" + p, p + (connect ? ".dBGain = 0;" : ".Remove;"), true);
}

void VbanProvider::publish(const juce::String& path, const juce::String& raw, double now)
{
    auto it = bindings.find(path); auto p = parameters.find(path);
    if (it == bindings.end() || !p || it->second.trigger) return;
    auto& b = it->second;
    juce::var value;
    if (p->kind == ParameterKind::stringValue)
    {
        if (auto text = vban::parseString(raw)) value = *text;
        else if (b.address == "Command.Engine" || b.address.endsWith(".Apply"))
        {
            // Structured, read-only status (e.g. "2/8" or "1 (ASIO128,48000,256)").
            if (raw.containsOnly("0123456789.,/() ASIOVBNWUTRMECashz-_")) value = raw;
            else return;
        }
        else return;
    }
    else
    {
        const auto number = vban::parseNumber(b.count ? raw.upToFirstOccurrenceOf("/", false, false).trim() : raw);
        if (!number) return;
        if (p->kind == ParameterKind::booleanValue)
        {
            if (*number != 0.0 && *number != 1.0) return;
            value = *number != 0;
        }
        else if (p->kind == ParameterKind::integer)
        {
            if (*number < 0 || *number > 10000000 || std::floor(*number) != *number) return;
            value = static_cast<int>(*number);
        }
        else
        {
            if (*number < -100.0 || *number > (b.meter ? 12.0 : 24.0)) return;
            value = *number;
        }
    }
    b.received = now;
    if (!p->online || p->value != value)
    {
        p->value = value; p->online = true; parameters.upsert(*p);
        tree.upsertParameter(path, p->identifier, p->description, p->writable, true);
    }
    lastReply = now;
}

void VbanProvider::accept(const vban::TextPacket& packet)
{
    const auto now = clockMs();
    auto seq = sequences.find(packet.stream);
    if (seq != sequences.end() && now - seq->second.second < 3000
        && static_cast<std::int32_t>(packet.frame - seq->second.first) <= 0) return;
    bool accepted = false;
    for (const auto& assignment : vban::parseAssignments(packet.text))
    {
        const auto& address = assignment.address;
        if (address.startsWith("slot(") && address.endsWith(").info"))
        {
            const auto id = slotIds().indexOf(address.substring(5, address.length() - 6).toUpperCase());
            auto text = vban::parseString(assignment.value);
            if (id < 0 || !text) continue;
            const auto fields = juce::StringArray::fromTokens(text->toLowerCase().removeCharacters(" \t"), ",", "");
            int inputs = -1, outputs = -1;
            for (const auto& field : fields)
            {
                const auto digits = field.fromFirstOccurrenceOf(":", false, false);
                if (digits.isEmpty() || !digits.containsOnly("0123456789")) continue;
                if (field.startsWith("in:")) inputs = digits.getIntValue();
                if (field.startsWith("out:")) outputs = digits.getIntValue();
            }
            if (inputs < 0 || outputs < 0 || inputs > 512 || outputs > 512) continue;
            slots[id + 1] = {inputs, outputs};
            tree.upsertNode("2." + juce::String(id + 1), slotIds()[id]);
            if (inputs > 0) tree.upsertNode("3." + juce::String(id + 1), slotIds()[id]);
            lastReply = now; accepted = true;
        }
        else if (auto it = addresses.find(address); it != addresses.end())
        {
            const auto before = lastReply;
            publish(it->second, assignment.value, now);
            accepted = accepted || lastReply != before;
        }
    }
    if (accepted)
    {
        // Bound memory even if a remote application generates many stream names.
        if (sequences.size() < 16 || sequences.count(packet.stream)) sequences[packet.stream] = {packet.frame, now};
        connected = true;
        auto version = parameters.find("1.1");
        status = (version && version->online ? version->value.toString() : juce::String("Matrix status received"))
                 + " | UDP " + juce::String(boundPort.load());
    }
}

void VbanProvider::invalidateFeedback(double now, bool all)
{
    for (auto& [path, b] : bindings)
    {
        if (b.trigger || b.received == 0 || (!all && now - b.received <= 5000)) continue;
        if (auto p = parameters.find(path); p && p->online)
        {
            p->online = false; parameters.upsert(*p);
            tree.upsertParameter(path, p->identifier, p->description, p->writable, false);
        }
    }
}

void VbanProvider::run()
{
    while (!threadShouldExit())
    {
        {
            const juce::ScopedLock sl(lock);
            if (!directories.empty())
            {
                const auto path = directories.front(); directories.pop_front(); requested.erase(path);
                buildDirectory(path);
            }
            if (directories.empty()) scanning = false;
            const auto now = clockMs();
            if (now - lastHeartbeat >= 1000)
            {
                queue("heartbeat", "Command.Version = ?;"); lastHeartbeat = now;
                invalidateFeedback(now);
                if (lastReply == 0 || now - lastReply > 5000)
                {
                    connected = false;
                    status = "No Matrix feedback | check VBAN, Command stream and reply port " + juce::String(boundPort.load());
                }
            }
            // Poll only recently used controls. Metering is opt-in. Fair queueing
            // plus one packet per 20ms bounds traffic to 50 datagrams per second.
            for (auto& [path, b] : bindings)
            {
                const auto interval = b.meter ? 100.0 : 1000.0;
                if (!b.trigger && now - b.touched <= 6000 && now - b.queried >= interval)
                    if (queue(path, b.address + " = ?;")) b.queried = now;
            }
            if (!pending.empty() && now - lastSend >= 20.0 && socket->waitUntilReady(false, 0) == 1)
            {
                auto item = pending.front(); pending.pop_front();
                auto bytes = vban::encodeText(config.vbanSendStream, item.text, frame++);
                if (socket->write(host, port, bytes.getData(), static_cast<int>(bytes.getSize())) != static_cast<int>(bytes.getSize()))
                    status = "VBAN UDP send failed";
                lastSend = now;
            }
        }
        const auto ready = socket->waitUntilReady(true, 20);
        if (ready < 0) break;
        if (ready == 1)
        {
            // Bound receive work too: a flooded socket cannot starve polling/shutdown.
            for (int i = 0; i < 8 && socket->waitUntilReady(true, 0) == 1; ++i)
            {
                std::uint8_t bytes[2048]; juce::String sender; int senderPort = 0;
                const auto size = socket->read(bytes, sizeof(bytes), false, sender, senderPort);
                // The VBAN service is addressed on 6980, but implementations may
                // emit status from a separate socket. Validate the peer IP and
                // optional response stream; do not assume its source UDP port.
                if (sender != host) continue;
                auto decoded = vban::decodeMatrixReply(bytes, size);
                if (!decoded || (config.vbanReceiveStream.isNotEmpty() && decoded->stream != config.vbanReceiveStream)) continue;
                const juce::ScopedLock sl(lock); accept(*decoded);
            }
        }
    }
    connected = false; active = false;
}
}
