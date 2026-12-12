#include "ai/provider_presets.h"

#include <algorithm>
#include <cctype>

namespace lab::ai {
namespace {

bool ieq(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) return false;
    }
    return true;
}

} // namespace

const std::vector<ProviderPreset>& builtinProviderPresets() {
    static const std::vector<ProviderPreset> kPresets = {
        {"google", "Google Gemini", ProviderProtocol::Gemini,
         "https://generativelanguage.googleapis.com", "gemini-2.5-flash",
         "https://ai.google.dev/gemini-api/docs", true, {"gemini", "google-gemini"}},
        {"openai", "OpenAI", ProviderProtocol::OpenAICompat,
         "https://api.openai.com/v1", "gpt-4.1-mini",
         "https://platform.openai.com/docs/overview", true, {"chatgpt"}},
        {"anthropic", "Anthropic Claude", ProviderProtocol::Anthropic,
         "https://api.anthropic.com", "claude-sonnet-4-20250514",
         "https://docs.anthropic.com/en/api/overview", true, {"claude"}},
        {"openrouter", "OpenRouter", ProviderProtocol::OpenAICompat,
         "https://openrouter.ai/api/v1", "openai/gpt-4.1-mini",
         "https://openrouter.ai/docs/quickstart", true, {}},
        {"nvidia", "NVIDIA NIM", ProviderProtocol::OpenAICompat,
         "https://integrate.api.nvidia.com/v1", "meta/llama-3.3-70b-instruct",
         "https://docs.api.nvidia.com/nim/", true, {"nim", "nvidia-nim"}},
        {"groq", "Groq", ProviderProtocol::OpenAICompat,
         "https://api.groq.com/openai/v1", "llama-3.3-70b-versatile",
         "https://console.groq.com/docs/overview", true, {}},
        {"deepseek", "DeepSeek", ProviderProtocol::OpenAICompat,
         "https://api.deepseek.com/v1", "deepseek-chat",
         "https://api-docs.deepseek.com/", true, {}},
        {"grok", "xAI Grok", ProviderProtocol::OpenAICompat,
         "https://api.x.ai/v1", "grok-3-mini",
         "https://docs.x.ai/", true, {"xai"}},
        {"mistral", "Mistral", ProviderProtocol::OpenAICompat,
         "https://api.mistral.ai/v1", "mistral-small-latest",
         "https://docs.mistral.ai/", true, {"mistralai"}},
        {"together", "Together AI", ProviderProtocol::OpenAICompat,
         "https://api.together.xyz/v1", "meta-llama/Llama-3.3-70B-Instruct-Turbo",
         "https://docs.together.ai/", true, {"togetherai"}},
        {"moonshot", "Moonshot / Kimi", ProviderProtocol::OpenAICompat,
         "https://api.moonshot.cn/v1", "kimi-k2-0711-preview",
         "https://platform.moonshot.cn/docs/", true, {"kimi"}},
        {"glm", "GLM / BigModel", ProviderProtocol::OpenAICompat,
         "https://open.bigmodel.cn/api/paas/v4", "glm-4.5-flash",
         "https://docs.bigmodel.cn/", true, {"zhipu", "bigmodel"}},
        {"zai", "Z.ai", ProviderProtocol::OpenAICompat,
         "https://api.z.ai/api/paas/v4", "glm-4.5",
         "https://docs.z.ai/api-reference/introduction", true, {}},
        {"azure-openai", "Azure OpenAI", ProviderProtocol::AzureOpenAI,
         "", "gpt-4o-mini",
         "https://learn.microsoft.com/azure/ai-services/openai/", true, {"azure", "azure-ai"}},
        {"ollama", "Ollama local", ProviderProtocol::Ollama,
         "http://127.0.0.1:11434", "qwen2.5:7b",
         "https://docs.ollama.com/api/introduction", false, {}},
        {"lmstudio", "LM Studio local", ProviderProtocol::OpenAICompat,
         "http://127.0.0.1:1234/v1", "local-model",
         "https://lmstudio.ai/docs/developer", false, {}},
        {"custom", "Custom OpenAI-Compatible", ProviderProtocol::OpenAICompat,
         "http://127.0.0.1:8080/v1", "default",
         "", false, {"openai_compatible", "local"}}
    };
    return kPresets;
}

const ProviderPreset* findProviderPreset(std::string_view idOrAlias) {
    while (!idOrAlias.empty() && std::isspace(static_cast<unsigned char>(idOrAlias.front()))) idOrAlias.remove_prefix(1);
    while (!idOrAlias.empty() && std::isspace(static_cast<unsigned char>(idOrAlias.back()))) idOrAlias.remove_suffix(1);
    if (idOrAlias.empty()) return nullptr;
    for (const auto& p : builtinProviderPresets()) {
        if (ieq(idOrAlias, p.id)) return &p;
        for (const auto& al : p.aliases) {
            if (ieq(idOrAlias, al)) return &p;
        }
    }
    return nullptr;
}

AuthHeaderSpec authHeaderForProtocol(ProviderProtocol proto) {
    switch (proto) {
        case ProviderProtocol::Anthropic:   return {"x-api-key", ""};
        case ProviderProtocol::Gemini:      return {"x-goog-api-key", ""};
        case ProviderProtocol::AzureOpenAI: return {"api-key", ""};
        case ProviderProtocol::Ollama:
        case ProviderProtocol::OpenAICompat:
        default:                            return {"Authorization", "Bearer "};
    }
}

std::string protocolToString(ProviderProtocol proto) {
    switch (proto) {
        case ProviderProtocol::Anthropic:   return "anthropic";
        case ProviderProtocol::Gemini:      return "gemini";
        case ProviderProtocol::Ollama:      return "ollama";
        case ProviderProtocol::AzureOpenAI: return "azure_openai";
        default:                            return "openai_compatible";
    }
}

ProviderProtocol protocolFromString(std::string_view s) {
    if (ieq(s, "anthropic")) return ProviderProtocol::Anthropic;
    if (ieq(s, "gemini")) return ProviderProtocol::Gemini;
    if (ieq(s, "ollama")) return ProviderProtocol::Ollama;
    if (ieq(s, "azure_openai") || ieq(s, "azure-openai")) return ProviderProtocol::AzureOpenAI;
    return ProviderProtocol::OpenAICompat;
}

} // namespace lab::ai
