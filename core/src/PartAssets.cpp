#include "plynth/core/PartAssets.h"

#include <utility>

namespace plynth {

// Stub until the part asset stream: every part is built by Plynth.
PartAssetFitResult fitPartAsset(const PartInput& input, const Id& part, std::string_view kind, std::string_view role,
                                const std::optional<PartAsset>& asset, PartAssetFit fit,
                                const std::vector<PartAssetTarget>& targets)
{
    (void)input;
    (void)part;
    (void)kind;
    (void)role;
    (void)asset;
    (void)fit;
    (void)targets;
    return {};
}

// Stub: no host is kept yet.
bool registerPartAssetHost(std::unique_ptr<PartAssetHost> host)
{
    (void)host;
    return false;
}

PartAssetHostRegistrar::PartAssetHostRegistrar(std::unique_ptr<PartAssetHost> host)
{
    registerPartAssetHost(std::move(host));
}

// Stub: there are no hosts yet.
std::vector<const PartAssetHost*> allPartAssetHosts()
{
    return {};
}

const PartAssetHost* partAssetHostFor(const Plan& plan, std::string_view partId)
{
    (void)plan;
    (void)partId;
    return nullptr;
}

const std::optional<PartAsset>* partAssetField(const Plan& plan, std::string_view partId, std::string_view role)
{
    (void)plan;
    (void)partId;
    (void)role;
    return nullptr;
}

std::optional<PartAsset> partAssetFor(const AssetInfo& info)
{
    (void)info;
    return std::nullopt;
}

}
