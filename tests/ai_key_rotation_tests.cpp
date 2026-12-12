// Pruebas unitarias C++17 para SecretVault (DPAPI/CredMan + Memory), ProviderPresets (17 proveedores)
// y KeyRing / KeyRotatingHttpClient (adaptado fielmente de Servulus key_rotation_tests.cpp).

#include "ai/key_ring.h"
#include "ai/provider_presets.h"
#include "ai/secret_vault.h"

#include <chrono>
#include <cstdio>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace lab::ai;
using namespace std::chrono_literals;

namespace {

int gOk = 0, gFail = 0;

void check(bool cond, const char* msg) {
    if (cond) {
        ++gOk;
        std::printf("  ok   %s\n", msg);
    } else {
        ++gFail;
        std::printf("  FAIL %s\n", msg);
    }
}

struct MockAnswer {
    int status = 200;
    std::string body;
    std::vector<HttpHeader> headers;
    bool transportOk = true;
    bool cancelled = false;
};

class KeyedMockTransport final : public IHttpTransport {
public:
    std::map<std::string, MockAnswer> byKey;
    std::vector<std::string> seenKeys;

    HttpResponse send(const HttpRequest& req) override {
        std::string key;
        for (const auto& h : req.headers) {
            if (h.name == "Authorization" && h.value.rfind("Bearer ", 0) == 0) {
                key = h.value.substr(7);
            } else if (h.name == "x-api-key" || h.name == "x-goog-api-key" || h.name == "api-key") {
                key = h.value;
            }
        }
        seenKeys.push_back(key);
        MockAnswer a = byKey.count(key) ? byKey[key] : MockAnswer{500, "{}", {}, true, false};
        HttpResponse r;
        r.transportOk = a.transportOk;
        r.cancelled = a.cancelled;
        r.status = a.status;
        r.headers = a.headers;
        r.body = a.body;
        if (!a.transportOk) r.transportError = "mock transport failure";
        return r;
    }
};

std::shared_ptr<KeyRing> makeRing(const std::vector<std::string>& vals,
                                  KeyStrategy strategy = KeyStrategy::Failover) {
    std::vector<std::string> labels, masks;
    for (size_t i = 0; i < vals.size(); ++i) {
        labels.push_back("openai/key-" + std::to_string(i + 1));
        masks.push_back(maskSecretPreview(vals[i]));
    }
    return std::make_shared<KeyRing>(
        std::move(labels), std::move(masks),
        [vals](size_t idx, SecretValue& out, std::string* err) -> bool {
            if (idx >= vals.size()) { if (err) *err = "oob"; return false; }
            out = SecretValue(vals[idx]);
            return true;
        },
        strategy);
}

} // namespace

int main() {
    std::printf("== 1. Catalogo de proveedores de IA (17 proveedores) ==\n");
    const auto& presets = builtinProviderPresets();
    check(presets.size() >= 17, "Catalogo contiene >= 17 proveedores");
    check(findProviderPreset("gemini") != nullptr && findProviderPreset("gemini")->id == "google", "Alias gemini -> google");
    check(findProviderPreset("claude") != nullptr && findProviderPreset("claude")->protocol == ProviderProtocol::Anthropic, "Alias claude -> anthropic");
    check(findProviderPreset("chatgpt") != nullptr && findProviderPreset("chatgpt")->id == "openai", "Alias chatgpt -> openai");
    check(findProviderPreset("ollama") != nullptr && !findProviderPreset("ollama")->requiresKey, "Ollama local no requiere llave");
    check(authHeaderForProtocol(ProviderProtocol::Gemini).name == "x-goog-api-key", "Gemini usa x-goog-api-key");
    check(authHeaderForProtocol(ProviderProtocol::Anthropic).name == "x-api-key", "Anthropic usa x-api-key");
    check(authHeaderForProtocol(ProviderProtocol::AzureOpenAI).name == "api-key", "Azure usa api-key");
    check(authHeaderForProtocol(ProviderProtocol::OpenAICompat).prefix == "Bearer ", "OpenAI-compat usa Bearer");

    std::printf("== 2. Boveda cifrada (Memory + Windows Credential Manager/DPAPI) ==\n");
    {
        MemorySecretVault mv;
        check(mv.put("provider/openai/k1", "sk-test-1234567890abcd"), "MemorySecretVault put");
        SecretValue sv;
        check(mv.get("provider/openai/k1", sv) && sv.reveal() == "sk-test-1234567890abcd", "MemorySecretVault get exacto");
        check(maskSecretPreview(sv.reveal()) == "sk-...abcd", "maskSecretPreview oculta el centro de la llave");
        check(mv.remove("provider/openai/k1"), "MemorySecretVault remove");
        SecretValue sv2;
        check(!mv.get("provider/openai/k1", sv2), "MemorySecretVault get tras borrar falla limpiamente");
    }
    {
        auto pv = makePlatformSecretVault("TEC_Lab_Emulator_UnitTest");
        const std::string ref = "unittest/key-ephemeral-1";
        std::string err;
        bool putOk = pv->put(ref, "sk-dpapi-roundtrip-987654321", &err);
        check(putOk, "PlatformSecretVault (CredMan+DPAPI) put");
        SecretValue sv;
        bool getOk = pv->get(ref, sv, &err);
        check(getOk && sv.reveal() == "sk-dpapi-roundtrip-987654321", "PlatformSecretVault get exacto");
        bool remOk = pv->remove(ref, &err);
        check(remOk, "PlatformSecretVault cleanup remove");
        SecretValue svGone;
        check(!pv->get(ref, svGone, &err), "PlatformSecretVault confirma borrado tras cleanup");
    }

    std::printf("== 3. Clasificacion de fallos por llave (Servulus parity) ==\n");
    {
        auto f401 = classifyKeyFailure(401, {}, "{}");
        check(f401.has_value() && f401->cooldown == 30min, "HTTP 401 -> 30 min cooldown");
        auto f402 = classifyKeyFailure(402, {}, "{}");
        check(f402.has_value() && f402->cooldown == 1h, "HTTP 402 -> 1 h cooldown");
        auto f403 = classifyKeyFailure(403, {}, "{}");
        check(f403.has_value() && f403->cooldown == 0ms, "HTTP 403 -> rota sin castigar (0 ms)");
        auto f429ra = classifyKeyFailure(429, {{"Retry-After", "7"}}, R"({"error":{"type":"rate_limit_error"}})");
        check(f429ra.has_value() && f429ra->cooldown == 7s, "HTTP 429 con Retry-After: 7 -> 7 s");
        auto f429q = classifyKeyFailure(429, {}, R"({"error":{"code":"insufficient_quota","message":"You exceeded your current quota"}})");
        check(f429q.has_value() && f429q->cooldown == 1h, "HTTP 429 insufficient_quota -> 1 h");
        auto f429gem = classifyKeyFailure(429, {}, R"({"error":{"code":429,"status":"RESOURCE_EXHAUSTED","details":[{"retryDelay":"12s"}]}})");
        check(f429gem.has_value() && f429gem->cooldown == 12s, "HTTP 429 Gemini retryDelay 12s -> 12 s");
        auto f400inv = classifyKeyFailure(400, {}, R"({"error":{"code":400,"message":"API key not valid. Please pass a valid API key."}})");
        check(f400inv.has_value() && f400inv->cooldown == 30min, "HTTP 400 API key not valid -> 30 min");
        auto f400cred = classifyKeyFailure(400, {}, R"({"error":{"message":"Your credit balance is too low to access the Anthropic API."}})");
        check(f400cred.has_value() && f400cred->cooldown == 1h, "HTTP 400 Anthropic credit balance -> 1 h");
        check(!classifyKeyFailure(400, {}, R"({"error":{"message":"Unsupported parameter: 'temperature'"}})").has_value(),
              "HTTP 400 parametro invalido NO castiga llave");
        check(!classifyKeyFailure(500, {}, "{}").has_value(), "HTTP 500 NO rota llave");
        check(!classifyKeyFailure(504, {}, "{}").has_value(), "HTTP 504 NO rota llave");
        check(!classifyKeyFailure(529, {}, R"({"error":{"type":"overloaded_error"}})").has_value(), "HTTP 529 overloaded NO rota llave");
    }

    std::printf("== 4. Contadores de transporte separados de salud de credencial ==\n");
    {
        auto ring = makeRing({"k-local"});
        ring->recordAttempt(0, 1000);
        ring->recordResponse(0, 504);
        auto st = ring->status(1001);
        check(st[0].attempts == 1 && st[0].httpFailures == 1 && st[0].lastHttpStatus == 504 && st[0].failures == 0 && !st[0].coolingDown,
              "HTTP 504 registra intento/httpFailure sin coolingDown ni failures");
        ring->recordAttempt(0, 2000); ring->recordTransportFailure(0, false);
        ring->recordAttempt(0, 3000); ring->recordTransportFailure(0, true);
        ring->recordAttempt(0, 4000); ring->recordResponse(0, 200); ring->reportSuccess(0, 4001);
        st = ring->status(4002);
        check(st[0].attempts == 4 && st[0].transportFailures == 1 && st[0].cancellations == 1 && st[0].requests == 1 && st[0].lastSuccessMs == 4001,
              "Contadores de transporte, cancelacion y exito independientes");
    }

    std::printf("== 5. Rotacion automatica 429 -> 401 -> 200 y retencion de llave sana ==\n");
    {
        KeyedMockTransport inner;
        inner.byKey["k1"] = {429, R"({"error":{"message":"Rate limit reached"}})", {{"retry-after", "30"}}, true, false};
        inner.byKey["k2"] = {401, R"({"error":{"message":"Incorrect API key provided"}})", {}, true, false};
        inner.byKey["k3"] = {200, R"({"ok":true})", {}, true, false};
        auto ring = makeRing({"k1", "k2", "k3"}, KeyStrategy::Failover);
        std::vector<std::string> rots;
        KeyRotatingHttpClient client(inner, ring, {"Authorization", "Bearer "},
            [&](const std::string& from, const std::string& to, const std::string&) { rots.push_back(from + ">" + to); });

        HttpRequest req;
        req.url = "https://mock.local/v1/chat/completions";
        req.body = "{}";
        HttpResponse r = client.send(req);
        check(r.transportOk && r.status == 200 && r.body == R"({"ok":true})", "Rotacion transparente 429 -> 401 -> 200 devuelve 200");
        check(inner.seenKeys == std::vector<std::string>({"k1", "k2", "k3"}), "Se probaron k1, k2 y k3 en orden");
        check(rots == std::vector<std::string>({"openai/key-1>openai/key-2", "openai/key-2>openai/key-3"}),
              "Callbacks de rotacion registran etiquetas sin valores secretos");
        auto st = ring->status(nowEpochMs());
        check(st[0].coolingDown && st[1].coolingDown && !st[2].coolingDown && st[2].lastSuccessMs > 0,
              "k1 y k2 en cooldown, k3 sana");

        // Failover conserva k3 en la siguiente peticion
        inner.seenKeys.clear();
        HttpResponse r2 = client.send(req);
        check(r2.status == 200 && inner.seenKeys == std::vector<std::string>({"k3"}), "Failover reutiliza directamente k3");

        // Reset cooldowns rehabilita k1 y k2
        ring->resetCooldowns();
        auto stReset = ring->status(nowEpochMs());
        check(!stReset[0].coolingDown && !stReset[1].coolingDown, "resetCooldowns limpia enfriamientos");
    }

    std::printf("== 6. Cuando todas las llaves fallan devuelve la ultima respuesta real ==\n");
    {
        KeyedMockTransport inner;
        inner.byKey["k1"] = {429, R"({"error":"slow1"})", {}, true, false};
        inner.byKey["k2"] = {429, R"({"error":"slow2"})", {}, true, false};
        auto ring = makeRing({"k1", "k2"});
        KeyRotatingHttpClient client(inner, ring, {"Authorization", "Bearer "});
        HttpRequest req; req.url = "https://mock.local/v1/chat/completions";
        HttpResponse r = client.send(req);
        check(r.status == 429 && r.body == R"({"error":"slow2"})" && inner.seenKeys.size() == 2,
              "Todas fallan -> devuelve 429 de k2 tras agotar anillo");
    }

    std::printf("== 7. HTTP 400 parametro invalido NO rota ni castiga llave ==\n");
    {
        KeyedMockTransport inner;
        inner.byKey["k1"] = {400, R"({"error":{"message":"Unsupported parameter: 'temperature'"}})", {}, true, false};
        inner.byKey["k2"] = {200, "ok", {}, true, false};
        auto ring = makeRing({"k1", "k2"});
        KeyRotatingHttpClient client(inner, ring, {"Authorization", "Bearer "});
        HttpRequest req; req.url = "https://mock.local/v1/chat/completions";
        HttpResponse r = client.send(req);
        check(r.status == 400 && inner.seenKeys == std::vector<std::string>({"k1"}) && !ring->status(nowEpochMs())[0].coolingDown,
              "Bad request no rota a k2 ni marca k1 en cooldown");
    }

    std::printf("== 8. Round-robin reparte peticiones y llave unica en cooldown sigue probandose ==\n");
    {
        auto rr = makeRing({"a", "b", "c"}, KeyStrategy::RoundRobin);
        int64_t now = nowEpochMs();
        check(*rr->pick(now) == 0 && *rr->pick(now) == 1 && *rr->pick(now) == 2 && *rr->pick(now) == 0,
              "Round-robin cicla 0 -> 1 -> 2 -> 0");
        rr->reportFailure(1, KeyFailure{1min, "HTTP 429"}, now);
        // Tras 0 -> 1 -> 2 -> 0 el puntero queda en 1; al enfriar la llave 1, salta directo a 2 y luego 0.
        check(*rr->pick(now) == 2 && *rr->pick(now) == 0, "Round-robin salta llave 1 en cooldown (2 -> 0)");
        auto single = makeRing({"only"});
        single->reportFailure(0, KeyFailure{30min, "HTTP 401"}, now);
        check(single->pick(now).has_value() && *single->pick(now) == 0,
              "Una sola llave en cooldown nunca se bloquea localmente");
    }

    std::printf("\nRESULTADO AI KEY ROTATION: %d ok, %d fallos\n", gOk, gFail);
    return gFail == 0 ? 0 : 1;
}
