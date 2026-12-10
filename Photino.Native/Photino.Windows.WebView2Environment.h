#pragma once

#ifdef _WIN32

#include "Photino.Strings.h"

#include <cstddef>
#include <mutex>
#include <unordered_map>
#include <vector>

#include <WebView2.h>
#include <wrl/client.h>

namespace PhotinoX::Native
{
    // Identifies the browser process an environment belongs to: WebView2 shares one process and
    // one cache only between windows that pass the same runtime path and the same user data
    // folder. This pair is the key of WebView2EnvironmentCache and of the unordered_map that
    // stores its entries, which is why it needs its own hasher and operator==.
    struct WebView2EnvironmentSharingKey
    {
        PlatformString runtimePath;
        PlatformString userDataFolder;
    };

    // One custom scheme as it takes part in the environment configuration. Compared field by
    // field, so equal lists have to be normalized before they are compared.
    struct WebView2CustomSchemeKey
    {
        PlatformString name;
        bool hasAuthorityComponent = true;
        bool treatAsSecure = true;
        std::vector<PlatformString> allowedOrigins;
    };

    // The configuration an environment was created with: browser arguments and custom schemes.
    // WebView2 fixes it at creation, so windows that share a browser process have to pass an
    // equal key, otherwise the cache reports a conflict.
    struct WebView2EnvironmentKey
    {
        PlatformString additionalBrowserArguments;
        std::vector<WebView2CustomSchemeKey> customSchemes;
    };

    // Exact, field by field. Call Normalize() first: the same configuration collected in another
    // order would compare as different.
    bool operator==(const WebView2EnvironmentSharingKey& left, const WebView2EnvironmentSharingKey& right) noexcept;
    bool operator==(const WebView2CustomSchemeKey& left, const WebView2CustomSchemeKey& right) noexcept;
    bool operator==(const WebView2EnvironmentKey& left, const WebView2EnvironmentKey& right) noexcept;

    // Brings a configuration to a canonical form (sorted, without duplicates), so that keys which
    // mean the same thing compare equal.
    void Normalize(WebView2CustomSchemeKey& key);
    void Normalize(WebView2EnvironmentKey& key);

    // Cache entry (environmentKey + environment) for WebView2EnvironmentCache to store the accepted environment config and cached environment.
    struct WebView2EnvironmentCacheEntry
    {
        WebView2EnvironmentKey environmentKey;
        Microsoft::WRL::ComPtr<ICoreWebView2Environment> environment;
    };

    // Hasher (runtimePath + userDataFolder) for WebView2EnvironmentSharingKey to be used in unordered_map.
    struct WebView2EnvironmentSharingKeyHash
    {
        std::size_t operator()(const WebView2EnvironmentSharingKey& key) const noexcept;
    };

    // Process-wide cache of WebView2 environments, one entry per browser process (sharing key).
    // It lets several windows share a single environment instead of starting a browser process
    // each, and it is what turns a configuration mismatch into Result::Conflict.
    class WebView2EnvironmentCache
    {
      public:
        enum class Result
        {
            Miss,      // No environment for this browser process yet: create one and Store() it.
            Hit,       // An environment with the same configuration is cached: reuse it.
            Conflict   // The browser process already runs with another configuration: no reuse.
        };

        // The one process-wide cache. Entries stay until Clear().
        static WebView2EnvironmentCache& Instance();

        // Drops every cached environment, releasing the COM references outside the lock.
        void Clear() noexcept;

        // Looks up the environment of this browser process. Only Hit fills environment with the
        // cached one; Miss and Conflict return it empty, so there is nothing to reuse.
        Result TryGet(
            const WebView2EnvironmentSharingKey& sharingKey,
            const WebView2EnvironmentKey& environmentKey,
            Microsoft::WRL::ComPtr<ICoreWebView2Environment>& environment);

        // Records a freshly created environment. Miss stores it and returns it; Hit returns the
        // environment cached earlier and the new one is not kept; Conflict leaves environment
        // empty.
        Result Store(
            const WebView2EnvironmentSharingKey& sharingKey,
            const WebView2EnvironmentKey& environmentKey,
            ICoreWebView2Environment* createdEnvironment,
            Microsoft::WRL::ComPtr<ICoreWebView2Environment>& environment);

      private:
        WebView2EnvironmentCache() = default;

        std::mutex mutex_;
        std::unordered_map<
            WebView2EnvironmentSharingKey,     // Key: browser-process sharing identity (runtimePath + userDataFolder).
            WebView2EnvironmentCacheEntry,     // Value: accepted environment config and cached environment (environmentKey + environment).
            WebView2EnvironmentSharingKeyHash> // Hasher for the custom key (runtimePath + userDataFolder). Equality is operator== via std::equal_to.
            environments_;
    };

} // namespace PhotinoX::Native

#endif
