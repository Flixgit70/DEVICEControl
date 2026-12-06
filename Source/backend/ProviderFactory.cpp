#include "ProviderFactory.h"
#include "../providers/ember/EmberProvider.h"
#include "../providers/vban/VbanProvider.h"

namespace er
{
juce::String ProviderFactory::normaliseDriver(juce::String driver)
{
    driver = driver.trim().toLowerCase();
    if (driver.isEmpty() || driver == "ember+" || driver == "emberplus") return "ember";
    if (driver == "vban-text" || driver == "vbantext") return "vban";
    return driver;
}

std::unique_ptr<IProviderBackend> ProviderFactory::create(const ProviderConfig& config)
{
    const auto driver = normaliseDriver(config.driver);
    if (driver == "ember" || driver == "ember+" || driver == "emberplus")
        return std::make_unique<EmberProvider>();
    if (driver == "vban" || driver == "vban-text" || driver == "vbantext")
        return std::make_unique<VbanProvider>(config);
    return {};
}
}
