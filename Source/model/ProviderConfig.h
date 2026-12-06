#pragma once
#include <JuceHeader.h>
#include <vector>

namespace er
{
struct ProviderConfig
{
    juce::String id;
    juce::String name;
    juce::String driver { "ember" };
    juce::String host;
    int port = 9000;
    // VBAN-TEXT endpoint settings. Matrix listens on 6980. The client uses an
    // ephemeral local reply port so it can share a host with Matrix.
    juce::String vbanSendStream { "Command1" };
    juce::String vbanReceiveStream;
    int vbanLocalPort = 0;
    bool vbanMetering = false;
    bool enabled = true;
    bool autoConnect = false;

    static ProviderConfig createDefault(const juce::String& displayName = "Provider 1",
                                        const juce::String& initialHost = "127.0.0.1",
                                        int initialPort = 9000)
    {
        ProviderConfig c;
        c.id = juce::Uuid().toString();
        c.name = displayName;
        c.driver = "ember";
        c.host = initialHost;
        c.port = initialPort > 0 ? initialPort : 9000;
        return c;
    }

    static ProviderConfig createVbanDefault(const juce::String& displayName = "VB-Audio Matrix",
                                            const juce::String& initialHost = "127.0.0.1")
    {
        auto c = createDefault(displayName, initialHost, 6980);
        c.driver = "vban";
        return c;
    }
};

/** Internal provider-aware tree/parameter path helper.

    The GUI and page mappings use a single qualified path string so all existing
    tree/filter/page code can stay simple while several providers may expose the
    same provider-local path. A provider UUID never contains '.', so the local
    dot hierarchy remains usable below the synthetic provider root.

      @<provider-id>          provider root
      @<provider-id>.1.2.3    provider-local path 1.2.3
*/
struct ProviderPath
{
    static juce::String root(const juce::String& providerId)
    {
        return providerId.isEmpty() ? juce::String() : "@" + providerId;
    }

    static juce::String qualify(const juce::String& providerId, const juce::String& localPath)
    {
        const auto r = root(providerId);
        if (r.isEmpty()) return localPath;
        const auto local = localPath.trimCharactersAtStart(".");
        return local.isEmpty() ? r : r + "." + local;
    }

    static bool isQualified(const juce::String& path)
    {
        return path.startsWithChar('@');
    }

    static juce::String providerId(const juce::String& qualifiedPath)
    {
        if (!isQualified(qualifiedPath)) return {};
        const auto dot = qualifiedPath.indexOfChar('.');
        return dot < 0 ? qualifiedPath.substring(1) : qualifiedPath.substring(1, dot);
    }

    static juce::String localPath(const juce::String& qualifiedPath)
    {
        if (!isQualified(qualifiedPath)) return qualifiedPath;
        const auto dot = qualifiedPath.indexOfChar('.');
        return dot < 0 ? juce::String() : qualifiedPath.substring(dot + 1);
    }

    /** Returns the qualified directory which contains a qualified parameter.

        Ember+ values are delivered by GetDirectory on the containing node.
        This helper is therefore also useful when restoring mapped controls
        after a provider reconnect.
    */
    static juce::String parentDirectory(const juce::String& qualifiedPath)
    {
        const auto id = providerId(qualifiedPath);
        const auto local = localPath(qualifiedPath);
        const auto dot = local.lastIndexOfChar('.');
        const auto parent = dot < 0 ? juce::String() : local.substring(0, dot);
        return id.isEmpty() ? parent : qualify(id, parent);
    }

    static bool isProviderRoot(const juce::String& path)
    {
        return isQualified(path) && path.indexOfChar('.') < 0;
    }

    /** Directories on one saved numeric route, root first. Reading these
        restores ancestor names without recursively visiting sibling branches. */
    static std::vector<juce::String> ancestorDirectories(const juce::String& qualifiedPath)
    {
        std::vector<juce::String> result;
        if (localPath(qualifiedPath).isEmpty()) return result;
        auto directory = parentDirectory(qualifiedPath);
        while (directory.isNotEmpty())
        {
            result.insert(result.begin(), directory);
            if (isProviderRoot(directory)) break;
            directory = parentDirectory(directory);
        }
        return result;
    }
};
}
