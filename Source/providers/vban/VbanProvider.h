#pragma once
#include "../../backend/IProviderBackend.h"
#include "../../model/ProviderConfig.h"
#include "../../model/ParameterStore.h"
#include "VbanProtocol.h"
#include <deque>
#include <map>
#include <set>

namespace er
{
/** Native, bounded, asynchronous VBAN-TEXT client. Numeric paths are stable
    protocol addresses, independent of discovery order and editable channel names. */
class VbanProvider final : public IProviderBackend, private juce::Thread
{
public:
    explicit VbanProvider(const ProviderConfig&);
    ~VbanProvider() override;
    juce::String driverId() const override { return "vban"; }
    bool connectTo(const juce::String&, int) override;
    void disconnect() override;
    bool requestDirectory(const juce::String&) override;
    bool refreshDirectory(const juce::String&) override;
    void startSubtreeScan(const std::vector<juce::String>&) override;
    bool setParameterValue(const juce::String&, const juce::var&) override;
    bool setMatrixCrosspoint(const juce::String&, int, int, bool) override;
    bool isConnected() const noexcept override { return connected.load(); }
    bool isActive() const noexcept override { return active.load(); }
    bool isScanning() const noexcept override { return scanning.load(); }
    juce::String statusText() const override;
    int discoveredParameterCount() const override { return parameters.size(); }
    std::vector<TreeEntry> treeSnapshot() const override { return tree.snapshot(); }
    std::optional<TreeEntry> findTreeEntry(const juce::String& p) const override { return tree.find(p); }
    bool isDirectoryLoaded(const juce::String& p) const override { return tree.isDirectoryLoaded(p); }
    bool isDirectoryLoading(const juce::String& p) const override { return tree.isDirectoryLoading(p); }
    std::uint64_t treeRevision() const override { return tree.revision(); }
    std::uint64_t treeIdentityRevision() const override { return tree.identityRevision(); }
    std::vector<ParameterInfo> parameterSnapshot() const override { return parameters.snapshot(); }
    std::optional<ParameterInfo> findParameter(const juce::String&) const override;
    std::uint64_t parameterRevision() const override { return parameters.revision(); }
    std::uint64_t parameterStructureRevision() const override { return parameters.structureRevision(); }
    int localPort() const noexcept { return boundPort.load(); }
    static const juce::StringArray& slotIds();
private:
    struct Slot { int inputs = 0, outputs = 0; };
    struct Binding
    {
        juce::String address, command;
        bool trigger = false, meter = false, count = false;
        mutable double touched = 0;
        double queried = 0, received = 0;
    };
    struct Pending { juce::String key, text; bool write = false; };
    void run() override;
    void buildDirectory(const juce::String&);
    void addParameter(const juce::String&, const juce::String&, const juce::String&,
                      ParameterKind, bool writable, bool trigger = false, bool meter = false,
                      bool count = false, const juce::String& command = {});
    bool queue(const juce::String& key, const juce::String& text, bool write = false);
    void accept(const vban::TextPacket&);
    void publish(const juce::String&, const juce::String&, double);
    void setStatus(const juce::String&);
    void invalidateFeedback(double now, bool all = false);
    static juce::String channel(const juce::String& slot, bool output, int index);
    juce::String point(const juce::StringArray&) const;
    static bool validIPv4(const juce::String&);

    const ProviderConfig config;
    mutable juce::CriticalSection lock;
    ControlTreeModel tree;
    ParameterStore parameters;
    std::map<int, Slot> slots;
    std::map<juce::String, Binding> bindings;
    std::map<juce::String, juce::String> addresses;
    std::deque<Pending> pending;
    std::deque<juce::String> directories;
    std::set<juce::String> requested;
    std::unique_ptr<juce::DatagramSocket> socket;
    std::atomic<bool> connected {false}, active {false}, scanning {false};
    std::atomic<int> boundPort {0};
    juce::String host, status {"Disconnected"};
    int port = 6980;
    std::uint32_t frame = 0;
    double lastReply = 0, lastHeartbeat = 0, lastSend = 0;
    std::map<juce::String, std::pair<std::uint32_t, double>> sequences;
};
}
