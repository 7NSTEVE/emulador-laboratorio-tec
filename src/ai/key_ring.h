#pragma once
// Rotador multi-llave con salud por credencial, enfriamientos y failover/round-robin.
// Adaptado fielmente de E:\Proyectos\Servulus\native\src\providers\key_ring.hpp/.cpp.

#include "ai/provider_presets.h"
#include "ai/secret_vault.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace lab::ai {

enum class KeyStrategy : uint8_t {
    Failover,    // Mantiene la última llave que funcionó; rota al ser rechazada.
    RoundRobin,  // Reparte peticiones entre todas las llaves sanas.
};

std::string keyStrategyToString(KeyStrategy s);
std::optional<KeyStrategy> keyStrategyFromString(std::string_view s);
int64_t nowEpochMs();

struct HttpHeader {
    std::string name;
    std::string value;
};

struct HttpRequest {
    std::string method = "POST";
    std::string url;
    std::vector<HttpHeader> headers;
    std::string body;
    int timeoutMs = 45000;
};

struct HttpResponse {
    bool transportOk = false;
    bool cancelled = false;
    std::string transportError;
    int status = 0;
    std::vector<HttpHeader> headers;
    std::string body;
};

class IHttpTransport {
public:
    virtual ~IHttpTransport() = default;
    virtual HttpResponse send(const HttpRequest& req) = 0;
};

// Cliente HTTPS/HTTP nativo Windows WinHTTP (sin dependencias externas).
std::unique_ptr<IHttpTransport> makeWinHttpTransport();

struct KeyFailure {
    std::chrono::milliseconds cooldown{0};
    std::string reason;
};

struct KeyStatus {
    std::string label;
    std::string maskedPreview;
    bool coolingDown = false;
    int64_t cooldownUntilMs = 0;
    std::string lastError;
    uint64_t requests = 0;
    uint64_t failures = 0;
    int64_t lastSuccessMs = 0;
    // Observaciones de transporte separadas de salud de credencial (como en Servulus).
    uint64_t attempts = 0;
    uint64_t httpFailures = 0;
    uint64_t transportFailures = 0;
    uint64_t cancellations = 0;
    int64_t lastAttemptMs = 0;
    int lastHttpStatus = 0;
};

struct RotationEvent {
    int64_t timestampMs = 0;
    std::string fromLabel;
    std::string toLabel;
    std::string reason;
};

// Clasifica respuestas HTTP por llave:
// 401 / 400 api_key_invalid -> 30 min; 402 / cuota agotada / saldo Anthropic -> 1 h;
// 403 -> rota con 0 ms sin castigar llave; 429 -> Retry-After / Gemini retryDelay / 60 s.
// 400 de parámetros, 500, 504 y 529 NO rotan ni castigan la llave.
std::optional<KeyFailure> classifyKeyFailure(int status,
                                             const std::vector<HttpHeader>& headers,
                                             std::string_view body);

class KeyRing {
public:
    using Resolver = std::function<bool(size_t index, SecretValue& out, std::string* err)>;

    KeyRing(std::vector<std::string> labels,
            std::vector<std::string> maskedPreviews,
            Resolver resolve,
            KeyStrategy strategy = KeyStrategy::Failover);

    size_t size() const noexcept { return m_labels.size(); }
    KeyStrategy strategy() const noexcept { return m_strategy; }
    void setStrategy(KeyStrategy s);

    std::optional<size_t> pick(int64_t nowMs,
                               const std::vector<size_t>& exclude = {},
                               std::string_view preferredLabel = {});
    bool resolveValue(size_t index, SecretValue& out, std::string* err = nullptr) const;
    const std::string& label(size_t index) const { return m_labels.at(index); }

    void reportSuccess(size_t index, int64_t nowMs);
    void reportFailure(size_t index, const KeyFailure& failure, int64_t nowMs);
    void recordAttempt(size_t index, int64_t nowMs);
    void recordResponse(size_t index, int status);
    void recordTransportFailure(size_t index, bool cancelled);
    void resetCooldowns();

    std::vector<KeyStatus> status(int64_t nowMs) const;

private:
    std::vector<std::string> m_labels;
    Resolver m_resolve;
    KeyStrategy m_strategy = KeyStrategy::Failover;
    mutable std::mutex m_mutex;
    std::vector<KeyStatus> m_state;
    size_t m_preferred = 0;
    size_t m_next = 0;
};

// Cliente HTTP envolvente que rota automáticamente la llave en el mismo turno cuando el proveedor la rechaza.
class KeyRotatingHttpClient final : public IHttpTransport {
public:
    using RotateFn = std::function<void(const std::string& fromLabel,
                                        const std::string& toLabel,
                                        const std::string& reason)>;

    KeyRotatingHttpClient(IHttpTransport& inner,
                          std::shared_ptr<KeyRing> ring,
                          AuthHeaderSpec auth,
                          RotateFn onRotate = {},
                          std::string preferredLabel = {});

    HttpResponse send(const HttpRequest& request) override;
    const std::string& lastUsedLabel() const { return m_lastUsedLabel; }

private:
    IHttpTransport& m_inner;
    std::shared_ptr<KeyRing> m_ring;
    AuthHeaderSpec m_auth;
    RotateFn m_onRotate;
    std::string m_preferredLabel;
    std::string m_lastUsedLabel;
};

} // namespace lab::ai
