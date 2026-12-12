#pragma once
// Catálogo oficial de proveedores de IA (adaptado de Servulus providers/presets.cpp).

#include <string>
#include <string_view>
#include <vector>

namespace lab::ai {

enum class ProviderProtocol {
    OpenAICompat,
    Anthropic,
    Gemini,
    Ollama,
    AzureOpenAI
};

struct AuthHeaderSpec {
    std::string name;   // "Authorization", "x-api-key", "x-goog-api-key", "api-key"
    std::string prefix; // "Bearer " o ""
};

struct ProviderPreset {
    std::string id;
    std::string displayName;
    ProviderProtocol protocol;
    std::string defaultBaseUrl;
    std::string defaultModel;
    std::string docsUrl;
    bool requiresKey = true;
    std::vector<std::string> aliases;
};

const std::vector<ProviderPreset>& builtinProviderPresets();
const ProviderPreset* findProviderPreset(std::string_view idOrAlias);
AuthHeaderSpec authHeaderForProtocol(ProviderProtocol proto);
std::string protocolToString(ProviderProtocol proto);
ProviderProtocol protocolFromString(std::string_view s);

} // namespace lab::ai
